#!/usr/bin/env python3
"""iOS 27.2's lifs.kext against the kernel that is to load it (drivers/iokit/LifsKext.cpp, boot-arg lifs=1).

    lifs-check.py LIFS KERNEL [LINKED]     KERNEL: the unstripped mach.development.bcm2837; LINKED: workbench/lifs_test's OUT
    lifs-check.py --names LIFS             the lines of drivers/iokit/lifs_syms.h

Checks what the loader itself cannot see: that every import is in the kernel by name, and that each class of the file has, slot by
slot, the functions of the kernel class it extends, no more and no fewer. Neither file is ours to keep in the repository.
"""
import hashlib, re, struct, sys
from pathlib import Path

U = struct.unpack_from
CORE = (Path(__file__).parent.parent / "drivers/iokit/lifs_core.h").read_text()
PARENT = {"LIFS_OSOBJECT": "__ZTV8OSObject", "LIFS_OSMETACLASS": "__ZTV11OSMetaClass",
          "LIFS_IOSERVICE": "__ZTV9IOService", "LIFS_IOUSERCLIENT": "__ZTV12IOUserClient"}


def die(why):
    sys.exit(f"lifs-check.py: {why}")


def macho(b):
    """its segments (address, file offset, size) and defined symbols"""
    segs, syms, o = [], {}, 32
    for _ in range(U("<I", b, 16)[0]):
        kind, size = U("<II", b, o)
        if kind == 0x19:
            va, _, fo, fs = U("<QQQQ", b, o + 24)
            segs.append((va, fo, fs))
        elif kind == 2:
            so, n, st, _ = U("<IIII", b, o + 8)
            for i in range(n):
                x, t, _, _, v = U("<IBBHQ", b, so + 16 * i)
                if not t & 0xe0 and t & 0xe == 0xe:
                    syms.setdefault(b[st + x:b.find(b"\0", st + x)].decode(errors="replace"), v)
        o += size
    return segs, syms


def imports(b, head=0x34000):
    at, names, n = U("<III", b, head + 8)
    out = []
    for i in range(n):
        s = head + names + (U("<I", b, head + at + 4 * i)[0] >> 9)
        out.append(b[s:b.find(b"\0", s)].decode())
    return out


def pointers(b, head=0x34000):
    """{offset: (import's name or None, offset in the file or None)}"""
    names, out = imports(b, head), {}
    starts = head + U("<I", b, head + 4)[0]
    for s in range(U("<I", b, starts)[0]):
        seg = U("<I", b, starts + 4 + 4 * s)[0]
        if not seg:
            continue
        _, page, _, base, _, pages = U("<IHHQIH", b, starts + seg)
        for p in range(pages):
            at = U("<H", b, starts + seg + 22 + 2 * p)[0]
            if at == 0xffff:
                continue
            at += base + p * page
            while True:
                v = U("<Q", b, at)[0]
                out[at] = (names[v & 0xffff], None) if v >> 62 & 1 else (None, v & (0xffffffff if v >> 63 else 0x7ffffffffff))
                if not v >> 51 & 0x7ff:
                    break
                at += 4 * (v >> 51 & 0x7ff)
    return out


def main():
    if len(sys.argv) < 3:
        die(__doc__)
    lifs = Path(sys.argv[2 if sys.argv[1] == "--names" else 1]).read_bytes()
    if hashlib.sha256(lifs).hexdigest() != re.search(r'LIFS_SHA256\s+"(\w+)"', CORE)[1]:
        die("not the lifs.kext the loader is for (its SHA-256)")
    if sys.argv[1] == "--names":
        print("\n".join(f"LIFS_SYM({n[1:]})" for n in sorted(imports(lifs))))
        return
    kernel = Path(sys.argv[2]).read_bytes()
    segs, syms = macho(kernel)
    missing = [n for n in imports(lifs) if n not in syms]
    if missing:
        die("not in this kernel: " + " ".join(missing))
    named = {}
    for n, v in syms.items():
        named.setdefault(v, set()).add(n)
    places = sorted(named)

    def word(va):
        return next(U("<Q", kernel, fo + va - a)[0] for a, fo, size in segs if a <= va < a + size)

    fix, wrong = pointers(lifs), 0
    for at, end, parent in re.findall(r"\{ (0x\w+), (0x\w+), (LIFS_\w+) \}", CORE):
        at, end, ours = int(at, 16), int(end, 16), syms[PARENT[parent]]
        slots = (end - at) // 8
        after = next(v for v in places if v > ours)
        length = (after - ours) // 8
        while length and word(ours + 8 * length - 8) == 0:
            length -= 1
        while slots and at + 8 * slots - 8 not in fix:
            slots -= 1
        # (a class of the file may add functions of its own at the end; it may not lack one of ours)
        if length > slots:
            wrong += 1
            print(f"{at:#x}: {slots} slots, {PARENT[parent]} has {length}")
        for i in range(2, slots):
            name, _ = fix.get(at + 8 * i, (None, None))
            if name and (i >= length or name not in named.get(word(ours + 8 * i), ())):
                wrong += 1
                print(f"{at:#x}: slot {i} is {name}, not so in {PARENT[parent]}")
    if wrong:
        die(f"{wrong} differences: lifs=1 must not be used with this kernel")
    if len(sys.argv) > 3:           # the loader's own linking against this script's
        linked, names = Path(sys.argv[3]).read_bytes(), sorted(imports(lifs))
        order = re.findall(r"^LIFS_SYM\((\w+)\)", (Path(__file__).parent.parent / "drivers/iokit/lifs_syms.h").read_text(), re.M)
        where = {"_" + n: 0xffffff0000000000 + 0x1000 * i for i, n in enumerate(order)}
        if sorted(where) != names:
            die("lifs_syms.h is not the file's list")
        want = bytearray(lifs[:len(linked)])
        for at, (name, to) in fix.items():
            struct.pack_into("<Q", want, at, where[name] if name else 0xfffffe1000000000 + to)
        differ = [i for i in range(0, len(linked), 4) if linked[i:i + 4] != want[i:i + 4]]
        if len(differ) != 3 or any(not 0x8000 <= i < 0x2c000 for i in differ):
            die(f"the linked image differs in {len(differ)} places, not the 3 instructions rewritten")
    print(f"lifs-check.py: {len(imports(lifs))} imports in the kernel, {len(fix)} pointers, every virtual function in its place")


if __name__ == "__main__":
    main()

/* SPDX-License-Identifier: MIT */
/*
 * reflect METALLIB...: mm_function_reflection (src/reflect.c) against this Mac's Metal, over every visible function of
 * the libraries, and which functions are extern: the result and each argument (kind, access, type, name, a struct's name and members). A Mac older than the
 * iOS the files are from refuses their language version, so Metal is given a copy that says 4.0, for macOS. Prints each
 * difference; exit 1 when there is one.
 */
#import <Metal/Metal.h>
#import <objc/message.h>
#include "mali_metal.h"
#include "mmd_abi.h"

static id get(id object, const char *name) {
   SEL s = sel_registerName(name);
   return [object respondsToSelector:s] ? ((id (*)(id, SEL))objc_msgSend)(object, s) : nil;
}

static NSUInteger number(id object, const char *name) {
   return object ? ((NSUInteger (*)(id, SEL))objc_msgSend)(object, sel_registerName(name)) : 0;
}

static void members(NSMutableString *out, id type, unsigned depth) {
   if (number(type, "dataType") != 1)
      return;
   for (id m in get(type, "members")) {
      id t = get(m, "dataTypeDescription");
      [out appendFormat:@"%u 0 0 %lu %lu\t%@\t%@\n", depth, (unsigned long)number(m, "dataType"), (unsigned long)number(m, "offset"),
                        get(m, "name"), get(t, "typeName") ?: @""];
      members(out, t, depth + 1);
   }
}

static NSString *metals(id f) {
   NSMutableString *out = [NSMutableString string];
   id r = get(f, "returnType");
   if (!r)
      return @"";
   [out appendFormat:@"0 0 0 %lu 0\t\t%@\n", (unsigned long)number(r, "dataType"), get(r, "typeName") ?: @""];
   members(out, r, 1);
   for (id a in get(f, "arguments")) {
      id t = get(a, "dataTypeDescription");
      /* a sampler has no description: its data type is known from its kind */
      [out appendFormat:@"0 %lu %lu %lu 0\t%@\t%@\n", (unsigned long)number(a, "type"), (unsigned long)number(a, "access"),
                        t ? (unsigned long)number(t, "dataType") : 59ul, get(a, "name"), get(t, "typeName") ?: @""];
      members(out, t, 1);
   }
   return out;
}

static NSData *forThisMac(NSData *data) {
   static const char vers[] = "VERS\x08\x00\x02\x00\x09\x00\x04\x00\x01", old[] = "VERS\x08\x00\x02\x00\x08\x00\x04\x00\x00";
   NSMutableData *d = [data mutableCopy];
   memcpy((char *)d.mutableBytes + 5, "\x80", 1);            /* the platform: macOS */
   memcpy((char *)d.mutableBytes + 11, "\x81\x1a\x00\x07", 4); /* its version */
   for (NSRange r = NSMakeRange(0, d.length);;) {
      NSRange at = [d rangeOfData:[NSData dataWithBytes:vers length:sizeof(vers) - 1] options:0 range:r];
      if (at.location == NSNotFound)
         return d;
      memcpy((char *)d.mutableBytes + at.location, old, sizeof(old) - 1);
      r = NSMakeRange(NSMaxRange(at), d.length - NSMaxRange(at));
   }
}

int main(int argc, char **argv) {
   @autoreleasepool {
      id<MTLDevice> metal = MTLCreateSystemDefaultDevice();
      NmbDevice *dev = mmd_device_open("fake", NULL);
      unsigned same = 0, externs_same = 0, other = 0, wrong = 0, unread = 0;
      for (int i = 1; i < argc; i++) {
         NSData *data = [NSData dataWithContentsOfFile:@(argv[i])];
         NSError *error = nil;
         NSData *copy = data.length > 88 ? forThisMac(data) : nil;
         id<MTLLibrary> theirs = copy ? [metal newLibraryWithData:dispatch_data_create(copy.bytes, copy.length, nil, nil) error:&error] : nil;
         NmbLibrary *ours = data ? mmd_library_new(dev, data.bytes, data.length, false) : NULL;
         if (!ours || !theirs) {
            printf("%s: not read: %s\n", argv[i], !ours ? mmd_last_error() : error.localizedDescription.UTF8String);
            unread++;
            continue;
         }
         NSSet *names = [NSSet setWithArray:theirs.functionNames], *externs = [NSSet setWithArray:get(theirs, "externFunctionNames") ?: @[]];
         for (uint32_t k = 0; k < mmd_library_function_count(ours); k++) @autoreleasepool {
            char name[256];
            mmd_library_function_name(ours, k, name, sizeof(name));
            NSString *n = @(name);
            const bool ext = mm_library_function_is_extern(ours, k);
            if (ext != [externs containsObject:n] || ext == [names containsObject:n]) {
               printf("%s %s: %s here\n", argv[i], name, ext ? "extern" : "not extern");
               wrong++;
               continue;
            }
            if (ext) { /* the driver makes none: their names only */
               externs_same++;
               continue;
            }
            NmbFunction *f = mmd_function_new(ours, name);
            if (!f) {
               printf("%s %s: not made: %s\n", argv[i], name, mmd_last_error());
               wrong++;
               continue;
            }
            const uint64_t type = mmd_function_type(f);
            if (type != 5) {
               other++;
               mmd_function_release(f);
               continue;
            }
            id<MTLFunction> g = [theirs newFunctionWithName:n];
            char text[8192];
            mm_set_error("%s", "");
            const size_t length = mm_function_reflection(f, text, sizeof(text));
            NSString *want = metals(g);
            if (length < sizeof(text) && type == g.functionType && !strcmp(text, want.UTF8String)) {
               same++;
            } else {
               printf("%s %s: type %llu, Metal's %lu %s\n%s--- Metal's\n%s\n", argv[i], name, (unsigned long long)type,
                      (unsigned long)g.functionType, mmd_last_error(), text, want.UTF8String);
               wrong++;
            }
            mmd_function_release(f);
         }
         mmd_library_release(ours);
      }
      printf("reflect: %u functions the same, %u different, %u of other types and %u extern not compared, %u files "
             "not read\n", same, wrong, other, externs_same, unread);
      mmd_device_release(dev);
      return wrong || unread;
   }
}

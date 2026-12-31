#!/bin/bash
# build.sh OUT -- cellular (arm64, ad-hoc signed), for the boot image: /hakios/bin/cellular, and in etc/rc.jobs the line
# "/hakios/bin/cellular &" before the other jobs.
# build.sh test [BUNDLES] -- its test, on the Mac, with settings made up there; BUNDLES: also every name in iOS' own folder, as counts alone
set -e
OUT=${1:?build.sh OUT | test [BUNDLES]}
case $OUT in test | /*) ;; *) OUT=$PWD/$OUT ;; esac
FLAGS="-O1 -fobjc-arc -Wall -Wextra -Werror -framework Foundation"
SRC=$(cd "$(dirname "$0")" && pwd)
if [ "$OUT" = test ]; then
	W=$(mktemp -d)
	trap 'rm -rf "$W"' EXIT
	xcrun --sdk macosx clang $FLAGS -fsanitize=address,undefined "$SRC/cellular_test.m" -o "$W/t"
	"$W/t" "$W" ${2:+"$2"}
	exit
fi
xcrun --sdk iphoneos clang -target arm64-apple-ios26.0 $FLAGS "$SRC/cellular.m" -o "$OUT"
/usr/bin/codesign --force --sign - --identifier dev.hakios.cellular "$OUT"
/usr/bin/codesign --verify "$OUT"

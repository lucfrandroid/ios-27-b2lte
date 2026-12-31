#!/bin/bash
# build.sh OUT.ipa -- the app that asks for the SIM's PIN (dev.hakios.simpin, arm64, ad-hoc signed), to be sideloaded.
# The kernel takes a PIN from this identifier only (drivers/board/s10_cp.c, cp_pin_sysctl).
set -e
OUT=$(cd "$(dirname "${1:?build.sh OUT.ipa}")" && pwd)/$(basename "$1")
cd "$(dirname "$0")"
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
APP=$W/Payload/SimPin.app
P=$APP/Info.plist
mkdir -p "$APP"
SDK=$(xcrun --sdk iphoneos --show-sdk-path)
xcrun --sdk iphoneos clang -target arm64-apple-ios26.0 -isysroot "$SDK" -Os -fobjc-arc -Wall -Werror \
	-Wno-deprecated-declarations -framework UIKit -framework Foundation main.m -o "$APP/SimPin"
plutil -create xml1 "$P"
for kv in CFBundleIdentifier=dev.hakios.simpin CFBundleExecutable=SimPin CFBundleName=SimPin "CFBundleDisplayName=SIM PIN" \
	CFBundlePackageType=APPL CFBundleShortVersionString=1.0 CFBundleVersion=1 MinimumOSVersion=26.0 \
	CFBundleInfoDictionaryVersion=6.0; do
	plutil -insert "${kv%%=*}" -string "${kv#*=}" "$P"
done
plutil -insert UIDeviceFamily -json '[1]' "$P"
plutil -insert LSRequiresIPhoneOS -bool YES "$P"
plutil -insert UIRequiresFullScreen -bool YES "$P"
plutil -insert UILaunchScreen -json '{}' "$P"
plutil -insert CFBundleSupportedPlatforms -json '["iPhoneOS"]' "$P"
/usr/bin/codesign --force --sign - --identifier dev.hakios.simpin "$APP"
/usr/bin/codesign --verify "$APP"
rm -f "$OUT"
(cd "$W" && /usr/bin/zip -qr "$OUT" Payload)
echo "$OUT"

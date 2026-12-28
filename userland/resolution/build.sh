#!/bin/bash
# build.sh OUT.ipa -- the app that chooses the size of the picture (dev.hakios.resolution, arm64, ad-hoc signed), to be sideloaded.
# The kernel takes a size from this identifier only (drivers/board/usb_tools.c, screen_sysctl).
set -e
OUT=$(cd "$(dirname "${1:?build.sh OUT.ipa}")" && pwd)/$(basename "$1")
cd "$(dirname "$0")"
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
APP=$W/Payload/Resolution.app
P=$APP/Info.plist
mkdir -p "$APP"
SDK=$(xcrun --sdk iphoneos --show-sdk-path)
xcrun --sdk iphoneos clang -target arm64-apple-ios26.0 -isysroot "$SDK" -Os -fobjc-arc -Wall -Werror \
	-Wno-deprecated-declarations -framework UIKit -framework Foundation main.m -o "$APP/Resolution"
plutil -create xml1 "$P"
for kv in CFBundleIdentifier=dev.hakios.resolution CFBundleExecutable=Resolution CFBundleName=Resolution "CFBundleDisplayName=Résolution" \
	CFBundlePackageType=APPL CFBundleShortVersionString=1.0 CFBundleVersion=1 MinimumOSVersion=26.0 \
	CFBundleInfoDictionaryVersion=6.0; do
	plutil -insert "${kv%%=*}" -string "${kv#*=}" "$P"
done
plutil -insert UIDeviceFamily -json '[1]' "$P"
plutil -insert LSRequiresIPhoneOS -bool YES "$P"
plutil -insert UIRequiresFullScreen -bool YES "$P"
plutil -insert UILaunchScreen -json '{}' "$P"
plutil -insert CFBundleSupportedPlatforms -json '["iPhoneOS"]' "$P"
/usr/bin/codesign --force --sign - --identifier dev.hakios.resolution "$APP"
/usr/bin/codesign --verify "$APP"
rm -f "$OUT"
(cd "$W" && /usr/bin/zip -qr "$OUT" Payload)
echo "$OUT"

#!/bin/sh
# Builds the JMS583 (152d:0562) variant UNSIGNED: Driver/Info.plist is trimmed to that one USB id on a copy, the project is generated with xcodegen,
# xcodebuild runs with code signing off. Output: dist/USBSmart-jms583-unsigned.zip (+ .sha256). Needs Xcode (DriverKit SDK) and xcodegen.
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
cp -R "$ROOT/." "$W/src"; cd "$W/src"; rm -rf .git dist
python3 jms583/trim_personalities.py Driver/Info.plist
xcodegen generate
xcodebuild -project USBSmart.xcodeproj -target USBSmartHost -configuration Release \
  CODE_SIGN_STYLE=Manual CODE_SIGN_IDENTITY=- DEVELOPMENT_TEAM= CODE_SIGNING_ALLOWED=NO build
mkdir -p "$ROOT/dist"; ditto -c -k --keepParent build/Release/USBSmartJMS583.app "$ROOT/dist/USBSmart-jms583-unsigned.zip"
( cd "$ROOT/dist" && shasum -a 256 USBSmart-jms583-unsigned.zip | tee USBSmart-jms583-unsigned.zip.sha256 )
xcodebuild -version | tr '\n' ' '; echo

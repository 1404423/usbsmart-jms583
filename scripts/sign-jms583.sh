#!/bin/sh
# Signs the unsigned build and installs nothing. Two modes:
#   sign-jms583.sh adhoc  USBSmartJMS583.app                         "Sign to Run Locally": works ONLY with SIP disabled (tested, see jms583/README.md)
#   sign-jms583.sh team   USBSmartJMS583.app "<signing identity>"    your Apple Developer team: needs provisioning profiles for the app and the dext with the
#                                                              entitlements below (UNTESTED here; see packaging/release-instructions.txt of upstream)
set -eu
MODE=${1:?mode adhoc|team}; APP=${2:?path to USBSmartJMS583.app}; ID=${3:--}
[ "$MODE" = adhoc ] && ID=-
ROOT=$(cd "$(dirname "$0")/.." && pwd)
DEXT=$(find "$APP" -name '*.dext' | head -1)
[ -n "$DEXT" ] || { echo "no dext inside $APP"; exit 1; }
codesign -f -s "$ID" --options runtime --entitlements "$ROOT/Driver/USBSmartDriver.entitlements" "$DEXT"
codesign -f -s "$ID" --options runtime "$APP/Contents/MacOS/usbsmart"
codesign -f -s "$ID" --options runtime --entitlements "$ROOT/Host/USBSmartHost.entitlements" "$APP"
codesign --verify --deep --strict "$APP" && echo "signed ($MODE): $APP"

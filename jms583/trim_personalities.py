#!/usr/bin/env python3
"""Keep ONLY the JMS583 personality (152d:0562, key SAT152D0562) in Driver/Info.plist, so this fork's driver can never attach to any other disk.
Usage: trim_personalities.py Driver/Info.plist   (edits in place; build-jms583.sh runs it on a copy)"""
import plistlib, sys
p = sys.argv[1]
d = plistlib.load(open(p, "rb"))
keep = {k: v for k, v in d["IOKitPersonalities"].items() if k == "SAT152D0562"}
assert len(keep) == 1 and keep["SAT152D0562"]["IOParentMatch"]["IOPropertyMatch"] == {"idVendor": 0x152D, "idProduct": 0x0562}
d["IOKitPersonalities"] = keep
plistlib.dump(d, open(p, "wb"), fmt=plistlib.FMT_XML)
print("personalities left:", list(keep))

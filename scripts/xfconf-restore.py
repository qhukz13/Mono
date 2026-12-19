#!/usr/bin/env python3
"""xfconf-restore.py CHANNEL BACKUP.xml — reset an Xfconf channel to the exact content of a saved
perchannel XML (types, arrays and nesting preserved) using xfconf-query. Used by restore.sh."""
import subprocess, sys, xml.etree.ElementTree as ET

def q(*args, check=False):
    return subprocess.run(["xfconf-query", "-c", CH, *args], capture_output=True, text=True, check=check)

def apply(el, base):
    for prop in el.findall("property"):
        path = f"{base}/{prop.get('name')}"
        t = prop.get("type")
        if t == "array":
            args = ["-p", path, "-n", "-a"]
            for v in prop.findall("value"):
                args += ["-t", v.get("type"), "-s", v.get("value", "")]
            if len(args) > 4:
                q(*args)
        elif t not in (None, "empty"):
            q("-p", path, "-n", "-t", t, "-s", prop.get("value", ""))
        apply(prop, path)

CH, src = sys.argv[1], sys.argv[2]
root = ET.parse(src).getroot()
current = q("-l").stdout.split()
for top in sorted({"/" + p.split("/")[1] for p in current if p.startswith("/")}):
    q("-p", top, "-r", "-R")
apply(root, "")
print(f"restored {CH} from {src}")

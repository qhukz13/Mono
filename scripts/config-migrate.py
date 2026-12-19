#!/usr/bin/env python3
"""config-migrate.py DEFAULT USER [PREVIEW_DIR] — add sections/keys that exist in DEFAULT but not in USER (MONO 1 → 2).
Existing values and comments are kept. One-time layout updates: notes.width 264 → 300 (Concept C column).
Pinned repositories / git identities are taken from the design preview config when USER has none."""
import re, sys, os
def parse(text):
    sec, out = "", {}
    for l in text.splitlines():
        t = l.strip()
        if t.startswith("["): sec = t[1:t.index("]")]; out.setdefault(sec, {}); continue
        if not t or t.startswith("#") or "=" not in t: continue
        k = t.split("=", 1)[0].strip(); out.setdefault(sec, {})[k] = l
    return out
d_txt, u_txt = open(sys.argv[1]).read(), open(sys.argv[2]).read()
D, U = parse(d_txt), parse(u_txt)
lines = u_txt.rstrip("\n").split("\n")
def sec_end(name):
    start = None
    for i, l in enumerate(lines):
        t = l.strip()
        if t.startswith("["):
            if start is not None: return i
            if t[1:t.index("]")] == name: start = i
    return len(lines) if start is not None else None
for sec, keys in D.items():
    if not sec: continue
    if sec not in U:
        block = re.search(r"(?ms)^\[%s\].*?(?=^\[|\Z)" % re.escape(sec), d_txt).group(0).rstrip("\n")
        lines += ["", block]; U[sec] = keys; continue
    for k, l in keys.items():
        if k not in U[sec]:
            e = sec_end(sec)
            while e > 0 and not lines[e - 1].strip(): e -= 1
            lines.insert(e, l); U[sec][k] = l
txt = "\n".join(lines) + "\n"
# notes.width 264 -> 300
out, sec = [], ""
for l in txt.split("\n"):
    t = l.strip()
    if t.startswith("["): sec = t[1:t.index("]")]
    if sec == "notes" and re.match(r"width\s*=\s*264\b", t): l = re.sub(r"264", "300", l, count=1)
    out.append(l)
txt = "\n".join(out)
if len(sys.argv) > 3:
    pv = {}
    for f in ("mono2.toml", "mono2.local.toml"):
        p = os.path.join(sys.argv[3], f)
        if os.path.exists(p): pv.update({(s, k): v for s, kv in parse(open(p).read()).items() for k, v in kv.items()})
    def val(l): return l.split("=", 1)[1].strip()
    for (ps, pk), (us, uk) in {("projects", "pinned"): ("repos", "pinned"), ("git", "identities"): ("commits", "identities")}.items():
        if (ps, pk) in pv and re.search(r'(?m)^%s\s*=\s*""' % uk, txt):
            v = val(pv[(ps, pk)]).split("#")[0].strip()
            out, sec = [], ""
            for l in txt.split("\n"):
                t = l.strip()
                if t.startswith("["): sec = t[1:t.index("]")]
                if sec == us and re.match(r'%s\s*=\s*""' % uk, t): l = re.sub(r'""', v.replace("\\", "\\\\"), l, count=1)
                out.append(l)
            txt = "\n".join(out)
open(sys.argv[2] + ".tmp", "w").write(txt)
os.replace(sys.argv[2] + ".tmp", sys.argv[2])
print("config migrated")

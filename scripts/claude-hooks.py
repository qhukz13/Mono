#!/usr/bin/env python3
"""claude-hooks.py install|remove — add/remove the monodesk-hook entries in ~/.claude/settings.json.
Existing hooks and every other setting are preserved; a timestamped backup is written first.
The hook only records {state, ts} per session for the desktop (see src/hook.c)."""
import json, os, sys, time, shutil
P = os.path.expanduser("~/.claude/settings.json")
CMD = os.path.expanduser("~/.local/bin/monodesk-hook")
EVENTS = {"SessionStart": None, "UserPromptSubmit": None, "PreToolUse": "*", "PostToolUse": "*", "PostToolUseFailure": "*",
          "PermissionRequest": "*", "Notification": None, "Stop": None, "StopFailure": None, "SubagentStop": None, "SessionEnd": None}
def ours(h): return any("monodesk-hook" in x.get("command", "") for x in h.get("hooks", []))
def main(mode):
    s = json.load(open(P)) if os.path.exists(P) else {}
    if os.path.exists(P):
        bdir = os.path.expanduser("~/.local/share/monodesk/backups")
        os.makedirs(bdir, exist_ok=True)
        shutil.copy2(P, os.path.join(bdir, "claude-settings.%s.json" % time.strftime("%Y%m%d-%H%M%S")))
    hooks = s.setdefault("hooks", {})
    for ev in list(hooks):
        hooks[ev] = [h for h in hooks[ev] if not ours(h)]
        if not hooks[ev]: del hooks[ev]
    if mode == "install":
        for ev, matcher in EVENTS.items():
            entry = {"hooks": [{"type": "command", "command": CMD, "timeout": 5}]}
            if matcher is not None: entry = {"matcher": matcher, **entry}
            hooks.setdefault(ev, []).append(entry)
    if not hooks: s.pop("hooks", None)
    tmp = P + ".monodesk.tmp"
    with open(tmp, "w") as f: json.dump(s, f, indent=2); f.write("\n")
    os.replace(tmp, P)
    print("claude hooks", "installed" if mode == "install" else "removed")
if __name__ == "__main__":
    if len(sys.argv) != 2 or sys.argv[1] not in ("install", "remove"): sys.exit("usage: claude-hooks.py install|remove")
    main(sys.argv[1])

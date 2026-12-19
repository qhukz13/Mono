# MONO 2.0 — design exploration (checkpoint)

Branch `design/mono-2-concepts`. Nothing here is installed: the running `monodesk`, `~/.config/monodesk`,
the panel, shortcuts, autostart and every agent configuration are untouched. The production files
(`src/`, `install.sh`, `config/`, `themes/`, `scripts/`) are unchanged on this branch; `.gitignore` gained two preview entries.

```
./preview.sh A|B|C        isolated fullscreen preview window (normal window above the desktop; Q quits)
./preview.sh B --live     same, but clicks really launch zed / kitty / agents (default: shown as a toast)
./preview.sh shots        re-render all screenshots into design-review/shots/ (no window)
./preview.sh test         54 keyboard / mouse / hit-test checks on an off-screen render
./preview.sh bench        provider and render costs
xdg-open design-review/index.html     comparison viewer (static, relative paths, no server, no network)
```

Window keys: `F1/F2/F3` concept · `Super+A` or `A` Command Center · `M` music · `B` busy · `I` idle ·
`R` live agents · `T` telemetry details · `G` sessions · `Esc` closes menu → popover → secondary page → Command Center.
In the Command Center: `Tab`/`↑↓` focus, `←→` sliders, `Enter`/`Space` activate, click outside closes.
Only one preview process exists at a time (`preview.sh` stops a previous one, and the window runs in the foreground).

## Files

| Path | What |
|---|---|
| `design-review/index.html` | viewer: current desktop + A/B/C, 12 states each, keys `0–3` `←→` `F` `D` `L` |
| `design-review/shots/<C>-<NN>-<state>.png` | 36 full-resolution screenshots (1920×1080, real wallpaper) + `current-desktop.png` |
| `preview/` | prototype: `main.c` (window, interaction, states, self-test), `data.c` (providers), `draw.c` (primitives), `pop.c` (shared components in three styles), `concept_a.c`, `concept_b.c`, `concept_c.c` |
| `preview/mono2.toml` | preview-only configuration (pinned projects); `mono2.local.toml` (git-ignored) holds extra author e-mails |

States per concept: `01 playing`, `02 paused`, `03 cc` (Command Center), `04 cc2` (secondary page),
`05 git` (heatmap day hover), `06 project` (hover), `07 menu` (middle-click agent menu), `08 telemetry`
(details under load), `09 agents` (all sessions), `10 busy`, `11 idle` (no agents, no player, empty notes),
`12 real-agents` (live sessions right now).

## The three concepts

**A — Pure Minimal.** No surfaces, separators or section labels. Agent activity lives inside the existing quota
columns as one dot per session (solid = working, dim = idle, ring = waiting, ring+dot = running/unknown); every dot is
clickable. Projects are a quiet list of names on the right under the notes; branch and change counts appear only on
hover. Compact 26-week heatmap with one line of text, three whisper sparklines. Command Center: a single flat sheet of
rows; secondary page = widget toggles.

**B — Developer Workstation** (your initial preference). Transparent groups with small tracked labels and hairline
separators. One left column with a shared edge (quota → agents → projects), then a bottom band: full 52-week
heatmap (months, legend, totals) | music | system telemetry, top lines aligned. Rows show project, branch and
starship-style counts (`!` modified, `?` untracked). Command Center: grouped tiles, compact sliders, media, agent counts
with "+ new", project chips, power-profile segment; secondary page = sound output / microphone.

**C — Industrial Terminal.** Numbered modules 01–05 framed only by corner markers and dotted (dither) rules,
IBM Plex Mono everywhere, segmented indicators. Quota becomes three instrument rows; sessions and repositories are
aligned tables (`!MOD ?NEW ↑↓ AGE`). The commit map is drawn with a 4×4 Bayer ordered dither, the same digital texture
as the wallpaper. Command Center: modular NET / SESSION / AUDIO·DISPLAY / MEDIA / AGENTS / REPOS / POWER grid;
secondary page = network.

What is preserved in all three: wallpaper and protected artwork region (no widget enters it — only transient
popovers may pass over it while hovered), the music widget (same position, size, spectrum and controls), notes,
the top bar, quota data, focus mode, zero icons, strict greyscale. Scale: quota +12 % in A/B (logos 16–17 px,
values 13–13.5 pt), notes column +14 % wider in B; the music widget is unchanged (it already has the right weight).

## Real vs simulated

| Element | In the screenshots | Source |
|---|---|---|
| Git heatmap, totals, streaks, repositories per day | **real** | local repositories under `~/Projects` (22 unique after de-duplication) |
| Projects: branch, modified/staged/untracked, ahead/behind, last commit, path | **real** (busy/agents/telemetry states: Noesis branch + counts and QUANTA counts altered to test long names and density) | `git status --porcelain=v2 --branch`, `git log -1` |
| Quota values | simulated in screenshots (the live window reads the real monodesk caches) | `~/.cache/monodesk/*.json`, read-only |
| Telemetry current values, cores, memory, swap, network, top processes | **real** at render time | `/proc`, `/sys` |
| Telemetry 60 s history; busy/telemetry states (87 % CPU, 84 °C, cc1plus…) | simulated | deterministic |
| Agent sessions in states 01–11 | simulated (states a hook integration can deliver) | — |
| Agent sessions in state 12 | **real** | `~/.claude/sessions/<pid>.json` (`status: busy/idle`, `cwd`), `/proc` |
| Battery, brightness, volume, output devices, mic, BT/Wi-Fi on/off | **real**, read once when the CC opens | `/sys`, `pactl`, `bluetoothctl`, `nmcli` (read-only) |
| Wi-Fi network names | **sanitized** (`home-5G` …) | — |
| Every Command Center action (volume, outputs, toggles, profiles) | **simulated** — only the preview state changes | toast explains the real command |
| Project / agent launches | simulated by default; `--live` really runs `zed <path>`, `kitty --directory <path> [claude|codex|agy]` | — |
| Music title, spectrum, notes text | simulated | the real spectrum code in `src/music.c` is unchanged |
| Top bar | redrawn faithfully in Cairo (the live tasklist would expose window titles) | — |

Git details: candidates are `~/Projects/*` and one level below (QUANTA `repo/`, worktree folders), de-duplicated by
`git rev-parse --git-common-dir`; commits are de-duplicated by hash across clones and forks, so worktrees and
branches never double-count. Only commits authored by your identities count (global `user.email` + the e-mails in
`mono2.local.toml`); a VS Code fork with thousands of foreign commits contributes nothing. Each repository is cached
with a fingerprint of all ref tips (`~/.cache/monodesk-preview/git-activity.tsv`): unchanged repositories are never
traversed again. The UI says "local commits" / "local git · not GitHub" everywhere; GitHub contributions would come
from the GraphQL `contributionCalendar` (needs `gh` auth and network) and are not mixed in.

## Measured in the prototype (i5-4210M)

| | |
|---|---|
| telemetry sample (`/proc/stat`, `meminfo`, `net/dev`, hwmon, cpufreq) | **0.16 ms** |
| agent scan (Claude session files + `/proc` cmdlines) | **2.2 ms** |
| project status, 6 repositories | 205 ms (spawns git; worker thread in production) |
| git activity, 22 repositories | 1.7 s cold · 0.7 s warm (fingerprints only), background thread |
| system state for the Command Center (pactl/nmcli/bluetoothctl) | 117 ms, only on open (production: D-Bus) |
| full 1920×1080 frame of the preview | 16 ms (A) · 18 ms (B) · 21 ms (C) |

Production estimates (targets, not measurements): monodesk idle PSS 13.5 MiB → about **17–19 MiB (A)**,
**18–21 MiB (B)**, **19–22 MiB (C)** — still below the 25 MiB target. Idle CPU stays ~0 %: telemetry samples every
2 s only while the desktop is visible and focus mode is off, and redraws only its own small window when a quantised
value changes (≈1 small redraw / 2 s); git refreshes every 20 min (plus on demand), projects every 60 s while visible,
agents event-driven (inotify on `~/.claude/sessions` and the hook state directory). The spectrum workload is unchanged.
The Command Center is a popup created on open and destroyed on close: no cost while closed.

## Open-source solutions considered

* **Contribution graph:** GitHub GraphQL `contributionsCollection` (remote only, no unpublished commits), `gitstats`,
  `git-quick-stats`, `onefetch` (one repository at a time, CLI output). None handles many local repositories with
  clone/worktree de-duplication; a 200-line native provider with ref-fingerprint caching is lighter than any of them.
* **Telemetry:** `libgtop` (extra GNOME dependency for what is ~150 lines of `/proc` parsing), `libsensors`
  (hwmon is read directly; `sensors` is never spawned), `conky`/`btop` (separate always-on processes). Not adopted.
* **Agent activity:** Claude Code **hooks** (`SessionStart`, `PreToolUse`, `PostToolUse`, `Notification`, `Stop`,
  `SessionEnd` — documented), Claude Code's own `~/.claude/sessions/<pid>.json` (observed, undocumented), Codex
  `notify` (documented, `agent-turn-complete`) and its rollout JSONL in `~/.codex/sessions`, QUANTA's activity model
  (`quanta/activity.py`: message, thinking, tool_call, tool_result, command, file_change, permission, status, error —
  stream-based, only for sessions QUANTA itself launches; not required and not modified). Usage dashboards such as
  ccusage report tokens, not activity, and were not needed.
* **Command Center:** Eww control-centre configs (GTK daemon + DSL), SwayNC (Wayland only), rofi menus (no sliders),
  the existing xfce4-panel pulseaudio plugin (kept). Back-ends to reuse: NetworkManager and BlueZ over D-Bus,
  libpulse (already loaded by monodesk via dlopen), xfce4-power-manager for brightness (its pkexec helper owns the
  backlight; writing sysfs directly needs root), power-profiles-daemon (not installed → the control is hidden or
  shown as unavailable).

## Agent activity — how it becomes reliable later (not installed now)

1. **Claude Code, today, without hooks:** the session file gives pid, project (cwd) and `busy`/`idle`. The preview
   shows exactly that ("Working"/"Idle", state 12). The format is internal, so production treats it as optional.
2. **Claude Code, detailed:** one user-level hook command for `PreToolUse`/`PostToolUse`/`Notification`/`Stop`
   writes `~/.cache/monodesk/agents/<session>.json` = `{state, project, ts}` only. Mapping: Read/Grep/Glob → Reading,
   Edit/Write/MultiEdit → Editing, Bash classified by command *pattern* (make/cargo/ninja → Building,
   pytest/ctest/`make test` → Testing) without storing the command, `Notification` permission prompt → Needs approval,
   `Stop` → Completed, failures → Error. No prompts, code, paths beyond the project name, or tokens are stored.
3. **Codex:** `notify` hook for turn completion plus reading only the event *types* of the newest rollout file
   (command begin, patch apply, approval request). Not done now: it requires editing `~/.codex/config.toml`.
4. **Antigravity:** no documented activity interface found → process + cwd → honest "Running".
5. **Focus the terminal:** session pid → parent terminal pid → X window via `_NET_WM_PID` → `_NET_ACTIVE_WINDOW`.
   kitty's own `kitty @ focus-window` would need `allow_remote_control` (a kitty config change, so not assumed).

## Technical limitations of this checkpoint

* The preview composes everything on one surface; production keeps separate desktop windows (same positions,
  same compositor behaviour as today), plus one popup per overlay.
* Super+A is free (checked against `xfce4-keyboard-shortcuts`); the panel button needs a small panel launcher or an
  existing plugin entry calling `monodesk-ctl cc`.
* Popovers are transient and may pass over the artwork while hovered; resting widgets never do.
* In B the left column carries more weight than the right (notes + telemetry). It reads as a sidebar; if you prefer
  stricter symmetry, Projects can move under the notes (that is A's composition).
* Brightness changes in production should go through xfce4-power-manager; `xbacklight` may not work with the
  modesetting driver.

## Recommendation

**B as the base**, with three elements borrowed: C's dithered (Bayer) heatmap cells — they tie the widget to the
wallpaper better than flat grey squares; C's vertical attention bar for "Needs approval" rows; and A's rule that
anything beyond name/branch/counts appears only on hover. B has the best everyday density for developing with
several agents, keeps the wallpaper dominant, and costs moderately more than A while staying far below the 25 MiB
target. C is the most distinctive but its density works against "the wallpaper stays primary"; A is the quietest but
hides the agent state you said you want "at a glance".

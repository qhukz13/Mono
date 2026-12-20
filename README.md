# monochrome-desktop

A lightweight, strictly monochrome customisation of an existing **Void Linux + Xfce 4.20 (xfwm4, X11)** desktop,
built around the wallpaper `~/Downloads/eyesneverlie.png`. The wallpaper is not modified. Its artwork and the
Japanese caption are a protected region that no widget may cover.

![MONO 2.0 desktop](docs/mono2/desktop.png)

![Command Center](docs/mono2/command-center.png)

## What it is

| Part | Implementation |
|---|---|
| 01 AI quotas and agent sessions (top-left) | `monodesk` (C, GTK3/Cairo) |
| 02 Repositories: branch, changes, ahead/behind, open PRs/issues | `monodesk` (`git`, `gh`) |
| 03 Commit heatmap, LOCAL / GITHUB switch (bottom-left) | `monodesk` (`git`, `gh`) |
| 05 System telemetry (bottom-right) | `monodesk` (`/proc`, `/sys`) |
| Command Center (Super+A) | `monodesk` |
| 04 Quick notes (top-right, Super+N) | `monodesk` |
| Music title + audio spectrum (bottom-centre) | `monodesk` (MPRIS + libpulse-simple + built-in real FFT) |
| Clipboard history (Super+V) | `monodesk` (in memory only) |
| Focus mode (Super+Shift+F) | `monodesk` |
| Top bar: three islands | stock **xfce4-panel**, configured via xfconf + GTK CSS |
| Launcher (Super+Space) | **rofi** + theme if installed, otherwise the themed **Whisker Menu** |
| Notifications / volume and brightness OSD | **xfce4-notifyd** with the `Mono-Notify` theme, fed by the panel's pulseaudio plugin and xfce4-power-manager |
| Power menu | panel **actions** plugin (menu with confirmation) and `xfce4-session-logout` (Super+Escape) |

Everything persistent runs in **one process** (`monodesk`, about 12–14 MiB PSS). External commands run only
when quota data is due **and** the desktop is visible.

## Install / restart / status / rollback

```sh
cd ~/Projects/monochrome-desktop
./install.sh      # backup → build (make -j2) → install → panel → shortcuts → autostart → start
./restart.sh      # restart monodesk only (never the session)
./status.sh       # health, PSS, cache ages, last log lines
./restore.sh [DIR]   # restore Xfce settings from a backup (default: the ORIGINAL pre-install backup)
./uninstall.sh    # stop + remove + restore ORIGINAL (keeps ~/Notes, config, backups)
```

Requirements, all present on this machine: `gcc`, `make`, `pkg-config`, `gtk+3-devel`, `json-glib-devel`, `libX11-devel`,
and the `libpulse-simple.so.0` runtime library (loaded with dlopen, so no headers are needed).

Optional packages (need sudo): `sudo xbps-install -S xfce4-xkb-plugin network-manager-applet rofi`.
Re-run `./install.sh` afterwards: `panel.sh` adds the keyboard-layout plugin automatically, nm-applet's tray icon
stays visible, and Super+Space switches to rofi.

Backups live in `~/.local/share/monodesk/backups/<timestamp>/`. Each one holds the Xfconf XML for the panel, shortcuts,
xfwm4, desktop, notifyd, xsettings, screensaver and power manager, plus the panel directory, autostart, `gtk.css`,
the Claude status line and the package list. `ORIGINAL` points at the pristine pre-install state.
`scripts/xfconf-restore.py` rebuilds a channel from XML with the exact types and arrays. It was tested: restoring
the original panel XML into a scratch channel reproduced all 68 properties identically, and a full
`uninstall.sh` → `install.sh` cycle was run on the live session.

## Keyboard shortcuts

| Keys | Action |
|---|---|
| **Super+N** | quick-notes editor above the current window (Esc saves and closes; focus returns) |
| **Super+V** | clipboard history (type to filter, ↑/↓, Enter copies, Esc closes, Ctrl+Del forgets everything) |
| **Super+Shift+F** | focus mode: hide all widgets and stop their background work |
| **Super+Space** | application launcher |
| **Super+Escape** | session dialog (log out / restart / shut down, with confirmation) |
| volume keys | handled by the panel pulseaudio plugin (OSD via notifyd) |
| brightness keys | handled by xfce4-power-manager (OSD via notifyd) |

None of these were bound before (checked against the existing `xfce4-keyboard-shortcuts`). The layout toggle stays
`LAlt+LShift`.

Inside the notes: **Ctrl+Enter** toggles a `- [ ]` checkbox on the current line (or creates one); clicking `[ ]` toggles it;
**Ctrl+S** saves immediately.

Mouse: quota column, left click → opens that agent in kitty (interactive mode, no prompt); right click → pinned
details; middle click → refresh now; hover → details after 0.5 s. Music: hover → prev / play-pause / next.
Panel: scroll on workspaces switches workspace; scroll on the volume icon changes volume; click the clock for the calendar.

## Configuration — `~/.config/monodesk/monodesk.toml`

Changes apply live when the file is saved (rename-safe file monitor). `monodesk-ctl reload` forces a reload.

* `[colors]`: the 12 grey design tokens (`#000000` … `#FFFFFF`) used by every widget and generated CSS.
* `[fonts]`: `sans` (Inter), `mono` (IBM Plex Mono), sizes `small/body/title/value`.
* `[layout]`: wallpaper path, `panel_height`, `margin_x`, `margin_top`, `margin_bottom`, and the protected artwork region
  `protect_x0..x1 / y0..y1` (fractions of the image, mapped through the wallpaper's zoom transform) plus `protect_padding`.
  Widgets shrink so they never enter it. The positions follow the screen size, and monitor changes trigger a relayout.
* `[quota]`: `enabled`, `width`, `refresh_seconds` (default 300), `window = tightest | 5h | weekly`,
  `antigravity_group` (e.g. `"Gemini"`), `stale_after_seconds`, `terminal`, per-agent commands, `claude_capture`.
* `[notes]`: `enabled`, `path` (default `~/Notes/inbox.md`), `width`, `max_height`.
* `[music]`: `enabled`, `width_percent`, `bars`, `spectrum_height`, `fps`, `gain`, `hide_after_seconds`, `preferred_player`.
* `[clipboard]`: `enabled`, `max_entries`, `skip_secret_like`.

The panel and notification styling come from `themes/gtk-panel.css` (installed as a marked block in `~/.config/gtk-3.0/gtk.css`)
and `themes/Mono-Notify`. The panel layout comes from `scripts/panel.sh`.

Control: `monodesk-ctl notes|clipboard|focus|reload|refresh|quit|snapshot FILE|qa STATE` (D-Bus `org.gtk.Actions`).

## Data sources (quota widget)

All of them are read-only and never consume model tokens. They are the same sources the QUANTA project validated
(`quanta/claude_quota.py`, `quanta/quota.py`); QUANTA itself is not required and was not modified.

| Provider | Source | Notes |
|---|---|---|
| Claude Code | the `rate_limits` object from the official status-line JSON, persisted by `monodesk-claude-capture` (hooked into `~/.claude/statusline.sh`) | passive: updates whenever a Claude Code session refreshes its status line; only used percentages and reset times are stored, never tokens or paths. The undocumented `/api/oauth/usage` endpoint is deliberately not used. |
| OpenAI Codex | `codex app-server` → `account/rateLimits/read` (JSON-RPC over stdio) | ~0.3 CPU-s and ~1.5 s per refresh; the process is closed right after the answer |
| Google Antigravity | `agy usage --json` | ~1.0 CPU-s and ~3 s per refresh |

The APIs report **used** percent; the widget shows **remaining** (`100 − used`) and labels the window (`5h`/`7d`).
The compact view shows the tightest valid window by default. If a value is missing, or its reset time has passed,
the widget shows `—` and the details say why. Values older than `stale_after_seconds` are dimmed and marked with a
small hollow square. Values are cached in `~/.cache/monodesk/quota.json` (0600). Failures back off exponentially
(up to 30 min). Refreshes are staggered, never run concurrently, and are skipped while the desktop is covered, locked
or in focus mode; when the desktop becomes visible again, overdue data is refreshed straight away.

## Measured overhead (this machine, i5-4210M, 2026-12-19)

Measured with `scripts/measure.sh`: PSS from `/proc/*/smaps_rollup` (shared pages split fairly) and CPU ticks from
`/proc/*/stat`. Helper processes are accounted separately, including the CPU of children that already exited.
Each value is a 60–90 s window.

| Scenario | monodesk CPU (one core) | monodesk PSS |
|---|---|---|
| desktop visible, no music (idle) | 0.00 % | 13.4 MiB |
| desktop covered by maximized windows, music playing (the normal working state) | 0.01 % | 12.5 MiB |
| desktop visible, music playing (spectrum 64 bars, 20 fps) | 2.05 % (draw 1.5 %, audio 0.7 %) | 13.5 MiB |
| focus mode | 0.00 % | 13.5 MiB |
| quota refresh (per refresh, visible desktop only) | agy ≈ 1.0 CPU-s, codex ≈ 0.3 CPU-s | helper peak RSS ≈ 265 MiB for 1.5–3 s |
| startup | 115–158 ms to ready | |

Indirect costs:
* While the spectrum is **visible**, Xorg + xfwm4 recomposite its region: **about +4.5 % of a core at 20 fps**
  (+3.1 % at 12 fps), measured by alternating A/B runs against a noisy background. This is per-frame compositor work,
  so `fps` is the main lever. It drops to zero when the desktop is covered, locked or in focus mode.
* The new panel plugins (pulseaudio, power manager) run as panel wrappers of about 12 MiB PSS each. They replace
  functionality that was missing (volume control, battery), not monodesk work.

Optimisations along the way:
* real-input FFT (half-size complex FFT plus split), precomputed twiddles and `-fcx-limited-range`;
* redraw only when the quantised bar picture changes, and spectrum-only frames skip text layout;
* one Cairo fill per cell row;
* capture runs only while the player is Playing and the desktop is visible;
* screensaver/lock, maximized/fullscreen coverage (X property events, no polling) and focus mode stop all work;
* lazy quota refresh.
The spectrum went from 4.6 % to 2.05 % CPU.

## Design

Palette `#000 #080808 #101010 #181818 #242424 #303030 #555 #777 #AAA #C8C8C8 #E8E8E8 #FFF`; Inter for text and
IBM Plex Mono for numbers. No shadows, blur, glow or colour. State is expressed by brightness and weight: the low-quota
warning is white and semibold, stale values are dimmed. Corner radius is 0, except 5 px on the bottom corners of the panel islands.
The wallpaper's dithering is echoed only in the segmented quota bars and the spectrum, which is built from 2×2 px cells.
Font antialiasing was switched to grayscale (xsettings `Xft/RGBA = none`), because subpixel AA paints coloured fringes on all text.
Coloured application icons are suppressed: the window buttons are text-only, the launcher has no icons, and
third-party tray icons sit behind the systray's own overflow arrow, so only symbolic icons stay visible.
Noto Sans JP (OFL) was installed to `~/.local/share/fonts`, because the system had no Japanese font.

## Reused open source and why

* **xfce4-panel** (+ whiskermenu, pager, tasklist, clock, systray, pulseaudio, power-manager, actions plugins): already
  running and native. Islands, styling and centring were achievable with three panels (top-left / top-centre / top-right)
  and GTK CSS, so no new bar was needed (Polybar or Eww would mean extra processes and losing the Xfce plugins).
* **xfce4-notifyd**: themed instead of replaced by Dunst.
* **Whisker Menu / rofi**: launcher. Rofi is used when installed (on-demand process, zero idle cost).
* **libpulse-simple** (through pipewire-pulse), **GIO D-Bus** (MPRIS), **json-glib**, **GTK3/Cairo/Pango**: system libraries.
* **Simple Icons** (CC0) for the Claude and OpenAI marks; the **Papirus** (GPL-3) Antigravity silhouette. See `assets/logos/SOURCES.md`.
* **Noto Sans JP** (OFL).
* **CAVA** was evaluated and not installed. Its algorithm (log bands, auto-sensitivity, gravity fall-off, integral smoothing)
  is reimplemented in about 120 lines inside `monodesk`. That avoids a second always-on process and a pipe, and it needs no
  new package or sudo.
* **Conky / Eww / Polybar**: not used. Conky would need Lua or a shell for MPRIS and quotas, and Eww is a GTK3 daemon
  with its own DSL, so either would be heavier than one small C process.
* **xfce4-notes-plugin**: not installed, and it cannot render a transparent desktop note.
  **CodexBar** is macOS-only (Swift), but its approach (CLI/RPC rate-limit reads) matches what is done here.
* **xfce4-clipman**: not installed. The built-in history keeps everything in memory only and honours the
  password-manager hint, which suits "do not persist secrets" better.

## Custom code

`src/main.c` (config, helpers, visibility tracking, actions), `src/quota.c`, `src/music.c`, `src/notes.c`, `src/clip.c`
(about 2522 lines of C), plus `scripts/` (install and restore tooling, measurement, capture hook, launcher wrapper) and
`tests/fft_test.c`.

## Known limitations

* No keyboard-layout indicator or network applet in the bar until `xfce4-xkb-plugin` and `network-manager-applet` are
  installed (needs sudo). The layout switch itself (LAlt+LShift) works as before.
* The Claude quota is passive: it updates only while a Claude Code session is open. Older values are marked stale.
* Auris publishes a frozen MPRIS `Position`, so the progress line is hidden for it (it works for players that update
  Position). Auris was not modified.
* The spectrum follows the default sink monitor at capture start. A device switch is picked up at the next play or
  visibility change, or after a read error (automatic reconnect).
* "Covered" means a maximized or fullscreen window on the current workspace. Several overlapping windows that are not
  maximized still count as visible.
* The lock screen (xfce4-screensaver) was left as it is. Its dialog follows the GTK theme, and authentication was not
  touched.
* xfce4-panel cannot stretch to a continuous bar when windows are maximized, so the island layout is static (by design).

## MONO 2.0 — Industrial Terminal

Modules: 01 agents/quota · 02 repositories · 03 commits (local git, dithered) · 04 notes · 05 system · music spectrum · Command Center.
Screenshots: `docs/mono2/`. Design exploration: branch `design/mono-2-concepts`, `design-review/index.html`.

| Shortcut | Action |
|---|---|
| Super+A | Command Center (also the sliders button in the panel) |
| Super+N | notes · Esc saves and closes · click the 04 header for the large editor |
| Super+Shift+F | focus mode |

Data sources (all real, no simulation):
- **Agents** — Claude Code `~/.claude/sessions/*.json` + optional hooks (`monodesk-hook`, writes only `{state, ts}` per session to `~/.cache/monodesk/agents/`; `scripts/claude-hooks.py remove` to drop them); Codex: event *types* of the latest rollout lines; Antigravity: process only → `RUNNING`.
- **Repositories** — `git --no-optional-locks status --porcelain=v2`, asynchronous, every 90 s while visible, never fetches. Pins/order: `[repos] pinned`.
- **Commits** — local history of `~/Projects` (two levels), your identities only, deduplicated by commit hash; cached in `~/.cache/monodesk/git-activity.tsv`, refreshed every 20 min only if refs changed. Not GitHub contributions.
- **GitHub** (optional) — click `LOCAL / GITHUB` in the 03 header to show the contribution calendar instead; module 02 shows open `PR/IS` counts. One GraphQL request through the logged-in `gh` CLI every 30 min, only while the desktop is visible; the last answer is cached in `~/.cache/monodesk/github.json`. `[commits] github = false` turns all of it off.
- **System** — `/proc`, `/sys` every 2 s while visible; process list only while the details popover is open.
- **Command Center** — pactl, nmcli, bluetoothctl, xfpm-power-backlight-helper (pkexec), xfconf (notifyd DND), xflock4, xfce4-session-logout. Restart/shutdown/log out/suspend require a second press.

Rollback: `./rollback-mono1.sh` (MONO 1.0 snapshot in `~/.local/share/monodesk/mono1/`, git tag `mono-1.0`). Full removal: `./uninstall.sh` (+ `./restore.sh` for the original pre-MONO backup).

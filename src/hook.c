/* monodesk-hook — Claude Code hook command (official hooks API). Reads the hook event JSON on stdin and writes
 * ~/.cache/monodesk/agents/claude-<session_id>.json = {"state":"…","ts":N,"event":"…"}.
 * Nothing else is stored: no prompt, no tool input, no paths, no output. Bash commands are classified by
 * pattern only (build / test) and discarded. Never prints, never blocks, always exits 0. No dependencies. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>

static char in[1 << 20];

/* value of "key": "…" (first occurrence, unescaped enough for identifiers) */
static int field(const char *key, char *out, size_t n) {
  char pat[64]; snprintf(pat, sizeof pat, "\"%s\"", key);
  const char *p = strstr(in, pat);
  if (!p) return 0;
  p += strlen(pat);
  while (*p == ' ' || *p == ':' || *p == '\t' || *p == '\n') p++;
  if (*p != '"') return 0;
  p++;
  size_t i = 0;
  while (*p && *p != '"' && i + 1 < n) { if (*p == '\\' && p[1]) p++; out[i++] = *p++; }
  out[i] = 0;
  return 1;
}
static int has_word(const char *s, const char *w) {
  for (const char *p = strstr(s, w); p; p = strstr(p + 1, w)) {
    char b = p == s ? ' ' : p[-1], a = p[strlen(w)];
    if ((b == ' ' || b == ';' || b == '&' || b == '|' || b == '(' || b == '/') && (a == ' ' || a == 0 || a == ';' || a == '&' || a == '|' || a == '.' || a == ':')) return 1;
  }
  return 0;
}
static const char *classify_bash(const char *c) {
  static const char *test[] = {"pytest", "ctest", "jest", "vitest", "unittest", "tox", "nox", "phpunit", "rspec", "selftest", NULL};
  static const char *build[] = {"make", "ninja", "cmake", "meson", "gcc", "cc", "clang", "rustc", "tsc", "webpack", "vite", "esbuild", "gradle", "mvn", "xbps-src", NULL};
  if (strstr(c, "cargo test") || strstr(c, "go test") || strstr(c, "npm test") || strstr(c, "npm run test") || strstr(c, "pnpm test") ||
      strstr(c, "yarn test") || strstr(c, "make test") || strstr(c, "make check") || strstr(c, "zig build test")) return "testing";
  for (int i = 0; test[i]; i++) if (has_word(c, test[i])) return "testing";
  if (strstr(c, "cargo build") || strstr(c, "go build") || strstr(c, "npm run build") || strstr(c, "pnpm build") || strstr(c, "zig build") ||
      strstr(c, "pip install") || strstr(c, "uv sync")) return "building";
  for (int i = 0; build[i]; i++) if (has_word(c, build[i])) return "building";
  return "running";
}

int main(void) {
  size_t n = fread(in, 1, sizeof in - 1, stdin);
  in[n] = 0;
  char ev[48] = "", sid[80] = "", tool[64] = "", nt[48] = "";
  field("hook_event_name", ev, sizeof ev);
  if (!field("session_id", sid, sizeof sid) || !ev[0]) return 0;
  for (char *c = sid; *c; c++) if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '-')) return 0;
  const char *home = getenv("HOME");
  if (!home) return 0;
  char dir[512], path[640], tmp[700];
  const char *xc = getenv("XDG_CACHE_HOME");
  if (xc && *xc) snprintf(dir, sizeof dir, "%s/monodesk/agents", xc); else snprintf(dir, sizeof dir, "%s/.cache/monodesk/agents", home);
  snprintf(path, sizeof path, "%s/claude-%s.json", dir, sid);
  if (!strcmp(ev, "SessionEnd")) { unlink(path); return 0; }

  const char *st = NULL;
  if (!strcmp(ev, "SessionStart")) st = "idle";
  else if (!strcmp(ev, "UserPromptSubmit") || !strcmp(ev, "PostToolUse") || !strcmp(ev, "PostToolUseFailure") || !strcmp(ev, "SubagentStop")) st = "thinking";
  else if (!strcmp(ev, "PreToolUse")) {
    field("tool_name", tool, sizeof tool);
    if (!strcmp(tool, "Read") || !strcmp(tool, "Grep") || !strcmp(tool, "Glob") || !strcmp(tool, "LS") || !strcmp(tool, "WebFetch") || !strcmp(tool, "WebSearch")) st = "reading";
    else if (!strcmp(tool, "Edit") || !strcmp(tool, "Write") || !strcmp(tool, "MultiEdit") || !strcmp(tool, "NotebookEdit")) st = "editing";
    else if (!strcmp(tool, "Bash")) { static char cmd[4096]; st = field("command", cmd, sizeof cmd) ? classify_bash(cmd) : "running"; }
    else st = "running";
  } else if (!strcmp(ev, "PermissionRequest")) st = "waiting";
  else if (!strcmp(ev, "Notification")) {
    field("notification_type", nt, sizeof nt);
    if (!strcmp(nt, "permission_prompt")) st = "waiting";
    else if (!strcmp(nt, "idle_prompt")) st = NULL;      /* keep "completed" — the session is simply idle */
  } else if (!strcmp(ev, "Stop")) st = "completed";
  else if (!strcmp(ev, "StopFailure")) st = "error";
  if (!st) return 0;

  mkdir(dir, 0700);
  snprintf(tmp, sizeof tmp, "%s/.claude-%s.%d", dir, sid, (int)getpid());
  FILE *f = fopen(tmp, "w");
  if (!f) return 0;
  fprintf(f, "{\"state\":\"%s\",\"ts\":%lld,\"event\":\"%s\"}\n", st, (long long)time(NULL), ev);
  fclose(f);
  rename(tmp, path);
  return 0;
}

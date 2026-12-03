// =============================================================================
//  console.cpp -- the in-game command line (see console.h)
//
//  One static State, zero at load, is the whole console: a zero State is a
//  valid closed, empty console, so add() works before init() and before any
//  constructor runs. The registry sits beside it and reset() leaves it alone.
//
//  No heap: no strtod (newlib's allocates), no %f, no std::string. Floats are
//  parsed by digit count, so the parse never makes an inf or a NaN (src/ is
//  built with -ffast-math, which may assume there are none).
// =============================================================================
#include "console.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

namespace console {
namespace {

constexpr int DEFAULT_ROWS = 16;
constexpr int DEPTH_MAX    = 4;     // exec() inside a handler, this deep
constexpr int BLINK_PERIOD = 1000;  // ms: caret on for the first half
constexpr int REPLY_MAX    = 160;   // one formatted reply, before wrapping
constexpr int SHOW_MAX     = 20;    // characters of a bad argument quoted back

struct State {
  char in[INPUT_CHARS + 1];              // the line being typed
  char draft[INPUT_CHARS + 1];           // the line kept while history is browsed
  char hist[HISTORY_N][INPUT_CHARS + 1]; // a ring, newest at histHead - 1
  char log[LOG_N][LINE_CHARS + 1];       // a ring, newest at logHead - 1
  uint8_t kind[LOG_N];
  uint8_t len, cur, first;             // input length, caret, first char shown
  uint8_t histHead, histCount;
  uint8_t histSel;                     // 0 = editing; k = the entry k-1 back
  uint8_t logHead, logCount;
  uint8_t scroll;                      // lines up from the newest
  uint8_t rows;                        // the view's rows; 0 = DEFAULT_ROWS
  uint8_t depth;                       // handlers running
  bool    open;
  uint16_t blink;                      // ms into the blink period
  uint32_t rev;
  uint16_t fpsMs, fpsFrames;           // the frame-rate meter, filling
  uint16_t fpsX10;                     // its last reading
};

State s;

const Command* s_cmds[CMDS_MAX];
int  s_ncmds;
bool s_bound;

static_assert(sizeof(State) + sizeof(s_cmds) < 5 * 1024, "console RAM over 5 KB");
static_assert((int)Key::PageDown + 1 == KEY_COUNT, "KEY_COUNT out of step with Key");
static_assert((int)Kind::Info + 1 == KIND_COUNT, "KIND_COUNT out of step with Kind");
static_assert(INPUT_CHARS < 255 && LOG_N < 255 && HISTORY_N < 255, "uint8_t indexes");
static_assert(T_PAGEDOWN == 0x87, "typed-key codes are shared with the boards");

// ---- small helpers ----------------------------------------------------------

inline bool printable(char c) { return c >= 0x20 && c <= 0x7E; }
inline bool space(char c)     { return c == ' ' || c == '\t'; }
inline char lower(char c)     { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }
inline void touch()           { ++s.rev; }
inline int  rowsNow()         { return s.rows ? s.rows : DEFAULT_ROWS; }

int maxScrollFor(int rows) {
  const int m = s.logCount - rows;
  return m > 0 ? m : 0;
}

const char* histAt(int age) {   // 0 = newest; age < histCount
  return s.hist[(s.histHead - 1 - age + 2 * HISTORY_N) % HISTORY_N];
}

bool nameEq(const char* a, const char* b) {
  for (; *a && *b; ++a, ++b)
    if (lower(*a) != lower(*b)) return false;
  return *a == *b;
}

bool validName(const char* n) {
  if (!n || !*n) return false;
  int i = 0;
  for (; n[i]; ++i) {
    if (i >= NAME_CHARS) return false;
    const char c = n[i];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
      return false;
  }
  return true;
}

// The bytes up to a NUL inside size, all printable.
bool terminatedPrintable(const char* p, int size) {
  for (int i = 0; i < size; ++i) {
    if (p[i] == 0) return true;
    if (!printable(p[i])) return false;
  }
  return false;
}

// A bad argument, quoted back short and printable.
void showArg(char* out, const char* a) {
  int n = 0;
  if (a)
    for (; a[n] && n < SHOW_MAX; ++n) out[n] = printable(a[n]) ? a[n] : '?';
  if (a && a[n]) { out[n++] = '.'; out[n++] = '.'; out[n++] = '.'; }
  out[n] = 0;
}

// ---- the log ----------------------------------------------------------------

char*  s_cap = nullptr;
size_t s_capSize = 0, s_capLen = 0;

void emit(const char* p, int n, Kind k) {
  if (n < 0) n = 0;
  if (n > LINE_CHARS) n = LINE_CHARS;
  char* d = s.log[s.logHead];
  for (int i = 0; i < n; ++i) {
    const char c = p[i] == '\t' ? ' ' : p[i];
    d[i] = printable(c) ? c : '?';
  }
  d[n] = 0;
  if (s_cap && s_capLen + (size_t)n + 2 <= s_capSize) {
    memcpy(s_cap + s_capLen, d, (size_t)n);
    s_capLen += (size_t)n;
    s_cap[s_capLen++] = '\n';
    s_cap[s_capLen] = 0;
  }
  s.kind[s.logHead] = (uint8_t)k;
  s.logHead = (uint8_t)((s.logHead + 1) % LOG_N);
  if (s.logCount < LOG_N) ++s.logCount;
  // A reader scrolled back keeps the same lines in view as new ones arrive.
  if (s.scroll > 0) {
    const int m = maxScrollFor(rowsNow());
    s.scroll = (uint8_t)(s.scroll + 1 > m ? m : s.scroll + 1);
  }
  touch();
}

// One paragraph (no line breaks in it), wrapped at spaces, a word longer than
// a line cut hard. Spaces at a break are dropped on both sides.
void wrapPara(const char* p, int L, Kind k) {
  while (L > 0 && space(p[L - 1])) --L;
  bool any = false;
  while (L > LINE_CHARS) {
    int cut = 0;
    for (int i = LINE_CHARS; i > 0; --i)
      if (space(p[i])) { cut = i; break; }
    if (cut == 0) {
      emit(p, LINE_CHARS, k);
      any = true;
      p += LINE_CHARS;
      L -= LINE_CHARS;
    } else {
      int e = cut;
      while (e > 0 && space(p[e - 1])) --e;
      if (e > 0) { emit(p, e, k); any = true; }
      p += cut;
      L -= cut;
    }
    while (L > 0 && space(*p)) { ++p; --L; }
  }
  if (L > 0 || !any) emit(p, L, k);
}

__attribute__((format(printf, 2, 0)))
void vout(Kind k, const char* fmt, va_list ap) {
  // An error says so in words too, not only in its color.
  static const char kErr[] = "error: ";
  const int pre = k == Kind::Error ? (int)sizeof kErr - 1 : 0;
  char buf[REPLY_MAX + sizeof kErr];
  memcpy(buf, kErr, (size_t)pre);
  if (!fmt || vsnprintf(buf + pre, REPLY_MAX, fmt, ap) < 0) buf[pre] = 0;
  print(buf, k);
}

// ---- the registry -----------------------------------------------------------

void cmdHelp(const Args& a);
void cmdClear(const Args& a);
void cmdHistory(const Args& a);
void cmdEcho(const Args& a);

const Command kBuiltins[] = {
  {"help",    "[command]", 0, 1,        "List the commands, or show how to use one.", cmdHelp},
  {"clear",   "",          0, 0,        "Empty this log.",                             cmdClear},
  {"history", "",          0, 0,        "List the lines typed before.",               cmdHistory},
  {"echo",    "[text...]", 0, ARGS_MAX, "Print the text back.",                       cmdEcho},
};
constexpr int NBUILTIN = (int)(sizeof(kBuiltins) / sizeof(kBuiltins[0]));
constexpr int ALL_MAX  = NBUILTIN + CMDS_MAX;

// Every command in name order; out holds ALL_MAX. With a prefix, only the
// names that start with it (without case).
int sortedCommands(const Command** out, const char* prefix = nullptr, int plen = 0) {
  int n = 0;
  const int total = commandCount();
  for (int i = 0; i < total; ++i) {
    const Command* c = commandAt(i);
    if (prefix) {
      int j = 0;
      while (j < plen && c->name[j] && lower(prefix[j]) == c->name[j]) ++j;
      if (j < plen) continue;
    }
    int j = n;
    while (j > 0 && strcmp(out[j - 1]->name, c->name) > 0) { out[j] = out[j - 1]; --j; }
    out[j] = c;
    ++n;
  }
  return n;
}

// Names, two spaces apart, packed into log lines.
void listNames(const Command* const* list, int n, Kind k) {
  char line[LINE_CHARS + 1];
  int L = 0;
  for (int i = 0; i < n; ++i) {
    const char* nm = list[i]->name;
    const int ln = (int)strlen(nm);
    if (L && L + 2 + ln > LINE_CHARS) { emit(line, L, k); L = 0; }
    if (L) { line[L++] = ' '; line[L++] = ' '; }
    memcpy(line + L, nm, (size_t)ln);
    L += ln;
  }
  if (L) emit(line, L, k);
}

// Optimal string alignment distance, without case; b is a command name.
int distance(const char* a, int la, const char* b) {
  const int lb = (int)strlen(b);
  int r0[NAME_CHARS + 1], r1[NAME_CHARS + 1], r2[NAME_CHARS + 1];
  for (int j = 0; j <= lb; ++j) { r0[j] = j; r1[j] = j; r2[j] = j; }
  for (int i = 1; i <= la; ++i) {
    r2[0] = i;
    for (int j = 1; j <= lb; ++j) {
      const char ca = lower(a[i - 1]);
      int v = r1[j] + 1;
      if (r2[j - 1] + 1 < v) v = r2[j - 1] + 1;
      const int sub = r1[j - 1] + (ca == b[j - 1] ? 0 : 1);
      if (sub < v) v = sub;
      if (i > 1 && j > 1 && ca == b[j - 2] && lower(a[i - 2]) == b[j - 1] && r0[j - 2] + 1 < v)
        v = r0[j - 2] + 1;
      r2[j] = v;
    }
    memcpy(r0, r1, sizeof r0);
    memcpy(r1, r2, sizeof r1);
  }
  return r1[lb];
}

void unknown(const char* typed) {
  int la = 0;
  while (typed[la] && la < 32) ++la;
  const Command* best = nullptr;
  int bestScore = 1 << 30, bestD = 0;
  const Command* list[ALL_MAX];
  const int n = sortedCommands(list);
  for (int i = 0; i < n; ++i) {
    const int d = distance(typed, la, list[i]->name);
    // A name the typed word starts, or that starts it, wins a tie.
    int j = 0;
    while (j < la && list[i]->name[j] && lower(typed[j]) == list[i]->name[j]) ++j;
    const bool prefix = la > 0 && (j == la || list[i]->name[j] == 0);
    const int score = 2 * d - (prefix ? 1 : 0);
    if (score < bestScore) { bestScore = score; bestD = d; best = list[i]; }
  }
  char shown[SHOW_MAX + 4];
  showArg(shown, typed);
  if (!best)
    error("Unknown command \"%s\".", shown);
  else if (bestD <= 2 || bestD * 2 <= la)
    error("Unknown command \"%s\". Did you mean %s?", shown, best->name);
  else
    error("Unknown command \"%s\". Closest: %s. Type help for all.", shown, best->name);
}

void usage(const Command* c, Kind k) {
  if (c->argHelp && *c->argHelp) {
    if (k == Kind::Error) error("Usage: %s %s", c->name, c->argHelp);
    else info("Usage: %s %s", c->name, c->argHelp);
  } else {
    if (k == Kind::Error) error("Usage: %s", c->name);
    else info("Usage: %s", c->name);
  }
}

// ---- built-ins --------------------------------------------------------------

void cmdHelp(const Args& a) {
  if (a.n == 0) {
    const Command* list[ALL_MAX];
    const int n = sortedCommands(list);
    info("Commands:");
    listNames(list, n, Kind::Info);
    info("help <command> shows how to use one.");
    return;
  }
  const Command* c = find(a[0]);
  if (!c) { unknown(a[0]); return; }
  usage(c, Kind::Info);
  if (c->desc && *c->desc) print(c->desc, Kind::Info);
}

void cmdClear(const Args&) { clearLog(); }

void cmdHistory(const Args&) {
  if (s.histCount == 0) { info("No history yet."); return; }
  for (int age = s.histCount - 1; age >= 0; --age)
    info("%2d  %s", s.histCount - age, histAt(age));
}

void cmdEcho(const Args& a) {
  char buf[EXEC_CHARS + 1];
  int L = 0;
  for (int i = 0; i < a.n; ++i) {
    const char* t = a[i];
    if (i && L < EXEC_CHARS) buf[L++] = ' ';
    while (*t && L < EXEC_CHARS) buf[L++] = *t++;
  }
  buf[L] = 0;
  print(buf, Kind::Normal);
}

// ---- editing ----------------------------------------------------------------

void edited() {
  s.histSel = 0;           // an edited recall becomes the draft
  if (s.first > s.len) s.first = s.len;
  s.blink = 0;
  touch();
}

void moved() {
  s.blink = 0;
  touch();
}

void loadLine(const char* src) {
  int n = 0;
  for (int i = 0; src && src[i] && n < INPUT_CHARS; ++i)
    if (printable(src[i])) s.in[n++] = src[i];
  s.in[n] = 0;
  s.len = (uint8_t)n;
  s.cur = (uint8_t)n;
  if (s.first > s.len) s.first = s.len;
  s.blink = 0;
  touch();
}

void pushHistory(const char* line) {
  if (s.histCount > 0 && strcmp(histAt(0), line) == 0) return;
  char* d = s.hist[s.histHead];
  int n = 0;
  for (; line[n] && n < INPUT_CHARS; ++n) d[n] = line[n];
  d[n] = 0;
  s.histHead = (uint8_t)((s.histHead + 1) % HISTORY_N);
  if (s.histCount < HISTORY_N) ++s.histCount;
}

void submit() {
  // What runs, and what history keeps, is the line without outer spaces.
  int a = 0, b = s.len;
  while (a < b && s.in[a] == ' ') ++a;
  while (b > a && s.in[b - 1] == ' ') --b;
  char line[INPUT_CHARS + 1];
  memcpy(line, s.in + a, (size_t)(b - a));
  line[b - a] = 0;

  s.in[0] = 0;
  s.len = s.cur = s.first = 0;
  s.histSel = 0;
  s.draft[0] = 0;
  s.blink = 0;
  touch();
  if (!line[0]) return;

  pushHistory(line);
  s.scroll = 0;
  char echo[INPUT_CHARS + 3] = {'>', ' '};
  memcpy(echo + 2, line, (size_t)(b - a) + 1);
  print(echo, Kind::Echo);
  exec(line);
}

void historyUp() {
  if (s.histSel >= s.histCount) return;
  if (s.histSel == 0) memcpy(s.draft, s.in, (size_t)s.len + 1);
  ++s.histSel;
  loadLine(histAt(s.histSel - 1));
}

void historyDown() {
  if (s.histSel == 0) return;
  --s.histSel;
  loadLine(s.histSel == 0 ? s.draft : histAt(s.histSel - 1));
}

// Names, two spaces apart, packed into at most LIST_LINES log lines; the rest
// are counted.
constexpr int LIST_LINES = 4;
void listStrings(const char* const* names, int n, int total, Kind k) {
  char line[LINE_CHARS + 1];
  int L = 0, lines = 0, shown = 0;
  for (int i = 0; i < n; ++i) {
    const int ln = (int)strlen(names[i]);
    if (L && L + 2 + ln > LINE_CHARS) {
      if (lines + 1 >= LIST_LINES) break;
      emit(line, L, k);
      ++lines;
      L = 0;
    }
    if (L) { line[L++] = ' '; line[L++] = ' '; }
    const int c = ln > LINE_CHARS ? LINE_CHARS : ln;
    memcpy(line + L, names[i], (size_t)c);
    L += c;
    ++shown;
  }
  if (L) emit(line, L, k);
  if (total > shown) info("and %d more.", total - shown);
}

bool prefixEq(const char* name, const char* p, int plen) {
  for (int j = 0; j < plen; ++j)
    if (!name[j] || lower(name[j]) != lower(p[j])) return false;
  return true;
}

// Replaces in[ws..we) with the first `common` characters of `with`, plus a
// space when the word is now whole and nothing follows it. The caret goes
// after it. False if the line would grow past INPUT_CHARS.
bool replaceWord(int ws, int we, const char* with, int common, bool whole) {
  const bool spaceAfter = we < s.len;
  const int addSp = whole && !spaceAfter ? 1 : 0;
  const int newLen = s.len - (we - ws) + common + addSp;
  if (newLen > INPUT_CHARS) return false;
  char line[INPUT_CHARS + 1];
  memcpy(line, s.in, (size_t)ws);
  int L = ws;
  memcpy(line + L, with, (size_t)common);
  L += common;
  if (addSp) line[L++] = ' ';
  memcpy(line + L, s.in + we, (size_t)(s.len - we));
  L += s.len - we;
  line[L] = 0;
  memcpy(s.in, line, (size_t)L + 1);
  s.len = (uint8_t)L;
  s.cur = (uint8_t)(ws + common + (whole ? 1 : 0));
  if (s.cur > s.len) s.cur = s.len;
  edited();
  return true;
}

// Tab on an argument: the command's completer names what the word can be.
constexpr int CAND_MAX = 96;
void completeArg(int ws) {
  // The command: the first word.
  int ce = ws;
  while (ce < s.len && s.in[ce] != ' ') ++ce;
  char cmd[NAME_CHARS + 2];
  if (ce - ws > NAME_CHARS) return;
  memcpy(cmd, s.in + ws, (size_t)(ce - ws));
  cmd[ce - ws] = 0;
  const Command* c = find(cmd);
  if (!c || !c->complete) return;
  // The word the caret is in or just after, and which argument it is.
  int as = s.cur;
  while (as > ce && s.in[as - 1] != ' ') --as;
  for (int i = as; i < s.cur; ++i)
    if (s.in[i] == '"') return;
  int arg = 0;
  for (int i = ce; i < as; ++i)
    if (s.in[i] != ' ' && (i == ce || s.in[i - 1] == ' ')) ++arg;
  int ae = s.cur;
  while (ae < s.len && s.in[ae] != ' ') ++ae;
  const int plen = s.cur - as;

  const char* list[CAND_MAX];
  int n = 0, total = 0;
  for (int i = 0; i < 4096; ++i) {
    const char* nm = c->complete(arg, i);
    if (!nm) break;
    if (!prefixEq(nm, s.in + as, plen)) continue;
    ++total;
    if (n < CAND_MAX) list[n++] = nm;
  }
  if (total == 0) return;
  int common = (int)strlen(list[0]);
  for (int k = 1; k < n; ++k) {
    int j = 0;
    while (j < common && list[k][j] && lower(list[k][j]) == lower(list[0][j])) ++j;
    common = j;
  }
  const bool unique = total == 1;
  if (common > plen || unique) replaceWord(as, ae, list[0], common, unique);
  if (!unique) listStrings(list, n, total, Kind::Info);
  touch();
}

// Tab: completes the command name under the caret, or an argument the
// command names (Command::complete).
void complete() {
  int ws = 0;
  while (ws < s.len && s.in[ws] == ' ') ++ws;
  if (s.cur < ws) return;
  for (int i = ws; i < s.cur; ++i)
    if (s.in[i] == ' ' || s.in[i] == '"') { completeArg(ws); s.blink = 0; return; }
  int we = s.cur;
  while (we < s.len && s.in[we] != ' ') ++we;
  const int plen = s.cur - ws;

  const Command* list[ALL_MAX];
  const int n = sortedCommands(list, s.in + ws, plen);
  s.blink = 0;
  if (n == 0) return;

  int common = (int)strlen(list[0]->name);
  for (int k = 1; k < n; ++k) {
    int j = 0;
    while (j < common && list[k]->name[j] == list[0]->name[j]) ++j;
    common = j;
  }
  const bool unique = n == 1;
  const bool spaceAfter = we < s.len;   // the word is followed by a space
  const int addSp = unique && !spaceAfter ? 1 : 0;
  const int newLen = s.len - (we - ws) + common + addSp;
  if ((common > plen || unique) && newLen <= INPUT_CHARS) {
    char line[INPUT_CHARS + 1];
    int L = 0;
    memcpy(line, s.in, (size_t)ws);
    L = ws;
    memcpy(line + L, list[0]->name, (size_t)common);
    L += common;
    if (addSp) line[L++] = ' ';
    memcpy(line + L, s.in + we, (size_t)(s.len - we));
    L += s.len - we;
    line[L] = 0;
    memcpy(s.in, line, (size_t)L + 1);
    s.len = (uint8_t)L;
    s.cur = (uint8_t)(ws + common + (unique ? 1 : 0));
    if (s.cur > s.len) s.cur = s.len;
    edited();
  }
  if (!unique) listNames(list, n, Kind::Info);
  touch();
}

void page(int dir) {
  const int step = rowsNow() > 1 ? rowsNow() - 1 : 1;
  const int m = maxScrollFor(rowsNow());
  int sc = s.scroll + dir * step;
  if (sc > m) sc = m;
  if (sc < 0) sc = 0;
  s.scroll = (uint8_t)sc;
  touch();
}

}  // namespace

// ---- open and close ---------------------------------------------------------

void reset() {
  const uint32_t rev = s.rev;
  const uint8_t depth = s.depth;   // a handler may call this mid-command
  memset(&s, 0, sizeof s);
  s.depth = depth;
  s.rev = rev + 1;
}

void init() {
  reset();
  if (!s_bound) {
    s_bound = true;
    bindGameCommands();
  }
}

void open() {
  if (s.open) return;
  s.open = true;
  s.blink = 0;
  touch();
}

void close() {
  if (!s.open) return;
  s.open = false;
  s.histSel = 0;   // the line stays as it is; Up starts from it again
  touch();
}

bool isOpen() { return s.open; }

// ---- input ------------------------------------------------------------------

void feedChar(char c) {
  if (!s.open || !printable(c)) return;
  if (s.len >= INPUT_CHARS) { s.blink = 0; return; }
  memmove(s.in + s.cur + 1, s.in + s.cur, (size_t)(s.len - s.cur) + 1);
  s.in[s.cur] = c;
  ++s.len;
  ++s.cur;
  edited();
}

void feedKey(Key k) {
  if (!s.open) return;
  switch (k) {
    case Key::Backspace:
      if (s.cur == 0) { moved(); return; }
      memmove(s.in + s.cur - 1, s.in + s.cur, (size_t)(s.len - s.cur) + 1);
      --s.len;
      --s.cur;
      edited();
      return;
    case Key::Delete:
      if (s.cur >= s.len) { moved(); return; }
      memmove(s.in + s.cur, s.in + s.cur + 1, (size_t)(s.len - s.cur));
      --s.len;
      edited();
      return;
    case Key::Enter:    submit(); return;
    case Key::Escape:   close(); return;
    case Key::Left:
      if (s.cur > 0) --s.cur;
      moved();
      return;
    case Key::Right:
      if (s.cur < s.len) ++s.cur;
      moved();
      return;
    case Key::Home:     s.cur = 0; moved(); return;
    case Key::End:      s.cur = s.len; moved(); return;
    case Key::Up:       historyUp(); return;
    case Key::Down:     historyDown(); return;
    case Key::Tab:      complete(); return;
    case Key::PageUp:   page(+1); return;
    case Key::PageDown: page(-1); return;
  }
}

void feedTyped(uint8_t code) {
  if (code >= 0x20 && code <= 0x7E) { feedChar((char)code); return; }
  switch (code) {
    case T_BACKSPACE: feedKey(Key::Backspace); return;
    case T_TAB:       feedKey(Key::Tab); return;
    case T_ENTER:     feedKey(Key::Enter); return;
    case T_ESCAPE:    feedKey(Key::Escape); return;
    case T_DELETE:    feedKey(Key::Delete); return;
    case T_LEFT:      feedKey(Key::Left); return;
    case T_RIGHT:     feedKey(Key::Right); return;
    case T_UP:        feedKey(Key::Up); return;
    case T_DOWN:      feedKey(Key::Down); return;
    case T_HOME:      feedKey(Key::Home); return;
    case T_END:       feedKey(Key::End); return;
    case T_PAGEUP:    feedKey(Key::PageUp); return;
    case T_PAGEDOWN:  feedKey(Key::PageDown); return;
    default:          return;
  }
}

void setInput(const char* text) {
  loadLine(text);
  s.histSel = 0;
}

void tick(uint32_t dtMs) {
  s.blink = (uint16_t)((s.blink + dtMs % BLINK_PERIOD) % BLINK_PERIOD);
  // A frame longer than 5 s is a stall, not a frame rate.
  if (dtMs > 5000 || s.fpsFrames == 0xFFFF) { s.fpsMs = 0; s.fpsFrames = 0; return; }
  s.fpsMs = (uint16_t)(s.fpsMs + dtMs);
  ++s.fpsFrames;
  if (s.fpsMs >= 500) {
    s.fpsX10 = (uint16_t)(((uint32_t)s.fpsFrames * 10000u + s.fpsMs / 2) / s.fpsMs);
    s.fpsMs = 0;
    s.fpsFrames = 0;
  }
}

int tickFpsX10() { return s.fpsX10; }

// ---- output -----------------------------------------------------------------

void print(const char* text, Kind kind) {
  if ((uint8_t)kind >= KIND_COUNT) kind = Kind::Normal;
  const char* p = text ? text : "";
  for (;;) {
    const char* e = p;
    while (*e && *e != '\n' && *e != '\r') ++e;
    wrapPara(p, (int)(e - p), kind);
    if (!*e) break;
    if (e[0] == '\r' && e[1] == '\n') ++e;
    p = e + 1;
  }
}

void reply(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vout(Kind::Normal, fmt, ap);
  va_end(ap);
}

void error(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vout(Kind::Error, fmt, ap);
  va_end(ap);
}

void info(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vout(Kind::Info, fmt, ap);
  va_end(ap);
}

void clearLog() {
  s.logHead = 0;
  s.logCount = 0;
  s.scroll = 0;
  touch();
}

// ---- commands ---------------------------------------------------------------

bool add(const Command* c) {
  if (!c || !c->fn || !validName(c->name)) return false;
  if (c->minArgs > c->maxArgs || c->minArgs > ARGS_MAX) return false;
  if (find(c->name)) return false;
  if (s_ncmds >= CMDS_MAX) return false;
  s_cmds[s_ncmds++] = c;
  return true;
}

int commandCount() { return NBUILTIN + s_ncmds; }

const Command* commandAt(int i) {
  if (i < 0) return nullptr;
  if (i < NBUILTIN) return &kBuiltins[i];
  i -= NBUILTIN;
  return i < s_ncmds ? s_cmds[i] : nullptr;
}

const Command* find(const char* name) {
  if (!name) return nullptr;
  const int total = commandCount();
  for (int i = 0; i < total; ++i) {
    const Command* c = commandAt(i);
    if (nameEq(name, c->name)) return c;
  }
  return nullptr;
}

int tokenize(char* buf, const char** argv, int maxTokens, const char** err) {
  const char* none = nullptr;
  if (!err) err = &none;
  *err = nullptr;
  if (!buf) return 0;
  if (!argv || maxTokens < 0) maxTokens = 0;
  char* r = buf;
  char* w = buf;   // never ahead of r: quotes and escapes only shorten
  int n = 0;
  for (;;) {
    while (space(*r)) ++r;
    if (!*r) break;
    if (n >= maxTokens) { *err = "Too many arguments."; return -1; }
    argv[n++] = w;
    bool quoted = false;
    for (;;) {
      const char c = *r;
      if (!c) {
        if (quoted) { *err = "Missing closing quote."; return -1; }
        break;
      }
      if (!quoted && space(c)) { ++r; break; }
      if (c == '"') { quoted = !quoted; ++r; continue; }
      if (c == '\\' && (r[1] == '"' || r[1] == '\\')) { *w++ = r[1]; r += 2; continue; }
      *w++ = c;
      ++r;
    }
    *w++ = 0;
  }
  return n;
}

bool exec(const char* line) {
  if (!line) return false;
  if (s.depth >= DEPTH_MAX) { error("Commands nested too deep."); return false; }
  int L = 0;
  while (line[L] && L <= EXEC_CHARS) ++L;
  if (L > EXEC_CHARS) { error("Line too long: %d characters at most.", EXEC_CHARS); return false; }
  char buf[EXEC_CHARS + 1];
  memcpy(buf, line, (size_t)L + 1);

  const char* argv[ARGS_MAX + 1];
  const char* err = nullptr;
  const int n = tokenize(buf, argv, ARGS_MAX + 1, &err);
  if (n < 0) {
    if (n == -1 && err && strcmp(err, "Too many arguments.") == 0)
      error("Too many arguments: %d at most.", ARGS_MAX);
    else
      error("%s", err ? err : "Bad line.");
    return false;
  }
  if (n == 0) return false;
  const Command* c = find(argv[0]);
  if (!c) { unknown(argv[0]); return false; }
  const int maxA = c->maxArgs > ARGS_MAX ? ARGS_MAX : c->maxArgs;
  const int na = n - 1;
  if (na < c->minArgs || na > maxA) { usage(c, Kind::Error); return false; }

  Args a;
  a.n = na;
  a.v = argv + 1;
  a.name = c->name;
  ++s.depth;
  c->fn(a);
  if (s.depth) --s.depth;
  return true;
}

// ---- numbers ----------------------------------------------------------------

namespace {

int digitVal(char c, int base) {
  if (c >= '0' && c <= '9') return c - '0';
  if (base == 16) {
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  }
  return -1;
}

}  // namespace

Num parseInt(const char* s0, int32_t lo, int32_t hi, int32_t* out) {
  if (!s0 || !*s0) return Num::Empty;
  if (lo > hi) { const int32_t t = lo; lo = hi; hi = t; }
  const char* p = s0;
  bool neg = false;
  if (*p == '+' || *p == '-') { neg = *p == '-'; ++p; }
  int base = 10;
  if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) { base = 16; p += 2; }
  if (!*p) return Num::NotNumber;
  // Garbage is garbage even when it is also long, so the syntax goes first.
  for (const char* q = p; *q; ++q)
    if (digitVal(*q, base) < 0) return Num::NotNumber;
  uint64_t v = 0;
  for (; *p; ++p) {
    v = v * (uint64_t)base + (uint64_t)digitVal(*p, base);
    if (v > 0x80000000ull) return Num::TooBig;
  }
  if (!neg && v > 0x7FFFFFFFull) return Num::TooBig;
  const int64_t sv = neg ? -(int64_t)v : (int64_t)v;
  if (sv < lo || sv > hi) return Num::OutOfRange;
  if (out) *out = (int32_t)sv;
  return Num::Ok;
}

Num parseFloat(const char* s0, float lo, float hi, float* out) {
  if (!s0 || !*s0) return Num::Empty;
  if (lo > hi) { const float t = lo; lo = hi; hi = t; }
  const char* p = s0;
  bool neg = false;
  if (*p == '+' || *p == '-') { neg = *p == '-'; ++p; }
  uint64_t mant = 0;
  int sig = 0;      // significant digits in mant, 18 at most
  int exp10 = 0;    // the value is mant * 10^exp10
  int digits = 0;
  for (; *p >= '0' && *p <= '9'; ++p) {
    ++digits;
    const int d = *p - '0';
    if (sig < 18) {
      if (d || mant) { mant = mant * 10 + (uint64_t)d; ++sig; }
    } else {
      ++exp10;      // a digit past the kept ones still counts its place
    }
  }
  if (*p == '.') {
    ++p;
    for (; *p >= '0' && *p <= '9'; ++p) {
      ++digits;
      const int d = *p - '0';
      if (sig < 18) {
        if (d || mant) { mant = mant * 10 + (uint64_t)d; ++sig; }
        --exp10;
      }
    }
  }
  if (digits == 0) return Num::NotNumber;
  if (*p == 'e' || *p == 'E') {
    ++p;
    bool eneg = false;
    if (*p == '+' || *p == '-') { eneg = *p == '-'; ++p; }
    if (!(*p >= '0' && *p <= '9')) return Num::NotNumber;
    int e = 0;
    for (; *p >= '0' && *p <= '9'; ++p)
      if (e < 100000) e = e * 10 + (*p - '0');
    exp10 += eneg ? -e : e;
  }
  if (*p) return Num::NotNumber;

  double v = 0.0;
  if (mant != 0) {
    const int mag = sig - 1 + exp10;   // the leading digit's power of ten
    if (mag > 38) return Num::TooBig;
    if (mag >= -50) {
      double scale = 1.0;
      const int ae = exp10 < 0 ? -exp10 : exp10;   // 70 at most here
      for (int i = 0; i < ae; ++i) scale *= 10.0;
      v = exp10 < 0 ? (double)mant / scale : (double)mant * scale;
      if (v > 3.4028234663852886e38) return Num::TooBig;
    }
  }
  const float f = (float)(neg ? -v : v);
  if (f < lo || f > hi) return Num::OutOfRange;
  if (out) *out = f;
  return Num::Ok;
}

bool argInt(const char* s0, const char* what, int32_t lo, int32_t hi, int32_t* out) {
  if (lo > hi) { const int32_t t = lo; lo = hi; hi = t; }
  const Num r = parseInt(s0, lo, hi, out);
  if (r == Num::Ok) return true;
  if (!what) what = "value";
  char shown[SHOW_MAX + 4];
  showArg(shown, s0);
  switch (r) {
    case Num::Empty:      error("%s: missing a whole number.", what); break;
    case Num::NotNumber:  error("%s: expected a whole number, got \"%s\".", what, shown); break;
    case Num::TooBig:     error("%s: %s is too big.", what, shown); break;
    case Num::OutOfRange: error("%s: %s is out of range (%ld to %ld).", what, shown, (long)lo, (long)hi); break;
    case Num::Ok:         break;
  }
  return false;
}

bool argFloat(const char* s0, const char* what, float lo, float hi, float* out) {
  if (lo > hi) { const float t = lo; lo = hi; hi = t; }
  const Num r = parseFloat(s0, lo, hi, out);
  if (r == Num::Ok) return true;
  if (!what) what = "value";
  char shown[SHOW_MAX + 4];
  showArg(shown, s0);
  char a[24], b[24];
  switch (r) {
    case Num::Empty:      error("%s: missing a number.", what); break;
    case Num::NotNumber:  error("%s: expected a number, got \"%s\".", what, shown); break;
    case Num::TooBig:     error("%s: %s is too big.", what, shown); break;
    case Num::OutOfRange:
      error("%s: %s is out of range (%s to %s).", what, shown,
            fmtFloat(a, sizeof a, lo), fmtFloat(b, sizeof b, hi));
      break;
    case Num::Ok: break;
  }
  return false;
}

const char* fmtFloat(char* buf, size_t size, float v, int decimals) {
  if (!buf || size == 0) return "";
  if (decimals < 0) decimals = 0;
  if (decimals > 6) decimals = 6;
  double d = v;
  const bool neg = d < 0;
  if (neg) d = -d;
  char tmp[32];
  int n = 0;
  if (!(d < 1e12)) {
    const char* h = neg ? "-huge" : "huge";
    while (*h) tmp[n++] = *h++;
  } else {
    uint64_t scale = 1;
    for (int i = 0; i < decimals; ++i) scale *= 10;
    const uint64_t t = (uint64_t)(d * (double)scale + 0.5);
    uint64_t ip = t / scale, fp = t % scale;
    char ib[24];
    int il = 0;
    do { ib[il++] = (char)('0' + ip % 10); ip /= 10; } while (ip);
    if (neg && t != 0) tmp[n++] = '-';
    while (il) tmp[n++] = ib[--il];
    if (decimals > 0 && fp != 0) {
      char fb[8];
      for (int i = decimals - 1; i >= 0; --i) { fb[i] = (char)('0' + fp % 10); fp /= 10; }
      int fl = decimals;
      while (fl > 0 && fb[fl - 1] == '0') --fl;
      tmp[n++] = '.';
      for (int i = 0; i < fl; ++i) tmp[n++] = fb[i];
    }
  }
  tmp[n] = 0;
  size_t i = 0;
  for (; i + 1 < size && tmp[i]; ++i) buf[i] = tmp[i];
  buf[i] = 0;
  return buf;
}

// ---- drawing data -----------------------------------------------------------

void setViewRows(int rows) {
  if (rows < 1) rows = 1;
  if (rows > LOG_N) rows = LOG_N;
  s.rows = (uint8_t)rows;
  const int m = maxScrollFor(rows);
  if (s.scroll > m) s.scroll = (uint8_t)m;
  touch();
}

int viewRows() { return rowsNow(); }

int visibleLines(Line* out, int rows) {
  if (!out || rows <= 0) return 0;
  if (rows > LOG_N) rows = LOG_N;
  int sc = s.scroll;
  const int m = maxScrollFor(rows);
  if (sc > m) sc = m;
  int n = s.logCount - sc;
  if (n > rows) n = rows;
  if (n < 0) n = 0;
  for (int i = 0; i < n; ++i) {
    const int age = sc + (n - 1 - i);
    const int idx = (s.logHead - 1 - age + 2 * LOG_N) % LOG_N;
    out[i].text = s.log[idx];
    out[i].kind = (Kind)s.kind[idx];
  }
  return n;
}

int lineCount() { return s.logCount; }

void setCapture(char* buf, size_t size) {
  s_cap = (buf && size > 0) ? buf : nullptr;
  s_capSize = s_cap ? size : 0;
  s_capLen = 0;
  if (s_cap) s_cap[0] = 0;
}
int scroll()    { return s.scroll; }
int maxScroll() { return maxScrollFor(rowsNow()); }

int historyCount() { return s.histCount; }
const char* historyAt(int age) {
  return (age >= 0 && age < s.histCount) ? histAt(age) : nullptr;
}

const char* inputText()   { return s.in; }
int         inputLength() { return s.len; }
int         cursor()      { return s.cur; }

int inputScroll(int cols) {
  if (cols < 1) cols = 1;
  int f = s.first;
  if (s.cur < f) f = s.cur;
  if (s.cur > f + cols - 1) f = s.cur - (cols - 1);
  const int maxF = s.len + 1 - cols;   // no empty cells past the end
  if (f > maxF) f = maxF;
  if (f < 0) f = 0;
  s.first = (uint8_t)f;
  return f;
}

bool caretOn() { return s.blink < BLINK_PERIOD / 2; }

uint32_t revision() { return s.rev; }

// ---- diagnostics ------------------------------------------------------------

const char* selfCheck() {
  if (s.len > INPUT_CHARS) return "input longer than INPUT_CHARS";
  if (s.in[s.len] != 0) return "input not terminated at its length";
  for (int i = 0; i < s.len; ++i)
    if (!printable(s.in[i])) return "input holds a non-printable byte";
  if (s.cur > s.len) return "cursor past the end of the input";
  if (s.first > s.len) return "input scroll past the end of the input";
  if (!terminatedPrintable(s.draft, INPUT_CHARS + 1)) return "draft not terminated or not printable";
  if (s.histCount > HISTORY_N) return "history count past HISTORY_N";
  if (s.histHead >= HISTORY_N) return "history head out of the ring";
  if (s.histSel > s.histCount) return "history selection past the oldest entry";
  for (int age = 0; age < s.histCount; ++age) {
    const char* h = histAt(age);
    if (!terminatedPrintable(h, INPUT_CHARS + 1)) return "history entry not terminated or not printable";
    if (!h[0]) return "empty history entry";
  }
  if (s.logCount > LOG_N) return "log count past LOG_N";
  if (s.logHead >= LOG_N) return "log head out of the ring";
  for (int age = 0; age < s.logCount; ++age) {
    const int idx = (s.logHead - 1 - age + 2 * LOG_N) % LOG_N;
    if (!terminatedPrintable(s.log[idx], LINE_CHARS + 1)) return "log line not terminated or not printable";
    if (s.kind[idx] >= KIND_COUNT) return "log line kind out of range";
  }
  if (s.rows > LOG_N) return "view rows past LOG_N";
  if (s.scroll > maxScrollFor(rowsNow())) return "scroll past the oldest line";
  if (s.blink >= BLINK_PERIOD) return "blink phase out of range";
  if (s.depth > DEPTH_MAX) return "handler depth out of range";
  if (s_ncmds < 0 || s_ncmds > CMDS_MAX) return "registry count out of range";
  for (int i = 0; i < commandCount(); ++i) {
    const Command* c = commandAt(i);
    if (!c || !c->fn || !validName(c->name)) return "registry holds a bad command";
  }
  return nullptr;
}

size_t stateBytes() { return sizeof(State) + sizeof(s_cmds) + sizeof(s_ncmds) + sizeof(s_bound); }

}  // namespace console

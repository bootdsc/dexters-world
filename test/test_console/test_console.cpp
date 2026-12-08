// Host tests for the console: every key, history, completion, wrapping, the
// log ring, quoting, number parsing, the registry, and a 100,000-event fuzz
// that checks every invariant after each event.
// Run with:  pio test -e native
#include <unity.h>

#include "console.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game.h"
#include "raycast.h"
#include "world.h"

using namespace console;

// ---- the renderer and the HUD, faked ------------------------------------------
//
// The host build links no renderer: the dist, fps and diag commands reach
// these through console::setRenderHooks, and the tests read back what they
// were told.
namespace fake {
static float s_dist = raycast::MAX_DIST;
static bool  s_override = false;
static uint32_t s_period = 0, s_draw = 0, s_wire = 0;
static bool  s_diag = false;
static void  setMaxDist(float d) {
  if (d < 2.0f) d = 2.0f;
  if (d > raycast::MAX_DIST_CAP) d = raycast::MAX_DIST_CAP;
  s_dist = d;
}
static float maxDist() { return s_dist; }
static void  setDistOverride(bool on) { s_override = on; }
static bool  frameTiming(uint32_t* p, uint32_t* d, uint32_t* w) {
  *p = s_period; *d = s_draw; *w = s_wire;
  return s_period > 0;
}
static void  setDiagnostics(bool on) { s_diag = on; }
static bool  diagnostics() { return s_diag; }
}  // namespace fake

// ---- fixtures ---------------------------------------------------------------

static int  g_ping = 0;
static int  g_lastN = -1;
static char g_lastArg[3][64];
static int  g_deepCalls = 0;

static void cmdPing(const Args& a) {
  ++g_ping;
  g_lastN = a.n;
  for (int i = 0; i < 3; ++i) {
    // a[i] past the end must be "", never a bad pointer.
    strncpy(g_lastArg[i], a[i], sizeof g_lastArg[i] - 1);
    g_lastArg[i][sizeof g_lastArg[i] - 1] = 0;
  }
  reply("pong %d", a.n);
}
static void cmdDeep(const Args&) { ++g_deepCalls; exec("deep"); }
static void cmdNum(const Args& a) {
  int32_t i;
  float f;
  if (!argInt(a[0], "count", 1, 64, &i)) return;
  if (a.n > 1 && !argFloat(a[1], "speed", 0.0f, 2.5f, &f)) return;
  reply("ok %ld", (long)i);
}
static void cmdWipe(const Args&) { reset(); }
static void cmdShut(const Args&) { close(); }

static const Command kPing  = {"ping", "[a] [b]", 0, 2, "Count a call.", cmdPing};
static const Command kPong  = {"pong", "", 0, 0, "Another p.", cmdPing};
static const Command kSpawn = {"spool", "<what>", 1, 1, "Spool.", cmdPing};
static const Command kSpawnAll = {"spoolall", "", 0, 0, "Spool all.", cmdPing};
static const Command kDeep  = {"deep", "", 0, 0, "Calls itself.", cmdDeep};
static const Command kNum   = {"num", "<count> [speed]", 1, 2, "Parses numbers.", cmdNum};
static const Command kWipe  = {"wipe", "", 0, 0, "Resets mid-command.", cmdWipe};
static const Command kShut  = {"shut", "", 0, 0, "Closes mid-command.", cmdShut};

static void registerOnce() {
  static bool done = false;
  if (done) return;
  done = true;
  TEST_ASSERT_TRUE(add(&kPing));
  TEST_ASSERT_TRUE(add(&kPong));
  TEST_ASSERT_TRUE(add(&kSpawn));
  TEST_ASSERT_TRUE(add(&kSpawnAll));
  TEST_ASSERT_TRUE(add(&kDeep));
  TEST_ASSERT_TRUE(add(&kNum));
  TEST_ASSERT_TRUE(add(&kWipe));
  TEST_ASSERT_TRUE(add(&kShut));
}

void setUp(void) {
  registerOnce();
  init();
  setViewRows(16);
  open();
  g_ping = 0;
  g_lastN = -1;
  g_deepCalls = 0;
}
void tearDown(void) {}

static void type(const char* t) { while (*t) feedChar(*t++); }
static void run(const char* t) { type(t); feedKey(Key::Enter); }

// The log line `age` lines up from the newest, or "" past the oldest.
static const char* lineBack(int age, Kind* kind = nullptr) {
  Line out[LOG_N];
  const int n = visibleLines(out, LOG_N);
  // visibleLines respects scroll; callers here keep scroll at 0.
  if (age < 0 || age >= n) return "";
  if (kind) *kind = out[n - 1 - age].kind;
  return out[n - 1 - age].text;
}

// The last n log lines joined by single spaces: a reply that wrapped, whole.
static const char* joinBack(int n) {
  static char buf[LOG_N * (LINE_CHARS + 1) + 1];
  int L = 0;
  buf[0] = 0;
  for (int age = n - 1; age >= 0; --age) {
    const char* t = lineBack(age);
    if (L) buf[L++] = ' ';
    while (*t) buf[L++] = *t++;
    buf[L] = 0;
  }
  return buf;
}

static bool logHas(const char* needle) {
  Line out[LOG_N];
  const int n = visibleLines(out, LOG_N);
  for (int i = 0; i < n; ++i)
    if (strstr(out[i].text, needle)) return true;
  return false;
}

// The newest log text, read across wrapped lines, ends with `want`.
static void assertTail(const char* want) {
  const char* j = joinBack(6);
  const size_t lj = strlen(j), lw = strlen(want);
  if (lj < lw || strcmp(j + lj - lw, want) != 0) {
    static char m[1024];
    snprintf(m, sizeof m, "wanted the log to end \"%s\", it ends \"%s\"", want, j);
    TEST_FAIL_MESSAGE(m);
  }
}

static void checkOk() {
  const char* e = selfCheck();
  if (e) TEST_FAIL_MESSAGE(e);
}

// ---- open, close, typing ----------------------------------------------------

static void test_closed_console_ignores_input(void) {
  close();
  TEST_ASSERT_FALSE(isOpen());
  type("abc");
  feedKey(Key::Enter);
  TEST_ASSERT_EQUAL_INT(0, inputLength());
  open();
  TEST_ASSERT_TRUE(isOpen());
  type("ab");
  feedKey(Key::Escape);   // Escape closes, the line stays for next time
  TEST_ASSERT_FALSE(isOpen());
  open();
  TEST_ASSERT_EQUAL_STRING("ab", inputText());
  checkOk();
}

static void test_only_printable_ascii_is_typed(void) {
  const char bad[] = {'\n', '\r', '\t', 0x1B, 0x7F, (char)0x80, (char)0xFF, 0x01};
  for (char c : bad) feedChar(c);
  feedChar(0);
  TEST_ASSERT_EQUAL_INT(0, inputLength());
  feedChar(' ');
  feedChar('~');
  TEST_ASSERT_EQUAL_STRING(" ~", inputText());
  checkOk();
}

static void test_cursor_keys_and_editing(void) {
  type("abc");
  TEST_ASSERT_EQUAL_INT(3, cursor());
  feedKey(Key::Left);
  feedKey(Key::Left);
  feedChar('X');
  TEST_ASSERT_EQUAL_STRING("aXbc", inputText());
  TEST_ASSERT_EQUAL_INT(2, cursor());
  feedKey(Key::Home);
  TEST_ASSERT_EQUAL_INT(0, cursor());
  feedKey(Key::Left);                 // stays at 0
  TEST_ASSERT_EQUAL_INT(0, cursor());
  feedKey(Key::Backspace);            // nothing before the caret
  TEST_ASSERT_EQUAL_STRING("aXbc", inputText());
  feedKey(Key::Delete);               // deletes 'a'
  TEST_ASSERT_EQUAL_STRING("Xbc", inputText());
  TEST_ASSERT_EQUAL_INT(0, cursor());
  feedKey(Key::End);
  TEST_ASSERT_EQUAL_INT(3, cursor());
  feedKey(Key::Right);                // stays at the end
  TEST_ASSERT_EQUAL_INT(3, cursor());
  feedKey(Key::Delete);               // nothing after the caret
  TEST_ASSERT_EQUAL_STRING("Xbc", inputText());
  feedKey(Key::Backspace);
  TEST_ASSERT_EQUAL_STRING("Xb", inputText());
  TEST_ASSERT_EQUAL_INT(2, cursor());
  feedKey(Key::Left);
  feedKey(Key::Right);
  TEST_ASSERT_EQUAL_INT(2, cursor());
  checkOk();
}

static void test_input_stops_at_its_limit(void) {
  for (int i = 0; i < INPUT_CHARS + 15; ++i) feedChar((char)('a' + i % 26));
  TEST_ASSERT_EQUAL_INT(INPUT_CHARS, inputLength());
  TEST_ASSERT_EQUAL_INT(INPUT_CHARS, (int)strlen(inputText()));
  feedKey(Key::Home);
  feedChar('Z');                      // full: ignored, mid-line too
  TEST_ASSERT_EQUAL_INT('a', inputText()[0]);
  checkOk();
}

static void test_enter_runs_echoes_and_clears(void) {
  run("  ping one  ");
  TEST_ASSERT_EQUAL_INT(1, g_ping);
  TEST_ASSERT_EQUAL_INT(1, g_lastN);
  TEST_ASSERT_EQUAL_STRING("one", g_lastArg[0]);
  TEST_ASSERT_EQUAL_STRING("", g_lastArg[1]);
  TEST_ASSERT_EQUAL_STRING("", g_lastArg[2]);
  TEST_ASSERT_EQUAL_INT(0, inputLength());
  TEST_ASSERT_EQUAL_INT(0, cursor());
  Kind k;
  TEST_ASSERT_EQUAL_STRING("pong 1", lineBack(0, &k));
  TEST_ASSERT_EQUAL_INT((int)Kind::Normal, (int)k);
  TEST_ASSERT_EQUAL_STRING("> ping one", lineBack(1, &k));
  TEST_ASSERT_EQUAL_INT((int)Kind::Echo, (int)k);
  TEST_ASSERT_EQUAL_STRING("ping one", historyAt(0));
  checkOk();
}

static void test_blank_enter_does_nothing(void) {
  run("    ");
  TEST_ASSERT_EQUAL_INT(0, lineCount());
  TEST_ASSERT_EQUAL_INT(0, historyCount());
  TEST_ASSERT_EQUAL_INT(0, inputLength());
  feedKey(Key::Enter);
  TEST_ASSERT_EQUAL_INT(0, lineCount());
  checkOk();
}

static void test_command_names_ignore_case(void) {
  run("PiNg");
  TEST_ASSERT_EQUAL_INT(1, g_ping);
  TEST_ASSERT_NOT_NULL(find("HELP"));
  TEST_ASSERT_NULL(find("hel"));
  TEST_ASSERT_NULL(find(nullptr));
}

// ---- history ----------------------------------------------------------------

static void test_history_up_down_and_draft(void) {
  run("echo a");
  run("echo b");
  run("echo c");
  type("draft");
  feedKey(Key::Up);
  TEST_ASSERT_EQUAL_STRING("echo c", inputText());
  TEST_ASSERT_EQUAL_INT(6, cursor());
  feedKey(Key::Up);
  TEST_ASSERT_EQUAL_STRING("echo b", inputText());
  feedKey(Key::Up);
  TEST_ASSERT_EQUAL_STRING("echo a", inputText());
  feedKey(Key::Up);                   // the oldest stays
  TEST_ASSERT_EQUAL_STRING("echo a", inputText());
  feedKey(Key::Down);
  TEST_ASSERT_EQUAL_STRING("echo b", inputText());
  feedKey(Key::Down);
  TEST_ASSERT_EQUAL_STRING("echo c", inputText());
  feedKey(Key::Down);                 // back to the draft
  TEST_ASSERT_EQUAL_STRING("draft", inputText());
  TEST_ASSERT_EQUAL_INT(5, cursor());
  feedKey(Key::Down);                 // nothing newer
  TEST_ASSERT_EQUAL_STRING("draft", inputText());
  checkOk();
}

static void test_history_edit_becomes_the_draft(void) {
  run("echo a");
  run("echo b");
  feedKey(Key::Up);
  feedChar('x');
  TEST_ASSERT_EQUAL_STRING("echo bx", inputText());
  feedKey(Key::Up);                   // browsing starts over from the edit
  TEST_ASSERT_EQUAL_STRING("echo b", inputText());
  feedKey(Key::Down);
  TEST_ASSERT_EQUAL_STRING("echo bx", inputText());
  TEST_ASSERT_EQUAL_STRING("echo b", historyAt(0));   // history untouched
  checkOk();
}

static void test_history_keeps_thirty_two_and_skips_repeats(void) {
  feedKey(Key::Up);                   // empty history: nothing
  TEST_ASSERT_EQUAL_INT(0, inputLength());
  char line[16];
  // UI_SPEC 6: the history walks 32 entries. Four more lines than it holds,
  // so the ring wraps and "echo 4" is the oldest kept.
  TEST_ASSERT_EQUAL_INT(32, HISTORY_N);
  const int pushed = HISTORY_N + 4;
  for (int i = 0; i < pushed; ++i) { snprintf(line, sizeof line, "echo %d", i); run(line); }
  TEST_ASSERT_EQUAL_INT(HISTORY_N, historyCount());
  char newest[16], before[16];
  snprintf(newest, sizeof newest, "echo %d", pushed - 1);
  snprintf(before, sizeof before, "echo %d", pushed - 2);
  TEST_ASSERT_EQUAL_STRING(newest, historyAt(0));
  TEST_ASSERT_EQUAL_STRING("echo 4", historyAt(HISTORY_N - 1));
  TEST_ASSERT_NULL(historyAt(HISTORY_N));
  TEST_ASSERT_NULL(historyAt(-1));
  run(newest);                        // the same as the newest: not added
  TEST_ASSERT_EQUAL_STRING(before, historyAt(1));
  for (int i = 0; i < HISTORY_N + 10; ++i) feedKey(Key::Up);
  TEST_ASSERT_EQUAL_STRING("echo 4", inputText());
  checkOk();
}

static void test_history_command_lists_oldest_first(void) {
  run("echo one");
  run("history");
  TEST_ASSERT_EQUAL_STRING(" 2  history", lineBack(0));
  TEST_ASSERT_EQUAL_STRING(" 1  echo one", lineBack(1));
}

// ---- tab completion ---------------------------------------------------------

static void test_tab_completes_a_unique_name(void) {
  type("ec");
  feedKey(Key::Tab);
  TEST_ASSERT_EQUAL_STRING("echo ", inputText());
  TEST_ASSERT_EQUAL_INT(5, cursor());
  setInput("  EC");                   // leading spaces and capitals
  feedKey(Key::Tab);
  TEST_ASSERT_EQUAL_STRING("  echo ", inputText());
  setInput("pi x");                   // a space already follows the word
  feedKey(Key::Home);
  feedKey(Key::Right);
  feedKey(Key::Right);
  feedKey(Key::Tab);
  TEST_ASSERT_EQUAL_STRING("ping x", inputText());
  TEST_ASSERT_EQUAL_INT(5, cursor());
  checkOk();
}

static void test_tab_extends_and_lists_several(void) {
  const int before = lineCount();
  type("spo");
  feedKey(Key::Tab);
  TEST_ASSERT_EQUAL_STRING("spool", inputText());   // common prefix, no space
  TEST_ASSERT_EQUAL_INT(5, cursor());
  TEST_ASSERT_EQUAL_STRING("spool  spoolall", lineBack(0));
  TEST_ASSERT_EQUAL_INT(before + 1, lineCount());
  setInput("h");
  feedKey(Key::Tab);                  // help, history: nothing to add
  TEST_ASSERT_EQUAL_STRING("h", inputText());
  TEST_ASSERT_EQUAL_STRING("heal  help  history", lineBack(0));
  checkOk();
}

static void test_tab_on_empty_line_lists_every_command(void) {
  feedKey(Key::Tab);
  TEST_ASSERT_EQUAL_INT(0, inputLength());
  TEST_ASSERT_TRUE(logHas("clear"));
  TEST_ASSERT_TRUE(logHas("spoolall"));
}

static void test_tab_in_arguments_or_no_match_does_nothing(void) {
  type("echo he");
  feedKey(Key::Tab);
  TEST_ASSERT_EQUAL_STRING("echo he", inputText());
  setInput("zz");
  feedKey(Key::Tab);
  TEST_ASSERT_EQUAL_STRING("zz", inputText());
  setInput("\"ec");
  feedKey(Key::Tab);
  TEST_ASSERT_EQUAL_STRING("\"ec", inputText());
  TEST_ASSERT_EQUAL_INT(0, lineCount());
  checkOk();
}

static void test_tab_never_overflows_the_line(void) {
  char line[INPUT_CHARS + 1];
  memset(line, 'x', INPUT_CHARS);
  memcpy(line, "sp ", 3);
  line[INPUT_CHARS] = 0;
  setInput(line);
  feedKey(Key::Home);
  feedKey(Key::Right);
  feedKey(Key::Right);
  feedKey(Key::Tab);                  // "spool" would not fit
  TEST_ASSERT_EQUAL_INT(INPUT_CHARS, inputLength());
  TEST_ASSERT_EQUAL_STRING(line, inputText());
  checkOk();
}

// ---- the log: wrapping, ring, scroll ----------------------------------------

static void test_wrap_at_spaces(void) {
  print("the quick brown fox jumps over the lazy dog and keeps on running far away");
  // 38 is the most a line holds; the break is at the last space that fits.
  TEST_ASSERT_EQUAL_INT(2, lineCount());
  TEST_ASSERT_EQUAL_STRING("the quick brown fox jumps over the", lineBack(1));
  TEST_ASSERT_EQUAL_STRING("lazy dog and keeps on running far away", lineBack(0));
  checkOk();
}

static void test_wrap_cuts_long_words_and_keeps_breaks(void) {
  char word[121];
  memset(word, 'w', 120);
  word[120] = 0;
  print(word);
  TEST_ASSERT_EQUAL_INT(4, lineCount());
  TEST_ASSERT_EQUAL_INT(LINE_CHARS, (int)strlen(lineBack(3)));
  TEST_ASSERT_EQUAL_INT(LINE_CHARS, (int)strlen(lineBack(2)));
  TEST_ASSERT_EQUAL_INT(LINE_CHARS, (int)strlen(lineBack(1)));
  TEST_ASSERT_EQUAL_INT(120 - 3 * LINE_CHARS, (int)strlen(lineBack(0)));
  clearLog();
  print("one\ntwo\r\nthree\n");
  TEST_ASSERT_EQUAL_INT(4, lineCount());
  TEST_ASSERT_EQUAL_STRING("one", lineBack(3));
  TEST_ASSERT_EQUAL_STRING("two", lineBack(2));
  TEST_ASSERT_EQUAL_STRING("three", lineBack(1));
  TEST_ASSERT_EQUAL_STRING("", lineBack(0));
  clearLog();
  print("");
  print(nullptr);
  TEST_ASSERT_EQUAL_INT(2, lineCount());
  clearLog();
  const char odd[] = {'a', '\t', 'b', 0x01, (char)0xE9, 'c', 0};
  print(odd);
  TEST_ASSERT_EQUAL_STRING("a b??c", lineBack(0));
  clearLog();
  // A line of exactly 46 stays one line; 47 with a space at 46 breaks there.
  char exact[LINE_CHARS + 1];
  memset(exact, 'e', LINE_CHARS);
  exact[LINE_CHARS] = 0;
  print(exact);
  TEST_ASSERT_EQUAL_INT(1, lineCount());
  char spaced[80];
  snprintf(spaced, sizeof spaced, "%s tail", exact);
  print(spaced);
  TEST_ASSERT_EQUAL_STRING(exact, lineBack(1));
  TEST_ASSERT_EQUAL_STRING("tail", lineBack(0));
  checkOk();
}

static void test_wrap_never_starts_a_line_with_spaces(void) {
  char t[200];
  int n = 0;
  for (int i = 0; i < 12; ++i) n += snprintf(t + n, sizeof t - (size_t)n, "word%d     ", i);
  print(t);
  Line out[LOG_N];
  const int k = visibleLines(out, LOG_N);
  for (int i = 0; i < k; ++i) {
    TEST_ASSERT_TRUE((int)strlen(out[i].text) <= LINE_CHARS);
    TEST_ASSERT_NOT_EQUAL(' ', out[i].text[0]);
    const size_t L = strlen(out[i].text);
    TEST_ASSERT_TRUE(L == 0 || out[i].text[L - 1] != ' ');
  }
  checkOk();
}

static void test_log_ring_wraps_around(void) {
  char line[16];
  for (int i = 0; i < 200; ++i) { snprintf(line, sizeof line, "L%d", i); print(line); }
  TEST_ASSERT_EQUAL_INT(LOG_N, lineCount());
  Line out[LOG_N];
  const int n = visibleLines(out, LOG_N);
  TEST_ASSERT_EQUAL_INT(LOG_N, n);
  for (int i = 0; i < n; ++i) {
    snprintf(line, sizeof line, "L%d", 200 - LOG_N + i);
    TEST_ASSERT_EQUAL_STRING(line, out[i].text);
  }
  // More rows than lines: only the lines there are.
  clearLog();
  print("a");
  print("b");
  TEST_ASSERT_EQUAL_INT(2, visibleLines(out, 10));
  TEST_ASSERT_EQUAL_STRING("a", out[0].text);
  TEST_ASSERT_EQUAL_STRING("b", out[1].text);
  TEST_ASSERT_EQUAL_INT(0, visibleLines(out, 0));
  TEST_ASSERT_EQUAL_INT(0, visibleLines(out, -3));
  TEST_ASSERT_EQUAL_INT(0, visibleLines(nullptr, 5));
  checkOk();
}

static void test_page_up_and_down(void) {
  char line[16];
  for (int i = 0; i < 40; ++i) { snprintf(line, sizeof line, "L%d", i); print(line); }
  setViewRows(10);
  TEST_ASSERT_EQUAL_INT(30, maxScroll());
  feedKey(Key::PageUp);
  TEST_ASSERT_EQUAL_INT(9, scroll());
  Line out[10];
  int n = visibleLines(out, 10);
  TEST_ASSERT_EQUAL_INT(10, n);
  TEST_ASSERT_EQUAL_STRING("L30", out[9].text);   // the bottom row, 9 up
  TEST_ASSERT_EQUAL_STRING("L21", out[0].text);
  for (int i = 0; i < 10; ++i) feedKey(Key::PageUp);
  TEST_ASSERT_EQUAL_INT(30, scroll());
  n = visibleLines(out, 10);
  TEST_ASSERT_EQUAL_STRING("L0", out[0].text);
  feedKey(Key::PageDown);
  TEST_ASSERT_EQUAL_INT(21, scroll());
  for (int i = 0; i < 10; ++i) feedKey(Key::PageDown);
  TEST_ASSERT_EQUAL_INT(0, scroll());
  // Scrolled back, new lines keep the same lines in view.
  feedKey(Key::PageUp);
  print("new");
  TEST_ASSERT_EQUAL_INT(10, scroll());
  n = visibleLines(out, 10);
  TEST_ASSERT_EQUAL_STRING("L30", out[9].text);
  // Running a command brings the view back down.
  run("ping");
  TEST_ASSERT_EQUAL_INT(0, scroll());
  // A taller view clamps the scroll.
  feedKey(Key::PageUp);
  setViewRows(LOG_N + 50);
  TEST_ASSERT_EQUAL_INT(LOG_N, viewRows());
  TEST_ASSERT_EQUAL_INT(0, scroll());
  setViewRows(-4);
  TEST_ASSERT_EQUAL_INT(1, viewRows());
  feedKey(Key::PageUp);               // a one-row page still moves one line
  TEST_ASSERT_EQUAL_INT(1, scroll());
  checkOk();
}

// ---- quoting ----------------------------------------------------------------

static void test_tokenizer_quotes_and_escapes(void) {
  const char* v[8];
  const char* err = nullptr;
  char b1[] = "  a  b\tc  ";
  TEST_ASSERT_EQUAL_INT(3, tokenize(b1, v, 8, &err));
  TEST_ASSERT_EQUAL_STRING("a", v[0]);
  TEST_ASSERT_EQUAL_STRING("b", v[1]);
  TEST_ASSERT_EQUAL_STRING("c", v[2]);
  char b2[] = "say \"hello  world\" x";
  TEST_ASSERT_EQUAL_INT(3, tokenize(b2, v, 8, &err));
  TEST_ASSERT_EQUAL_STRING("hello  world", v[1]);
  TEST_ASSERT_EQUAL_STRING("x", v[2]);
  char b3[] = "\"\" end";
  TEST_ASSERT_EQUAL_INT(2, tokenize(b3, v, 8, &err));
  TEST_ASSERT_EQUAL_STRING("", v[0]);
  char b4[] = "a\"b c\"d";
  TEST_ASSERT_EQUAL_INT(1, tokenize(b4, v, 8, &err));
  TEST_ASSERT_EQUAL_STRING("ab cd", v[0]);
  char b5[] = "\\\"q\\\" back\\\\slash \\n";
  TEST_ASSERT_EQUAL_INT(3, tokenize(b5, v, 8, &err));
  TEST_ASSERT_EQUAL_STRING("\"q\"", v[0]);
  TEST_ASSERT_EQUAL_STRING("back\\slash", v[1]);
  TEST_ASSERT_EQUAL_STRING("\\n", v[2]);
  char b6[] = "say \"open";
  TEST_ASSERT_EQUAL_INT(-1, tokenize(b6, v, 8, &err));
  TEST_ASSERT_EQUAL_STRING("Missing closing quote.", err);
  char b7[] = "1 2 3 4";
  TEST_ASSERT_EQUAL_INT(-1, tokenize(b7, v, 3, &err));
  char b8[] = "    ";
  TEST_ASSERT_EQUAL_INT(0, tokenize(b8, v, 8, &err));
  TEST_ASSERT_NULL(err);
  TEST_ASSERT_EQUAL_INT(0, tokenize(nullptr, v, 8, &err));
  char b9[] = "x";
  TEST_ASSERT_EQUAL_INT(-1, tokenize(b9, nullptr, 8, nullptr));
  char b10[] = "trailing\\";
  TEST_ASSERT_EQUAL_INT(1, tokenize(b10, v, 8, &err));
  TEST_ASSERT_EQUAL_STRING("trailing\\", v[0]);
}

static void test_quoted_arguments_reach_the_command(void) {
  run("ping \"two words\" \"\"");
  TEST_ASSERT_EQUAL_INT(2, g_lastN);
  TEST_ASSERT_EQUAL_STRING("two words", g_lastArg[0]);
  TEST_ASSERT_EQUAL_STRING("", g_lastArg[1]);
  run("echo \"a  b\" c");
  TEST_ASSERT_EQUAL_STRING("a  b c", lineBack(0));
  run("echo \"open");
  Kind k;
  TEST_ASSERT_EQUAL_STRING("error: Missing closing quote.", lineBack(0, &k));
  TEST_ASSERT_EQUAL_INT((int)Kind::Error, (int)k);
  run("echo 1 2 3 4 5 6 7 8 9");
  TEST_ASSERT_EQUAL_STRING("error: Too many arguments: 8 at most.", lineBack(0));
}

// ---- numbers ----------------------------------------------------------------

static void test_parse_int_edges(void) {
  int32_t v = 777;
  const int32_t MN = (int32_t)0x80000000, MX = 0x7FFFFFFF;
  TEST_ASSERT_EQUAL_INT((int)Num::Ok, (int)parseInt("0", MN, MX, &v));
  TEST_ASSERT_EQUAL_INT(0, v);
  TEST_ASSERT_EQUAL_INT((int)Num::Ok, (int)parseInt("-0", MN, MX, &v));
  TEST_ASSERT_EQUAL_INT((int)Num::Ok, (int)parseInt("+42", MN, MX, &v));
  TEST_ASSERT_EQUAL_INT(42, v);
  TEST_ASSERT_EQUAL_INT((int)Num::Ok, (int)parseInt("-17", MN, MX, &v));
  TEST_ASSERT_EQUAL_INT(-17, v);
  TEST_ASSERT_EQUAL_INT((int)Num::Ok, (int)parseInt("2147483647", MN, MX, &v));
  TEST_ASSERT_EQUAL_INT32(MX, v);
  TEST_ASSERT_EQUAL_INT((int)Num::Ok, (int)parseInt("-2147483648", MN, MX, &v));
  TEST_ASSERT_EQUAL_INT32(MN, v);
  TEST_ASSERT_EQUAL_INT((int)Num::Ok, (int)parseInt("000123", MN, MX, &v));
  TEST_ASSERT_EQUAL_INT(123, v);
  TEST_ASSERT_EQUAL_INT((int)Num::Ok, (int)parseInt("0x1F", MN, MX, &v));
  TEST_ASSERT_EQUAL_INT(31, v);
  TEST_ASSERT_EQUAL_INT((int)Num::Ok, (int)parseInt("-0X10", MN, MX, &v));
  TEST_ASSERT_EQUAL_INT(-16, v);
  v = 777;
  TEST_ASSERT_EQUAL_INT((int)Num::TooBig, (int)parseInt("2147483648", MN, MX, &v));
  TEST_ASSERT_EQUAL_INT((int)Num::TooBig, (int)parseInt("-2147483649", MN, MX, &v));
  TEST_ASSERT_EQUAL_INT((int)Num::TooBig, (int)parseInt("99999999999999999999999999", MN, MX, &v));
  TEST_ASSERT_EQUAL_INT((int)Num::TooBig, (int)parseInt("0xFFFFFFFF", MN, MX, &v));
  TEST_ASSERT_EQUAL_INT((int)Num::Empty, (int)parseInt("", MN, MX, &v));
  TEST_ASSERT_EQUAL_INT((int)Num::Empty, (int)parseInt(nullptr, MN, MX, &v));
  const char* garbage[] = {"-", "+", "--5", "12a", "a12", "1.5", " 5", "5 ", "1e3", "0x", "0xG",
                           "99999999999999999999x", "\"5\"", "\xd9\xa3"};
  for (const char* g : garbage)
    TEST_ASSERT_EQUAL_INT_MESSAGE((int)Num::NotNumber, (int)parseInt(g, MN, MX, &v), g);
  TEST_ASSERT_EQUAL_INT((int)Num::OutOfRange, (int)parseInt("65", 1, 64, &v));
  TEST_ASSERT_EQUAL_INT((int)Num::OutOfRange, (int)parseInt("0", 1, 64, &v));
  TEST_ASSERT_EQUAL_INT((int)Num::OutOfRange, (int)parseInt("-1", 0, 10, &v));
  TEST_ASSERT_EQUAL_INT(777, v);      // never written on failure
  TEST_ASSERT_EQUAL_INT((int)Num::Ok, (int)parseInt("5", 10, 1, &v));   // bounds given backwards
  TEST_ASSERT_EQUAL_INT(5, v);
  TEST_ASSERT_EQUAL_INT((int)Num::Ok, (int)parseInt("5", 1, 10, nullptr));
}

static void test_parse_float_edges(void) {
  float f = 7.0f;
  const float BIG = 3.4e38f;
  TEST_ASSERT_EQUAL_INT((int)Num::Ok, (int)parseFloat("1.5", -BIG, BIG, &f));
  TEST_ASSERT_EQUAL_FLOAT(1.5f, f);
  TEST_ASSERT_EQUAL_INT((int)Num::Ok, (int)parseFloat("-0.25", -BIG, BIG, &f));
  TEST_ASSERT_EQUAL_FLOAT(-0.25f, f);
  TEST_ASSERT_EQUAL_INT((int)Num::Ok, (int)parseFloat(".5", -BIG, BIG, &f));
  TEST_ASSERT_EQUAL_FLOAT(0.5f, f);
  TEST_ASSERT_EQUAL_INT((int)Num::Ok, (int)parseFloat("5.", -BIG, BIG, &f));
  TEST_ASSERT_EQUAL_FLOAT(5.0f, f);
  TEST_ASSERT_EQUAL_INT((int)Num::Ok, (int)parseFloat("+1e3", -BIG, BIG, &f));
  TEST_ASSERT_EQUAL_FLOAT(1000.0f, f);
  TEST_ASSERT_EQUAL_INT((int)Num::Ok, (int)parseFloat("1E-2", -BIG, BIG, &f));
  TEST_ASSERT_FLOAT_WITHIN(1e-7f, 0.01f, f);
  TEST_ASSERT_EQUAL_INT((int)Num::Ok, (int)parseFloat("-1.5e+2", -BIG, BIG, &f));
  TEST_ASSERT_EQUAL_FLOAT(-150.0f, f);
  TEST_ASSERT_EQUAL_INT((int)Num::Ok, (int)parseFloat("0.000", -BIG, BIG, &f));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, f);
  TEST_ASSERT_EQUAL_INT((int)Num::Ok, (int)parseFloat("0.0001234", -BIG, BIG, &f));
  TEST_ASSERT_FLOAT_WITHIN(1e-10f, 0.0001234f, f);
  TEST_ASSERT_EQUAL_INT((int)Num::Ok, (int)parseFloat("123456789012345678901234567890", -BIG, BIG, &f));
  TEST_ASSERT_FLOAT_WITHIN(1e23f, 1.2345679e29f, f);
  TEST_ASSERT_EQUAL_INT((int)Num::Ok, (int)parseFloat("3.4e38", -BIG, BIG, &f));
  TEST_ASSERT_EQUAL_INT((int)Num::Ok, (int)parseFloat("1e-60", -BIG, BIG, &f));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, f);
  TEST_ASSERT_EQUAL_INT((int)Num::Ok, (int)parseFloat("0e999999999", -BIG, BIG, &f));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, f);
  f = 7.0f;
  TEST_ASSERT_EQUAL_INT((int)Num::TooBig, (int)parseFloat("3.5e38", -BIG, BIG, &f));
  TEST_ASSERT_EQUAL_INT((int)Num::TooBig, (int)parseFloat("1e39", -BIG, BIG, &f));
  TEST_ASSERT_EQUAL_INT((int)Num::TooBig, (int)parseFloat("-1e999999999", -BIG, BIG, &f));
  TEST_ASSERT_EQUAL_INT((int)Num::TooBig, (int)parseFloat("1234567890123456789012345678901234567890", -BIG, BIG, &f));
  TEST_ASSERT_EQUAL_INT((int)Num::Empty, (int)parseFloat("", -BIG, BIG, &f));
  TEST_ASSERT_EQUAL_INT((int)Num::Empty, (int)parseFloat(nullptr, -BIG, BIG, &f));
  const char* garbage[] = {"nan", "inf", "-inf", "1e", "1e+", ".", "-", "--1", "1.2.3",
                           "e5", "1 ", " 1", "0x10", "1,5", "1f"};
  for (const char* g : garbage)
    TEST_ASSERT_EQUAL_INT_MESSAGE((int)Num::NotNumber, (int)parseFloat(g, -BIG, BIG, &f), g);
  TEST_ASSERT_EQUAL_INT((int)Num::OutOfRange, (int)parseFloat("2.6", 0.0f, 2.5f, &f));
  TEST_ASSERT_EQUAL_INT((int)Num::OutOfRange, (int)parseFloat("-0.1", 0.0f, 2.5f, &f));
  TEST_ASSERT_EQUAL_FLOAT(7.0f, f);   // never written on failure
}

static void test_arg_helpers_reply_clear_errors(void) {
  run("num abc");
  assertTail("error: count: expected a whole number, got \"abc\".");
  run("num 99");
  assertTail("error: count: 99 is out of range (1 to 64).");
  run("num 99999999999");
  assertTail("error: count: 99999999999 is too big.");
  run("num \"\"");
  assertTail("error: count: missing a whole number.");
  run("num 5 fast");
  assertTail("error: speed: expected a number, got \"fast\".");
  run("num 5 2.75");
  assertTail("error: speed: 2.75 is out of range (0 to 2.5).");
  run("num 5 1e40");
  assertTail("error: speed: 1e40 is too big.");
  run("num 5 2.5");
  TEST_ASSERT_EQUAL_STRING("ok 5", lineBack(0));
  run("num 123456789012345678901234567890");
  assertTail("error: count: 12345678901234567890... is too big.");
  checkOk();
}

static void test_fmt_float(void) {
  char b[24];
  TEST_ASSERT_EQUAL_STRING("1.5", fmtFloat(b, sizeof b, 1.5f));
  TEST_ASSERT_EQUAL_STRING("2", fmtFloat(b, sizeof b, 2.0f));
  TEST_ASSERT_EQUAL_STRING("-0.125", fmtFloat(b, sizeof b, -0.125f));
  TEST_ASSERT_EQUAL_STRING("0", fmtFloat(b, sizeof b, 0.0004f));
  TEST_ASSERT_EQUAL_STRING("0", fmtFloat(b, sizeof b, -0.0004f));
  TEST_ASSERT_EQUAL_STRING("3", fmtFloat(b, sizeof b, 2.6f, 0));
  TEST_ASSERT_EQUAL_STRING("0.333333", fmtFloat(b, sizeof b, 1.0f / 3.0f, 9));
  TEST_ASSERT_EQUAL_STRING("huge", fmtFloat(b, sizeof b, 1e13f));
  TEST_ASSERT_EQUAL_STRING("-huge", fmtFloat(b, sizeof b, -3e38f));
  TEST_ASSERT_EQUAL_STRING("12", fmtFloat(b, 3, 12345.0f));   // cut to fit
  TEST_ASSERT_EQUAL_STRING("", fmtFloat(nullptr, 0, 1.0f));
}

// ---- commands and the registry ----------------------------------------------

static void test_unknown_command_suggests_the_closest(void) {
  TEST_ASSERT_FALSE(exec("hlep"));
  assertTail("error: Unknown command \"hlep\". Did you mean help?");
  exec("ech");
  assertTail("error: Unknown command \"ech\". Did you mean echo?");
  exec("SPOOLAL");   // 56 characters: wraps at the last space that fits
  TEST_ASSERT_EQUAL_STRING("error: Unknown command \"SPOOLAL\". Did", lineBack(1));
  TEST_ASSERT_EQUAL_STRING("you mean spoolall?", lineBack(0));
  exec("qqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqq");
  TEST_ASSERT_TRUE(strstr(joinBack(3), "Unknown command \"qqqqqqqqqqqqqqqqqqqq...\". Closest: ") != nullptr);
  TEST_ASSERT_TRUE(strstr(joinBack(3), "Type help for all.") != nullptr);
  Kind k;
  lineBack(0, &k);
  TEST_ASSERT_EQUAL_INT((int)Kind::Error, (int)k);
}

static void test_builtins(void) {
  run("help");
  TEST_ASSERT_TRUE(logHas("Commands:"));
  TEST_ASSERT_TRUE(logHas("help  history"));
  TEST_ASSERT_EQUAL_STRING("help <command> shows how to use one.", lineBack(0));
  run("help ECHO");
  TEST_ASSERT_EQUAL_STRING("Usage: echo [text...]", lineBack(1));
  TEST_ASSERT_EQUAL_STRING("Print the text back.", lineBack(0));
  run("help clear");
  TEST_ASSERT_EQUAL_STRING("Usage: clear", lineBack(1));
  run("help nosuch");
  TEST_ASSERT_TRUE(strstr(joinBack(2), "Unknown command \"nosuch\"") != nullptr);
  run("echo");
  TEST_ASSERT_EQUAL_STRING("", lineBack(0));
  run("echo hi   there");
  TEST_ASSERT_EQUAL_STRING("hi there", lineBack(0));
  run("clear");
  TEST_ASSERT_EQUAL_INT(0, lineCount());
  TEST_ASSERT_EQUAL_INT(0, scroll());
  checkOk();
}

static void test_wrong_argument_count_shows_usage(void) {
  run("spool");
  Kind k;
  TEST_ASSERT_EQUAL_STRING("error: Usage: spool <what>", lineBack(0, &k));
  TEST_ASSERT_EQUAL_INT((int)Kind::Error, (int)k);
  run("spool a b");
  TEST_ASSERT_EQUAL_STRING("error: Usage: spool <what>", lineBack(0));
  run("clear now");
  TEST_ASSERT_EQUAL_STRING("error: Usage: clear", lineBack(0));
  TEST_ASSERT_EQUAL_INT(0, g_ping);
}

static void test_exec_from_code(void) {
  TEST_ASSERT_TRUE(exec("ping a b"));
  TEST_ASSERT_EQUAL_INT(2, g_lastN);
  TEST_ASSERT_FALSE(exec(""));
  TEST_ASSERT_FALSE(exec("   "));
  TEST_ASSERT_FALSE(exec(nullptr));
  TEST_ASSERT_EQUAL_INT(0, historyCount());   // no history from code
  char longLine[EXEC_CHARS + 10];
  memset(longLine, 'a', sizeof longLine - 1);
  longLine[sizeof longLine - 1] = 0;
  TEST_ASSERT_FALSE(exec(longLine));
  assertTail("error: Line too long: 120 characters at most.");
  checkOk();
}

static void test_nested_exec_is_bounded(void) {
  run("deep");
  TEST_ASSERT_EQUAL_INT(4, g_deepCalls);
  TEST_ASSERT_EQUAL_STRING("error: Commands nested too deep.", lineBack(0));
  TEST_ASSERT_TRUE(exec("ping"));     // depth is back to zero
  checkOk();
}

static void test_handlers_may_reset_or_close(void) {
  run("wipe");
  TEST_ASSERT_FALSE(isOpen());
  TEST_ASSERT_EQUAL_INT(0, historyCount());
  TEST_ASSERT_TRUE(exec("ping"));
  checkOk();
  open();
  run("shut");
  TEST_ASSERT_FALSE(isOpen());
  checkOk();
}

static void test_view_data(void) {
  // The field shows `cols` characters and always holds the caret.
  for (int i = 0; i < 50; ++i) feedChar((char)('a' + i % 26));
  TEST_ASSERT_EQUAL_INT(50 - 43, inputScroll(44));   // caret in the last cell
  feedKey(Key::Home);
  TEST_ASSERT_EQUAL_INT(0, inputScroll(44));
  feedKey(Key::End);
  TEST_ASSERT_EQUAL_INT(7, inputScroll(44));
  for (int i = 0; i < 10; ++i) feedKey(Key::Left);   // caret 40: still inside
  TEST_ASSERT_EQUAL_INT(7, inputScroll(44));
  for (int i = 0; i < 45; ++i) feedKey(Key::Backspace);
  TEST_ASSERT_EQUAL_INT(0, inputScroll(44));
  TEST_ASSERT_EQUAL_INT(0, inputScroll(0));
  TEST_ASSERT_EQUAL_INT(0, inputScroll(-7));
  // Blink: solid after a key, off in the second half, solid again on a key.
  feedChar('x');
  TEST_ASSERT_TRUE(caretOn());
  tick(499);
  TEST_ASSERT_TRUE(caretOn());
  tick(2);
  TEST_ASSERT_FALSE(caretOn());
  tick(500);
  TEST_ASSERT_TRUE(caretOn());
  tick(4000000000u);
  feedKey(Key::Left);
  TEST_ASSERT_TRUE(caretOn());
  // The revision moves on every visible change, and not on a no-op read.
  const uint32_t r = revision();
  feedChar('y');
  TEST_ASSERT_NOT_EQUAL(r, revision());
  const uint32_t r2 = revision();
  inputText();
  cursor();
  TEST_ASSERT_EQUAL_UINT32(r2, revision());
  checkOk();
}

static void test_out_of_range_key_is_ignored(void) {
  type("ab");
  feedKey((Key)200);
  feedKey((Key)KEY_COUNT);
  TEST_ASSERT_EQUAL_STRING("ab", inputText());
  checkOk();
}

// The board code space reaches the same keys.
static void test_feed_typed_routes_every_code(void) {
  feedTyped('a');
  feedTyped('b');
  feedTyped('c');
  feedTyped(T_LEFT);
  feedTyped(T_BACKSPACE);
  TEST_ASSERT_EQUAL_STRING("ac", inputText());
  feedTyped(T_HOME);
  TEST_ASSERT_EQUAL_INT(0, cursor());
  feedTyped(T_DELETE);
  TEST_ASSERT_EQUAL_STRING("c", inputText());
  feedTyped(T_END);
  feedTyped(T_RIGHT);
  TEST_ASSERT_EQUAL_INT(1, cursor());
  setInput("ec");
  feedTyped(T_TAB);
  TEST_ASSERT_EQUAL_STRING("echo ", inputText());
  feedTyped('x');
  feedTyped(T_ENTER);
  TEST_ASSERT_EQUAL_STRING("x", lineBack(0));
  feedTyped(T_UP);
  TEST_ASSERT_EQUAL_STRING("echo x", inputText());
  feedTyped(T_DOWN);
  TEST_ASSERT_EQUAL_STRING("", inputText());
  for (int i = 0; i < 30; ++i) print("line");
  feedTyped(T_PAGEUP);
  TEST_ASSERT_TRUE(scroll() > 0);
  feedTyped(T_PAGEDOWN);
  TEST_ASSERT_EQUAL_INT(0, scroll());
  // Every other code is ignored: no text, no key.
  for (int c = 0; c < 256; ++c) {
    const bool known = (c >= 0x20 && c <= 0x7E) || c == T_BACKSPACE || c == T_TAB ||
                       c == T_ENTER || c == T_ESCAPE || c == T_DELETE ||
                       (c >= T_LEFT && c <= T_PAGEDOWN);
    if (known) continue;
    feedTyped((uint8_t)c);
  }
  TEST_ASSERT_EQUAL_INT(0, inputLength());
  TEST_ASSERT_TRUE(isOpen());
  feedTyped(T_ESCAPE);
  TEST_ASSERT_FALSE(isOpen());
  checkOk();
}

static void test_state_fits_the_budget(void) {
  TEST_ASSERT_TRUE(stateBytes() < 5 * 1024);
  char msg[64];
  snprintf(msg, sizeof msg, "console state %u bytes on the host", (unsigned)stateBytes());
  TEST_MESSAGE(msg);
}

static void test_init_binds_once(void) {
  const int n = commandCount();
  init();
  init();
  TEST_ASSERT_EQUAL_INT(n, commandCount());
}

// Runs last: it fills the registry.
static void test_add_rejects_bad_entries_and_overflow(void) {
  static const Command noFn    = {"nofn", "", 0, 0, "", nullptr};
  static const Command upper   = {"Upper", "", 0, 0, "", cmdPing};
  static const Command spaced  = {"two words", "", 0, 0, "", cmdPing};
  static const Command empty   = {"", "", 0, 0, "", cmdPing};
  static const Command noName  = {nullptr, "", 0, 0, "", cmdPing};
  static const Command tooLong = {"abcdefghijklmnop", "", 0, 0, "", cmdPing};
  static const Command dupe    = {"help", "", 0, 0, "", cmdPing};
  static const Command dupe2   = {"ping", "", 0, 0, "", cmdPing};
  static const Command minMax  = {"minmax", "", 3, 1, "", cmdPing};
  static const Command tooMany = {"toomany", "", ARGS_MAX + 1, 200, "", cmdPing};
  TEST_ASSERT_FALSE(add(nullptr));
  TEST_ASSERT_FALSE(add(&noFn));
  TEST_ASSERT_FALSE(add(&upper));
  TEST_ASSERT_FALSE(add(&spaced));
  TEST_ASSERT_FALSE(add(&empty));
  TEST_ASSERT_FALSE(add(&noName));
  TEST_ASSERT_FALSE(add(&tooLong));
  TEST_ASSERT_FALSE(add(&dupe));
  TEST_ASSERT_FALSE(add(&dupe2));
  TEST_ASSERT_FALSE(add(&minMax));
  TEST_ASSERT_FALSE(add(&tooMany));
  // A command whose maxArgs is past ARGS_MAX takes ARGS_MAX.
  static const Command wide = {"wide", "[x...]", 0, 250, "", cmdPing};
  TEST_ASSERT_TRUE(add(&wide));
  TEST_ASSERT_TRUE(exec("wide 1 2 3 4 5 6 7 8"));
  TEST_ASSERT_EQUAL_INT(8, g_lastN);

  static Command fill[CMDS_MAX];
  static char names[CMDS_MAX][8];
  int added = 0;
  for (int i = 0; i < CMDS_MAX; ++i) {
    snprintf(names[i], sizeof names[i], "f%d", i);
    fill[i] = {names[i], "", 0, 0, "", cmdPing};
    if (add(&fill[i])) ++added;
  }
  TEST_ASSERT_EQUAL_INT(CMDS_MAX, commandCount() - 4);   // 4 built-ins
  TEST_ASSERT_TRUE(added < CMDS_MAX);
  TEST_ASSERT_NULL(commandAt(commandCount()));
  TEST_ASSERT_NULL(commandAt(-1));
  // Help still lists a full registry without overrunning anything.
  run("help");
  run("f");
  feedKey(Key::Tab);
  checkOk();
}

// ---- fuzz -------------------------------------------------------------------

static uint32_t g_rng = 0x9E3779B9u;
static uint32_t rnd() {
  g_rng ^= g_rng << 13;
  g_rng ^= g_rng >> 17;
  g_rng ^= g_rng << 5;
  return g_rng;
}

static void checkAll(int step) {
  char where[96];
  const char* e = selfCheck();
  if (e) {
    snprintf(where, sizeof where, "step %d: %s", step, e);
    TEST_FAIL_MESSAGE(where);
  }
  const int len = inputLength();
  TEST_ASSERT_TRUE(len >= 0 && len <= INPUT_CHARS);
  TEST_ASSERT_EQUAL_INT(len, (int)strlen(inputText()));
  TEST_ASSERT_TRUE(cursor() >= 0 && cursor() <= len);
  TEST_ASSERT_TRUE(scroll() >= 0 && scroll() <= maxScroll());
  TEST_ASSERT_TRUE(lineCount() >= 0 && lineCount() <= LOG_N);
  TEST_ASSERT_TRUE(historyCount() >= 0 && historyCount() <= HISTORY_N);
}

static void test_fuzz_100k_random_chars_and_keys(void) {
  static const char spicy[] = " \"\\ehlpcioxyrsatwnd0123456789-.+e";
  static const char* lines[] = {
    "echo \"a b\" c", "help", "help ec", "history", "clear", "num 12 1.5", "num x y",
    "num 99999999999 1e99", "deep", "\"unterminated", "ec", "h", "sp", "ping \"\" \"\"",
    "wipe", "shut", "echo 1 2 3 4 5 6 7 8 9", "", "   ", "hlep",
  };
  const int nLines = (int)(sizeof lines / sizeof lines[0]);
  Line out[LOG_N + 8];
  int events = 0;
  for (int step = 0; events < 100000; ++step) {
    if (!isOpen()) open();
    const uint32_t r = rnd() % 1000;
    if (r < 560) {
      const uint32_t m = rnd() % 10;
      if (m < 1) {
        feedChar((char)(rnd() & 0xFF));                         // any byte
      } else if (m < 2) {
        const uint8_t code = (uint8_t)(rnd() & 0xFF);           // any board code
        if (code != T_ENTER || rnd() % 3 == 0) feedTyped(code);
      } else {
        feedChar(m < 6 ? (char)(0x20 + rnd() % 95)              // printable
                       : spicy[rnd() % (sizeof spicy - 1)]);    // command-like
      }
      ++events;
    } else if (r < 900) {
      // Enter is rarer than the rest, so lines grow long enough to wrap.
      Key k = (Key)(rnd() % KEY_COUNT);
      if (k == Key::Enter && rnd() % 3) k = Key::Left;
      if (k == Key::Escape && rnd() % 4) k = Key::Right;
      feedKey(k);
      ++events;
    } else if (r < 930) {
      setInput(lines[rnd() % nLines]);
      feedKey(rnd() % 2 ? Key::Enter : Key::Tab);
      ++events;
    } else if (r < 945) {
      setViewRows((int)(rnd() % 90) - 10);
    } else if (r < 960) {
      tick(rnd() % 5000);
    } else if (r < 975) {
      const int rows = (int)(rnd() % (LOG_N + 8)) - 4;
      const int n = visibleLines(out, rows);
      TEST_ASSERT_TRUE(n >= 0 && n <= (rows > 0 ? rows : 0) && n <= lineCount());
      for (int i = 0; i < n; ++i) {
        TEST_ASSERT_NOT_NULL(out[i].text);
        TEST_ASSERT_TRUE((int)strlen(out[i].text) <= LINE_CHARS);
        TEST_ASSERT_TRUE((int)out[i].kind < KIND_COUNT);
      }
    } else if (r < 990) {
      const int cols = (int)(rnd() % 80) - 5;
      const int f = inputScroll(cols);
      const int c = cols < 1 ? 1 : cols;
      TEST_ASSERT_TRUE(f >= 0 && f <= inputLength());
      TEST_ASSERT_TRUE(cursor() >= f && cursor() <= f + c - 1);
    } else {
      // Raw text from code: control bytes, high bytes, long runs, no NUL.
      char junk[301];
      const int n = (int)(rnd() % 300);
      for (int i = 0; i < n; ++i) {
        char c = (char)(rnd() & 0xFF);
        if (c == 0) c = ' ';
        junk[i] = c;
      }
      junk[n] = 0;
      if (rnd() % 2) print(junk, (Kind)(rnd() % 6));
      else exec(junk);
    }
    checkAll(step);
  }
  // Still a working console afterwards.
  init();
  open();
  run("echo still here");
  TEST_ASSERT_EQUAL_STRING("still here", lineBack(0));
}

static void test_fuzz_parsers_and_tokenizer(void) {
  static const char alpha[] = "0123456789+-.eExX\" \\abf";
  char buf[64], copy[64];
  const char* v[ARGS_MAX + 1];
  for (int i = 0; i < 100000; ++i) {
    const int n = (int)(rnd() % 40);
    for (int k = 0; k < n; ++k)
      buf[k] = rnd() % 8 ? alpha[rnd() % (sizeof alpha - 1)] : (char)(1 + rnd() % 255);
    buf[n] = 0;
    int32_t iv = 12345;
    const Num ri = parseInt(buf, -1000, 1000, &iv);
    if (ri == Num::Ok) TEST_ASSERT_TRUE(iv >= -1000 && iv <= 1000);
    else TEST_ASSERT_EQUAL_INT(12345, iv);
    float fv = 0.5f;
    const Num rf = parseFloat(buf, -10.0f, 10.0f, &fv);
    if (rf == Num::Ok) TEST_ASSERT_TRUE(fv >= -10.0f && fv <= 10.0f);
    else TEST_ASSERT_EQUAL_FLOAT(0.5f, fv);
    memcpy(copy, buf, (size_t)n + 1);
    const char* err = nullptr;
    const int t = tokenize(copy, v, ARGS_MAX + 1, &err);
    TEST_ASSERT_TRUE(t >= -1 && t <= ARGS_MAX + 1);
    if (t < 0) TEST_ASSERT_NOT_NULL(err);
    for (int k = 0; k < t; ++k) {
      TEST_ASSERT_TRUE(v[k] >= copy && v[k] <= copy + n);
      TEST_ASSERT_TRUE(v[k] + strlen(v[k]) <= copy + n);
    }
  }
}

// ---- the game commands, against a real run ------------------------------------

static game::State g_run;

// The run every command test starts from: seed 12345, generated once.
static void freshRun() {
  static bool made = false;
  static game::State s_made;
  if (!made) {
    game::begin(g_run, 12345);
    s_made = g_run;
    made = true;
  }
  // The world grid is shared, not in the State: put it back as generated.
  world::generate(12345);
  g_run = s_made;
  setGame(&g_run);
  clearLog();
}

static int aliveMobs(uint8_t kind = 255) {
  int n = 0;
  for (int i = 0; i < game::MAX_MOBS; ++i)
    if (g_run.mobs[i].alive && (kind == 255 || g_run.mobs[i].kind == kind)) ++n;
  return n;
}

static void test_game_commands_need_a_game(void) {
  setGame(nullptr);
  static const char* const kCmds[] = {
    "give stone", "time day", "tp 5 5", "spawn zombie", "kill", "heal", "god", "points 5",
    "newworld 3", "seed", "quest",
  };
  for (const char* c : kCmds) {
    clearLog();
    run(c);
    Kind k;
    TEST_ASSERT_EQUAL_STRING_MESSAGE("error: No game is running.", lineBack(0, &k), c);
    TEST_ASSERT_EQUAL_INT((int)Kind::Error, (int)k);
  }
  checkOk();
}

// The v4 toys by their typed names: each one lands on the bar.
static void test_give_names_every_toy(void) {
  static const char* const kNames[] = {
    "speed_juice", "jump_juice", "glow_juice", "big_juice", "tiny_juice", "bouncy_juice",
    "plunger", "bubble_wand", "ball_cannon", "waystone", "map_compass", "hat_box", "pet_rock",
  };
  TEST_ASSERT_EQUAL_INT(game::SI_COUNT - game::SI_JUICE_SPEED, (int)(sizeof kNames / sizeof kNames[0]));
  for (int i = 0; i < (int)(sizeof kNames / sizeof kNames[0]); ++i) {
    freshRun();
    char line[40], want[48];
    snprintf(line, sizeof line, "give %s", kNames[i]);
    snprintf(want, sizeof want, "Gave 1 %s.", kNames[i]);
    run(line);
    TEST_ASSERT_EQUAL_STRING(want, lineBack(0));
    TEST_ASSERT_TRUE(game::onBar(g_run, (uint8_t)(game::SI_JUICE_SPEED + i)));
  }
  checkOk();
}

static void test_give_puts_items_on_the_bar(void) {
  freshRun();
  const uint16_t before = g_run.inv[world::B_STONE];
  run("give stone 5");
  TEST_ASSERT_EQUAL_STRING("Gave 5 stone.", lineBack(0));
  TEST_ASSERT_EQUAL_INT(before + 5, g_run.inv[world::B_STONE]);
  run("GIVE Stone");                       // names without case, count 1
  TEST_ASSERT_EQUAL_STRING("Gave 1 stone.", lineBack(0));
  TEST_ASSERT_EQUAL_INT(before + 6, g_run.inv[world::B_STONE]);
  bool onBar = false;
  for (int i = 0; i < game::SLOT_N; ++i) onBar |= g_run.slot[i] == world::B_STONE;
  TEST_ASSERT_TRUE(onBar);

  run("give iron_pick");
  TEST_ASSERT_EQUAL_STRING("Gave 1 iron_pick.", lineBack(0));
  const uint8_t pick = game::toolId(game::TK_PICK, game::TT_IRON);
  int slot = -1;
  for (int i = 0; i < game::SLOT_N; ++i) if (g_run.slot[i] == pick) slot = i;
  TEST_ASSERT_TRUE(slot >= 0);
  TEST_ASSERT_EQUAL_INT(game::toolInfo(game::TK_PICK, game::TT_IRON).durability, g_run.dur[slot]);

  run("give unobtainium");
  TEST_ASSERT_TRUE(strstr(joinBack(2), "give: no item called \"unobtainium\". Tab lists them.") != nullptr);
  run("give stone 0");
  TEST_ASSERT_TRUE(strstr(joinBack(2), "count: 0 is out of range (1 to 9999).") != nullptr);
  run("give lava");                        // not an item
  TEST_ASSERT_TRUE(strstr(joinBack(2), "no item called \"lava\"") != nullptr);
  run("give apple 3");
  TEST_ASSERT_EQUAL_STRING("Gave 3 apple.", lineBack(0));
  TEST_ASSERT_EQUAL_INT(3, game::itemCount(g_run, game::ITEM_APPLE));
  run("give compass");
  TEST_ASSERT_TRUE(game::hasCompass(g_run));
  run("give xl_pick");
  TEST_ASSERT_EQUAL_STRING("Gave 1 xl_pick.", lineBack(0));
  run("give xl_pick");
  TEST_ASSERT_EQUAL_STRING("The xl_pick is already on your bar.", lineBack(0));
  run("give stone lots");
  TEST_ASSERT_TRUE(strstr(joinBack(2), "count: expected a whole number, got \"lots\".") != nullptr);
  run("give");
  TEST_ASSERT_EQUAL_STRING("error: Usage: give <item> [count]", lineBack(0));

  // A full bar takes no new material and no more tools.
  run("give wood_sword 9");
  run("give dirt 3");
  TEST_ASSERT_TRUE(strstr(joinBack(2), "no room on the bar for dirt") != nullptr);
  for (int i = 0; i < game::SLOT_N; ++i) TEST_ASSERT_TRUE(g_run.slot[i] != game::SLOT_EMPTY);
  checkOk();
}

static void test_give_and_spawn_complete_names_with_tab(void) {
  freshRun();
  type("give sto");
  feedKey(Key::Tab);
  TEST_ASSERT_EQUAL_STRING("give stone", inputText());       // stone, stone_pick, stone_sword
  TEST_ASSERT_EQUAL_STRING("stone  stone_pick  stone_sword", lineBack(0));
  setInput("give WORLD");
  feedKey(Key::Tab);
  TEST_ASSERT_EQUAL_STRING("give world_ender ", inputText());  // unique: a space after
  feedKey(Key::Enter);
  TEST_ASSERT_EQUAL_STRING("Gave 1 world_ender.", lineBack(0));
  setInput("spawn pu");
  feedKey(Key::Tab);
  TEST_ASSERT_EQUAL_STRING("spawn puffcap ", inputText());
  setInput("set wa");
  feedKey(Key::Tab);
  TEST_ASSERT_EQUAL_STRING("set walk ", inputText());
  setInput("time ni");
  feedKey(Key::Tab);
  TEST_ASSERT_EQUAL_STRING("time night ", inputText());
  setInput("give stone 5");             // the count has no names: nothing happens
  feedKey(Key::Tab);
  TEST_ASSERT_EQUAL_STRING("give stone 5", inputText());
  setInput("give ");
  feedKey(Key::Tab);                    // every item, listed short
  TEST_ASSERT_EQUAL_STRING("give ", inputText());
  TEST_ASSERT_TRUE(strstr(lineBack(0), "more.") != nullptr);
  checkOk();
}

static void test_time_sets_the_clock(void) {
  freshRun();
  run("time night");
  TEST_ASSERT_EQUAL_INT(game::PH_NIGHT, g_run.phase);
  TEST_ASSERT_EQUAL_STRING("Time 0:00, night.", lineBack(0));
  run("time 12");
  TEST_ASSERT_EQUAL_INT(game::PH_DAY, g_run.phase);
  TEST_ASSERT_INT_WITHIN(1, (int)game::dayTicks() / 2, (int)g_run.phaseTick);
  TEST_ASSERT_EQUAL_STRING("Time 12:00, day.", lineBack(0));
  TEST_ASSERT_TRUE(game::daylight(g_run) > 0.99f);
  run("time dawn");
  TEST_ASSERT_EQUAL_INT(game::PH_DAY, g_run.phase);
  TEST_ASSERT_EQUAL_INT(0, (int)g_run.phaseTick);
  run("time dusk");
  const float d = game::daylight(g_run);
  TEST_ASSERT_TRUE(d > 0.2f && d < 0.8f);                     // the sun going down
  run("time 19.5");
  TEST_ASSERT_EQUAL_INT(game::PH_NIGHT, g_run.phase);
  TEST_ASSERT_EQUAL_STRING("Time 19:30, night.", lineBack(0));
  run("time 24");
  TEST_ASSERT_EQUAL_STRING("Time 0:00, night.", lineBack(0));
  run("time 25");
  TEST_ASSERT_TRUE(strstr(joinBack(2), "time: expected day, night, dawn, dusk or an hour 0 to 24.") != nullptr);
  run("time noon-ish");
  TEST_ASSERT_TRUE(strstr(joinBack(2), "expected day, night, dawn, dusk or an hour 0 to 24.") != nullptr);
  checkOk();
}

static void test_tp_moves_the_player_onto_the_ground(void) {
  freshRun();
  run("tp 10 20");
  // The nearest open cell, within 4, and the reply names the one it was.
  TEST_ASSERT_FLOAT_WITHIN(4.5f, 10.5f, g_run.cam.px);
  TEST_ASSERT_FLOAT_WITHIN(4.5f, 20.5f, g_run.cam.py);
  char want[48];
  snprintf(want, sizeof want, "Teleported to %d, %d.", (int)g_run.cam.px, (int)g_run.cam.py);
  TEST_ASSERT_EQUAL_STRING(want, lineBack(0));
  run("tp -1 5");                        // the map wraps, but cells are 0 to 95
  TEST_ASSERT_TRUE(strstr(joinBack(2), "x: -1 is out of range (0 to 95).") != nullptr);
  run("tp 5 96");
  TEST_ASSERT_TRUE(strstr(joinBack(2), "y: 96 is out of range (0 to 95).") != nullptr);
  run("tp a b");
  TEST_ASSERT_TRUE(strstr(joinBack(2), "x: expected a whole number") != nullptr);
  run("tp 5");
  TEST_ASSERT_EQUAL_STRING("error: Usage: tp <x> <y>", lineBack(0));
  // The run goes on from there without falling through the world.
  for (int i = 0; i < 120; ++i) game::tick(g_run, game::Input{});
  TEST_ASSERT_FALSE(g_run.dead);
  checkOk();
}

static void test_spawn_and_kill_mobs(void) {
  freshRun();
  run("kill");
  run("spawn mirewalker 3");
  const int made = aliveMobs(game::MOB_ZOMBIE);
  TEST_ASSERT_TRUE(made >= 1 && made <= 3);
  char want[48];
  snprintf(want, sizeof want, "Spawned %d Mirewalker%s.", made, made == 1 ? "" : "s");
  TEST_ASSERT_EQUAL_STRING(want, lineBack(0));
  run("spawn Creeper");                    // the code name works too
  TEST_ASSERT_EQUAL_STRING("Spawned 1 Puffcap.", lineBack(0));
  for (int i = 0; i < game::MAX_MOBS; ++i)
    if (g_run.mobs[i].alive) {
      TEST_ASSERT_TRUE(g_run.mobs[i].hp > 0);
      TEST_ASSERT_TRUE(g_run.mobs[i].x >= 1.0f && g_run.mobs[i].x < world::W - 1);
    }
  run("spawn dragon");
  TEST_ASSERT_TRUE(strstr(joinBack(2), "spawn: expected mirewalker, puffcap or birchling.") != nullptr);
  run("spawn zombie 99");
  TEST_ASSERT_TRUE(strstr(joinBack(2), "count: 99 is out of range (1 to 24).") != nullptr);
  for (int i = 0; i < 60; ++i) game::tick(g_run, game::Input{});   // they live in the world
  run("kill");
  TEST_ASSERT_EQUAL_INT(0, aliveMobs());
  TEST_ASSERT_TRUE(strstr(lineBack(0), "Removed ") != nullptr);
  run("kill");
  TEST_ASSERT_EQUAL_STRING("No mobs to remove.", lineBack(0));
  checkOk();
}

static void test_heal_points_seed_god_quest(void) {
  freshRun();
  g_run.hp = 3;
  run("heal");
  TEST_ASSERT_EQUAL_INT(g_run.maxHp, g_run.hp);
  TEST_ASSERT_EQUAL_STRING("Health 10 of 10.", lineBack(0));
  run("points 500");
  TEST_ASSERT_EQUAL_UINT32(500, g_run.points);
  TEST_ASSERT_EQUAL_STRING("Points 500.", lineBack(0));
  run("points -1");
  TEST_ASSERT_TRUE(strstr(joinBack(2), "points: -1 is out of range") != nullptr);
  TEST_ASSERT_EQUAL_UINT32(500, g_run.points);
  run("seed");
  TEST_ASSERT_EQUAL_STRING("Seed 12345.", lineBack(0));
  run("god on");
  TEST_ASSERT_EQUAL_STRING("God mode on: nothing hurts you.", lineBack(0));
  TEST_ASSERT_TRUE(g_run.god);
  run("god");
  TEST_ASSERT_EQUAL_STRING("God mode off.", lineBack(0));
  TEST_ASSERT_FALSE(g_run.god);
  run("god");
  TEST_ASSERT_TRUE(g_run.god);
  run("god off");
  run("god maybe");
  TEST_ASSERT_EQUAL_STRING("error: god: expected on or off.", lineBack(0));
  run("quest");
  TEST_ASSERT_TRUE(lineCount() > 0);
  checkOk();
}

static void test_newworld_starts_a_run(void) {
  freshRun();
  g_run.points = 77;
  run("newworld 777");
  TEST_ASSERT_EQUAL_STRING("New world, seed 777.", lineBack(0));
  TEST_ASSERT_EQUAL_UINT32(777, g_run.seed);
  TEST_ASSERT_EQUAL_UINT32(0, g_run.points);
  run("newworld 4294967295");
  TEST_ASSERT_EQUAL_UINT32(4294967295u, g_run.seed);
  run("newworld 4294967296");
  TEST_ASSERT_TRUE(strstr(joinBack(2), "the seed is a whole number 0 to 4294967295.") != nullptr);
  run("newworld -3");
  TEST_ASSERT_TRUE(strstr(joinBack(2), "the seed is a whole number") != nullptr);
  const uint32_t was = g_run.seed;
  run("newworld");                       // a seed nobody chose, and a new one
  TEST_ASSERT_TRUE(g_run.seed != was);
  freshRun();                            // the shared run back as it was
  checkOk();
}

// newworld [seed] [size], tp in world cells, and keepwalk.
static void test_newworld_sizes_tp_and_keepwalk(void) {
  freshRun();
  run("newworld 5 medium");
  TEST_ASSERT_EQUAL_STRING("New world, seed 5, Medium, 256 cells.", lineBack(0));
  TEST_ASSERT_EQUAL_INT(world::WS_MEDIUM, world::worldSize());
  TEST_ASSERT_TRUE(world::windowed());
  run("newworld 6");                     // the size stays
  TEST_ASSERT_EQUAL_INT(256, world::worldCells());
  run("tp 200 30");
  TEST_ASSERT_EQUAL_STRING("Teleported to 200, 30.", lineBack(0));
  run("tp 256 30");
  TEST_ASSERT_TRUE(strstr(joinBack(2), "out of range (0 to 255)") != nullptr);
  run("newworld GLOBE");
  TEST_ASSERT_EQUAL_INT(2240, world::worldCells());
  run("newworld 5 huge");
  TEST_ASSERT_TRUE(strstr(joinBack(2), "the size is small, medium, large or globe.") != nullptr);
  run("newworld 777 small");
  TEST_ASSERT_EQUAL_STRING("New world, seed 777.", lineBack(0));
  TEST_ASSERT_FALSE(world::windowed());

  run("keepwalk on");
  TEST_ASSERT_TRUE(g_run.keepWalk);
  run("keepwalk off");
  TEST_ASSERT_FALSE(g_run.keepWalk);
  run("keepwalk");                       // no argument flips it
  TEST_ASSERT_TRUE(g_run.keepWalk);
  run("keepwalk maybe");
  TEST_ASSERT_TRUE(strstr(joinBack(2), "keepwalk: expected on or off.") != nullptr);
  game::keepWalkStop(g_run);
  freshRun();
  checkOk();
}

static void test_tunables_get_and_set(void) {
  freshRun();
  run("tunables");
  TEST_ASSERT_TRUE(logHas("walk"));
  TEST_ASSERT_TRUE(logHas("gravity"));
  game::TuneInfo* walk = game::findTune("walk");
  TEST_ASSERT_NOT_NULL(walk);
  char want[64], b0[24], b1[24], b2[24];
  run("get WALK");
  snprintf(want, sizeof want, "walk = %s (%s to %s)", fmtFloat(b0, sizeof b0, *walk->value),
           fmtFloat(b1, sizeof b1, walk->min), fmtFloat(b2, sizeof b2, walk->max));
  TEST_ASSERT_EQUAL_STRING(want, lineBack(1));
  run("set walk 4");
  TEST_ASSERT_EQUAL_STRING("walk = 4", lineBack(0));
  TEST_ASSERT_FLOAT_WITHIN(0.0001f, 4.0f, *walk->value);
  run("set walk 99999");
  TEST_ASSERT_TRUE(strstr(joinBack(3), "walk: 99999 is out of range") != nullptr);
  TEST_ASSERT_FLOAT_WITHIN(0.0001f, 4.0f, *walk->value);
  run("set walk fast");
  TEST_ASSERT_TRUE(strstr(joinBack(2), "walk: expected a number, got \"fast\".") != nullptr);
  game::tuneReset();
  run("get nosuch");
  TEST_ASSERT_TRUE(strstr(joinBack(2), "no tunable called \"nosuch\"") != nullptr);
  run("set nosuch 3");
  TEST_ASSERT_TRUE(strstr(joinBack(2), "no tunable called \"nosuch\"") != nullptr);
  run("set");
  TEST_ASSERT_EQUAL_STRING("error: Usage: set <tunable> <value>", lineBack(0));
  checkOk();
}

static void test_dist_fps_and_diag(void) {
  freshRun();
  setRenderHooks(RenderHooks{});            // a build with no renderer
  run("dist 30");
  TEST_ASSERT_EQUAL_STRING("error: dist: not in this build.", lineBack(0));
  run("diag");
  TEST_ASSERT_TRUE(strstr(joinBack(2), "diag: the diagnostics plate is not in this build.") != nullptr);
  RenderHooks h = {fake::setMaxDist, fake::maxDist, fake::setDistOverride, fake::frameTiming,
                   fake::setDiagnostics, fake::diagnostics};
  setRenderHooks(h);
  run("dist 30");
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 30.0f, fake::s_dist);
  TEST_ASSERT_TRUE(fake::s_override);
  TEST_ASSERT_EQUAL_STRING("Draw distance 30 cells, fixed.", lineBack(0));
  run("dist 1");
  TEST_ASSERT_TRUE(strstr(joinBack(2), "cells: 1 is out of range (2 to 512).") != nullptr);
  run("dist 600");   // past the host's and the browser's 512
  TEST_ASSERT_TRUE(strstr(joinBack(2), "cells: 600 is out of range (2 to 512).") != nullptr);
  run("dist 512");
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 512.0f, fake::s_dist);
  run("dist 30");
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 30.0f, fake::s_dist);
  run("dist AUTO");
  TEST_ASSERT_FALSE(fake::s_override);
  TEST_ASSERT_EQUAL_STRING("Draw distance automatic.", lineBack(0));

  // The board's own frame timing first.
  fake::s_period = 40000;
  fake::s_draw = 31000;
  fake::s_wire = 9000;
  run("fps");
  TEST_ASSERT_EQUAL_STRING("25 fps: draw 31 ms, wire 9 ms.", lineBack(0));
  // Elsewhere, the console's own count of frames.
  fake::s_period = 0;
  for (int i = 0; i < 13; ++i) tick(40);
  run("fps");
  TEST_ASSERT_EQUAL_STRING("25.0 fps.", lineBack(0));

  run("diag on");
  TEST_ASSERT_EQUAL_STRING("Diagnostics on.", lineBack(0));
  TEST_ASSERT_TRUE(fake::s_diag);
  run("diag");
  TEST_ASSERT_EQUAL_STRING("Diagnostics off.", lineBack(0));
  run("diag sideways");
  TEST_ASSERT_EQUAL_STRING("error: diag: expected on or off.", lineBack(0));
  checkOk();
}

// Every game command, typed at random with random arguments, on a live run:
// the console's invariants hold, the run stays in bounds, nothing crashes.
static void test_fuzz_game_commands(void) {
  freshRun();
  RenderHooks h = {fake::setMaxDist, fake::maxDist, fake::setDistOverride, fake::frameTiming,
                   fake::setDiagnostics, fake::diagnostics};
  setRenderHooks(h);
  static const char* const kWords[] = {
    "give", "time", "tp", "spawn", "kill", "heal", "god", "points", "seed", "quest",
    "set", "get", "tunables", "dist", "fps", "diag",
    "stone", "STONE", "iron_pick", "world_ender", "zombie", "birchling", "puffcap", "on", "off",
    "walk", "gravity", "day", "mobcap", "apple", "bed", "compass", "xl_pick",
    "auto", "day", "night", "dusk", "0", "1", "-1", "5", "47", "94", "95", "999", "1000",
    "0x10", "1e9", "99999999999", "\"\"", "\"a b\"", "x", "", "12.5", "-0", "nan", "inf",
  };
  constexpr int NW = (int)(sizeof(kWords) / sizeof(kWords[0]));
  uint32_t r = 2463534242u;
  auto next = [&r]() { r ^= r << 13; r ^= r >> 17; r ^= r << 5; return r; };
  char line[EXEC_CHARS + 1];
  for (int iter = 0; iter < 4000; ++iter) {
    int L = 0;
    const int words = 1 + (int)(next() % 4);
    for (int w = 0; w < words; ++w) {
      const char* t = w == 0 ? kWords[next() % 16] : kWords[next() % NW];
      if (L && L < EXEC_CHARS) line[L++] = ' ';
      while (*t && L < EXEC_CHARS) line[L++] = *t++;
    }
    line[L] = 0;
    exec(line);
    checkOk();
    TEST_ASSERT_TRUE(g_run.hp <= g_run.maxHp);
    TEST_ASSERT_TRUE(g_run.cam.px >= 1.0f && g_run.cam.px < world::W - 1);
    TEST_ASSERT_TRUE(g_run.cam.py >= 1.0f && g_run.cam.py < world::H - 1);
    TEST_ASSERT_TRUE(g_run.sel < game::SLOT_N);
    if (iter % 50 == 0) game::tick(g_run, game::Input{});
  }
  game::tuneReset();
  freshRun();
}

// shell.html's typed-key table and console key must match console.h and
// hal_web.cpp, which name the same numbers.
static char* readFile(const char* path) {
  FILE* f = fopen(path, "rb");
  if (!f) return nullptr;
  static char bufs[2][64 * 1024];
  static int which = 0;
  char* buf = bufs[which ^= 1];
  const size_t n = fread(buf, 1, sizeof bufs[0] - 1, f);
  fclose(f);
  buf[n] = 0;
  return buf;
}

static int jsNumber(const char* text, const char* key) {
  const char* p = strstr(text, key);
  if (!p) return -1;
  return atoi(p + strlen(key));
}

static void test_web_typed_codes_match_console(void) {
  const char* html = readFile("web/shell.html");
  TEST_ASSERT_NOT_NULL_MESSAGE(html, "web/shell.html not found from the project folder");
  const char* t = strstr(html, "const TYPED = {");
  TEST_ASSERT_NOT_NULL(t);
  TEST_ASSERT_EQUAL_INT(T_BACKSPACE, jsNumber(t, "Backspace:"));
  TEST_ASSERT_EQUAL_INT(T_TAB, jsNumber(t, "Tab:"));
  TEST_ASSERT_EQUAL_INT(T_ENTER, jsNumber(t, "Enter:"));
  TEST_ASSERT_EQUAL_INT(T_ESCAPE, jsNumber(t, "Escape:"));
  TEST_ASSERT_EQUAL_INT(T_DELETE, jsNumber(t, "Delete:"));
  TEST_ASSERT_EQUAL_INT(T_LEFT, jsNumber(t, "ArrowLeft:"));
  TEST_ASSERT_EQUAL_INT(T_RIGHT, jsNumber(t, "ArrowRight:"));
  TEST_ASSERT_EQUAL_INT(T_UP, jsNumber(t, "ArrowUp:"));
  TEST_ASSERT_EQUAL_INT(T_DOWN, jsNumber(t, "ArrowDown:"));
  TEST_ASSERT_EQUAL_INT(T_HOME, jsNumber(t, "Home:"));
  TEST_ASSERT_EQUAL_INT(T_END, jsNumber(t, "End:"));
  TEST_ASSERT_EQUAL_INT(T_PAGEUP, jsNumber(t, "PageUp:"));
  TEST_ASSERT_EQUAL_INT(T_PAGEDOWN, jsNumber(t, "PageDown:"));
  TEST_ASSERT_EQUAL_INT(22, jsNumber(html, "CON:"));
  // The CMD button is gone (2026-12-02): the pause card's Mod menu row opens
  // the console on touch, so no pad button carries key 22.
  TEST_ASSERT_NULL(strstr(html, "data-key=\"22\""));
  const char* hal = readFile("web/hal_web.cpp");
  TEST_ASSERT_NOT_NULL(hal);
  // K_CON is key 22: right after K_9, which is 21.
  TEST_ASSERT_NOT_NULL(strstr(hal, "K_1, K_2, K_3, K_4, K_5, K_6, K_7, K_8, K_9,\n  K_CON,"));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_closed_console_ignores_input);
  RUN_TEST(test_only_printable_ascii_is_typed);
  RUN_TEST(test_cursor_keys_and_editing);
  RUN_TEST(test_input_stops_at_its_limit);
  RUN_TEST(test_enter_runs_echoes_and_clears);
  RUN_TEST(test_blank_enter_does_nothing);
  RUN_TEST(test_command_names_ignore_case);
  RUN_TEST(test_history_up_down_and_draft);
  RUN_TEST(test_history_edit_becomes_the_draft);
  RUN_TEST(test_history_keeps_thirty_two_and_skips_repeats);
  RUN_TEST(test_history_command_lists_oldest_first);
  RUN_TEST(test_tab_completes_a_unique_name);
  RUN_TEST(test_tab_extends_and_lists_several);
  RUN_TEST(test_tab_on_empty_line_lists_every_command);
  RUN_TEST(test_tab_in_arguments_or_no_match_does_nothing);
  RUN_TEST(test_tab_never_overflows_the_line);
  RUN_TEST(test_wrap_at_spaces);
  RUN_TEST(test_wrap_cuts_long_words_and_keeps_breaks);
  RUN_TEST(test_wrap_never_starts_a_line_with_spaces);
  RUN_TEST(test_log_ring_wraps_around);
  RUN_TEST(test_page_up_and_down);
  RUN_TEST(test_tokenizer_quotes_and_escapes);
  RUN_TEST(test_quoted_arguments_reach_the_command);
  RUN_TEST(test_parse_int_edges);
  RUN_TEST(test_parse_float_edges);
  RUN_TEST(test_arg_helpers_reply_clear_errors);
  RUN_TEST(test_fmt_float);
  RUN_TEST(test_unknown_command_suggests_the_closest);
  RUN_TEST(test_builtins);
  RUN_TEST(test_wrong_argument_count_shows_usage);
  RUN_TEST(test_exec_from_code);
  RUN_TEST(test_nested_exec_is_bounded);
  RUN_TEST(test_handlers_may_reset_or_close);
  RUN_TEST(test_view_data);
  RUN_TEST(test_out_of_range_key_is_ignored);
  RUN_TEST(test_feed_typed_routes_every_code);
  RUN_TEST(test_state_fits_the_budget);
  RUN_TEST(test_init_binds_once);
  RUN_TEST(test_fuzz_100k_random_chars_and_keys);
  RUN_TEST(test_fuzz_parsers_and_tokenizer);
  RUN_TEST(test_add_rejects_bad_entries_and_overflow);
  RUN_TEST(test_game_commands_need_a_game);
  RUN_TEST(test_give_puts_items_on_the_bar);
  RUN_TEST(test_give_names_every_toy);
  RUN_TEST(test_give_and_spawn_complete_names_with_tab);
  RUN_TEST(test_time_sets_the_clock);
  RUN_TEST(test_tp_moves_the_player_onto_the_ground);
  RUN_TEST(test_spawn_and_kill_mobs);
  RUN_TEST(test_heal_points_seed_god_quest);
  RUN_TEST(test_newworld_starts_a_run);
  RUN_TEST(test_newworld_sizes_tp_and_keepwalk);
  RUN_TEST(test_tunables_get_and_set);
  RUN_TEST(test_dist_fps_and_diag);
  RUN_TEST(test_fuzz_game_commands);
  RUN_TEST(test_web_typed_codes_match_console);
  return UNITY_END();
}

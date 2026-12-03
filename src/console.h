// =============================================================================
//  console.h -- the in-game command line
//
//  The player opens it, types a command, reads the reply. Everything here is
//  board independent: the board's typed keys come in through feedChar() and
//  feedKey(), the view reads the drawing data at the bottom of this file, and
//  nothing in console.cpp draws or touches the hal.
//
//  All state is in fixed static buffers: no heap, no std::string, no iostream.
//  console::stateBytes() is the whole of it (under 5 KB; checked at compile
//  time). Commands live in flash: the registry keeps pointers to them.
//
//  Robust against any typing: feedChar() takes printable ASCII only, every
//  buffer is bounded and terminated, and selfCheck() names the first broken
//  invariant (the fuzz test calls it after every key).
//
//  Adding a command from another file, without touching console.cpp:
//
//      static void cmdHeal(const console::Args& a) {
//        int32_t n;
//        if (!console::argInt(a[0], "amount", 1, 20, &n)) return;  // replies itself
//        ...
//        console::reply("Healed %d.", (int)n);
//      }
//      static const console::Command kHeal = {
//        "heal", "<amount>", 1, 1, "Restore health.", cmdHeal };
//      console::add(&kHeal);    // at startup; console_cmds.cpp is the place
// =============================================================================
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace game { struct State; }

namespace console {

// Not LINE_MAX or NAME_MAX: <limits.h> defines those as macros on some libcs.
constexpr int INPUT_CHARS = 60;   // characters in the input line
constexpr int HISTORY_N   = 32;   // remembered command lines
constexpr int LOG_N       = 64;   // lines in the output ring
// 38 x 12 px, the widest advance of either font, fits the overlay's 464 px row.
constexpr int LINE_CHARS  = 38;   // characters in one wrapped log line
constexpr int ARGS_MAX    = 8;    // arguments after the command name
constexpr int CMDS_MAX    = 40;   // commands add() can take, beside the built-ins
constexpr int NAME_CHARS  = 15;   // characters in a command name
constexpr int EXEC_CHARS  = 120;  // characters exec() takes from code

// ---- open and close ---------------------------------------------------------

// Once at startup: clears the line, history and log, then binds the game
// commands (bindGameCommands, in console_cmds.cpp) the first time.
void init();
// Clears the line, history, log and scroll and closes. The registry stays.
void reset();

void open();
void close();
bool isOpen();

// ---- input ------------------------------------------------------------------

enum class Key : uint8_t {
  Backspace, Delete, Enter, Escape,
  Left, Right, Home, End,
  Up, Down,           // history
  Tab,                // completes the command name; lists the candidates
  PageUp, PageDown,   // scroll the log
};
constexpr int KEY_COUNT = 13;

// Both are ignored while the console is closed.
void feedChar(char c);  // printable ASCII 0x20..0x7E; anything else is ignored
void feedKey(Key k);    // Escape closes; Enter runs the line

// One code from a board's typed-key queue: printable ASCII is itself, the
// editing keys are these. Any other code is ignored. Both boards deliver
// this code space (the hal proposal), so the app passes codes straight on.
enum : uint8_t {
  T_BACKSPACE = 0x08, T_TAB = 0x09, T_ENTER = 0x0D, T_ESCAPE = 0x1B, T_DELETE = 0x7F,
  T_LEFT = 0x80, T_RIGHT, T_UP, T_DOWN, T_HOME, T_END, T_PAGEUP, T_PAGEDOWN,
};
void feedTyped(uint8_t code);

// Replaces the input line (non-printables dropped, cut at INPUT_CHARS), cursor
// at the end. For a prefilled line or a touch shortcut.
void setInput(const char* text);

// Advances the caret blink. Any key restarts it, solid. Called once a frame
// while the console is open, it also measures the frame rate (tickFpsX10).
void tick(uint32_t dtMs);
// Frames a second times ten, from the tick() calls of the last half second or
// more; 0 until there are some.
int tickFpsX10();

// ---- output -----------------------------------------------------------------

// What a log line is, for the view to style. Echo lines also start with "> ",
// so the kind never has to be told by color alone.
enum class Kind : uint8_t { Normal, Echo, Error, Info };
constexpr int KIND_COUNT = 4;

// Word-wraps text into the log at LINE_CHARS. '\n' starts a new line, a tab is a
// space, any other control or non-ASCII byte shows as '?'. "" adds a blank line.
void print(const char* text, Kind kind = Kind::Normal);
// printf into the log; a reply line is at most 159 characters before wrapping.
// error() lines start with "error: ", so an error is a word as well as a color.
// No %f here: newlib's float formatting can allocate. Use fmtFloat().
void reply(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void error(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void info(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
// Empties the log.
void clearLog();

// ---- commands ---------------------------------------------------------------

// The arguments after the command name. a[i] is "" past the end, so a handler
// that reads one argument too many gets an empty string, never a bad pointer.
struct Args {
  int n;                    // arguments, minArgs..maxArgs of the command
  const char* const* v;     // v[0..n-1]
  const char* name;         // the command's own name, lowercase
  const char* operator[](int i) const { return (i >= 0 && i < n) ? v[i] : ""; }
};
typedef void (*Handler)(const Args& a);

// The names argument `arg` (0 = the first after the command name) can take,
// for Tab: the i-th one, or nullptr past the last. Names are matched without
// case and inserted as given.
typedef const char* (*Completer)(int arg, int i);

struct Command {
  const char* name;      // 1..NAME_CHARS of a-z 0-9 _ - ; matched without case
  const char* argHelp;   // "<item> [count]", or "" for none
  uint8_t minArgs;       // arguments after the name
  uint8_t maxArgs;       // ARGS_MAX at most; more is taken as ARGS_MAX
  const char* desc;      // one line
  Handler fn;
  Completer complete = nullptr;   // optional: Tab on an argument
};

// Adds a command. The Command must outlive the console (a static const).
// False, and nothing added, for a null or malformed entry, a name taken
// (built-ins included) or a full registry.
bool add(const Command* c);

// Every command, the built-ins first; nullptr past the end.
int            commandCount();
const Command* commandAt(int i);
const Command* find(const char* name);   // without case; nullptr if none

// The game commands are bound here; defined in console_cmds.cpp, which
// init() calls once.
void bindGameCommands();

// The run the game commands act on (console_cmds.cpp). The app sets it once
// its State exists; with nullptr every game command replies "No game is
// running." The State must outlive the setting.
void setGame(game::State* s);
game::State* currentGame();
// Optional: how "newworld" starts a run, so the app can show its loading
// screen. Without it the command calls the game's new-run function directly.
void setNewWorldHook(void (*fn)(uint32_t seed));

// The renderer and the HUD, for the dist, fps and diag commands. Every build
// that draws fills these in (console_view.cpp); a build without a renderer,
// like the host tests, leaves them null and those commands say so.
struct RenderHooks {
  void  (*setMaxDist)(float cells);
  float (*maxDist)();
  void  (*setDistOverride)(bool on);   // the frame governor keeps off while on
  // The last frame's period, drawing and wire time; false where none is kept.
  bool  (*frameTiming)(uint32_t* periodUs, uint32_t* drawUs, uint32_t* wireUs);
  void  (*setDiagnostics)(bool on);    // the HUD's diagnostics plate
  bool  (*diagnostics)();
};
void setRenderHooks(const RenderHooks& h);

// Runs one line as if typed, without echo or history. False when the line
// did not run a command: empty, a quoting error, an unknown command or a
// wrong argument count (each with its reply in the log). Handlers may call it
// again, four deep at most.
bool exec(const char* line);

// Live play on the PC (tools/live): while a buffer is set, each log line is
// also appended to it with a '\n', and what does not fit is dropped. The
// buffer stays NUL-terminated. nullptr stops it.
void setCapture(char* buf, size_t size);

// Splits buf in place: spaces separate, double quotes group, \" and \\ escape.
// Returns the token count, or -1 with *err set (missing quote, too many).
int tokenize(char* buf, const char** argv, int maxTokens, const char** err);

// ---- numbers ----------------------------------------------------------------

enum class Num : uint8_t { Ok, Empty, NotNumber, TooBig, OutOfRange };

// The whole string must be the number: optional sign, decimal digits, or 0x
// hex for ints. *out is written only on Ok. No locale, no heap, no strtod.
Num parseInt(const char* s, int32_t lo, int32_t hi, int32_t* out);
Num parseFloat(const char* s, float lo, float hi, float* out);

// The same, replying the error to the log under the argument's name:
//   count: expected a whole number, got "abc"
//   count: 99 is out of range (1 to 64)
bool argInt(const char* s, const char* what, int32_t lo, int32_t hi, int32_t* out);
bool argFloat(const char* s, const char* what, float lo, float hi, float* out);

// Writes v with up to `decimals` (0..6) places, trailing zeros trimmed, into
// buf (cut to fit; 24 bytes always fit). Magnitudes of 1e12 and up print as
// "huge" or "-huge".
const char* fmtFloat(char* buf, size_t size, float v, int decimals = 3);

// ---- drawing data, for the view ---------------------------------------------
//
// The console draws nothing. A view reads these each frame it draws the
// console, and can skip the redraw while revision() and caretOn() are the
// same as last time.

struct Line {
  const char* text;  // at most LINE_CHARS characters, printable ASCII
  Kind kind;
};

// The page size, for PageUp/PageDown and scroll limits: the log rows the view
// shows. 1..LOG_N; 16 until set.
void setViewRows(int rows);
int  viewRows();

// The log lines that fit `rows` rows at the current scroll, oldest first:
// out[n-1] is the bottom row. Returns n (0..rows); draw them bottom-aligned.
int visibleLines(Line* out, int rows);
int lineCount();   // lines in the log, 0..LOG_N
int scroll();      // lines scrolled up from the newest, 0..maxScroll()
int maxScroll();

int historyCount();              // 0..HISTORY_N
const char* historyAt(int age);  // 0 = the newest; nullptr past the oldest

const char* inputText();    // NUL-terminated, at most INPUT_CHARS characters
int  inputLength();
int  cursor();              // 0..inputLength(): the caret is before this char
// The first input character to draw in a field `cols` characters wide, kept so
// the caret is always inside the field (scrolls as little as it can).
int  inputScroll(int cols);
bool caretOn();             // the blink phase: on 500 ms, off 500 ms

// Changes whenever anything above changes (not the blink).
uint32_t revision();

// ---- the overlay -------------------------------------------------------------

// Draws the console over the frame (console_view.cpp, UI_SPEC section 6):
// nothing while it is closed. The app calls it after the HUD.
void drawOverlay();

// ---- diagnostics ------------------------------------------------------------

// nullptr when every invariant holds; otherwise the first one broken.
const char* selfCheck();
size_t      stateBytes();   // the console's RAM, registry included

}  // namespace console

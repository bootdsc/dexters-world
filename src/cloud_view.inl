// =============================================================================
//  cloud_view.inl -- the cloud kingdom's picture (cloud.h holds the rules)
//
//  Included once, by ui.cpp, inside namespace ui, after fight_view.inl, whose
//  rectangle helper it uses. Rectangles on even columns, like the rest.
// =============================================================================

namespace cv {

using fv::fr;

static void puff(int x, int y, int w, uint16_t c, uint16_t shade) {
  fr(x, y, w, 12, c);
  fr(x + w / 5, y - 8, w * 3 / 5, 8, c);
  fr(x + 4, y + 12, w - 8, 4, shade);
}

// A gate: a bank of cloud above and one below, with a gold bar on each lip.
static void gate(int x, int gy, int gh, int n) {
  const uint16_t white = pack(246, 248, 252), shade = pack(200, 208, 224);
  const uint16_t gold = pack(255, 224, 102), dark = pack(150, 160, 184);
  const int top = gy - gh / 2, bot = gy + gh / 2;
  fr(x, cloud::TOP_Y, cloud::GATE_W, top - cloud::TOP_Y, white);
  fr(x + cloud::GATE_W - 8, cloud::TOP_Y, 8, top - cloud::TOP_Y, shade);
  fr(x - 6, top - 12, cloud::GATE_W + 12, 12, white);
  fr(x - 6, top - 4, cloud::GATE_W + 12, 4, gold);
  fr(x, bot, cloud::GATE_W, cloud::FLOOR_Y - bot, white);
  fr(x + cloud::GATE_W - 8, bot, 8, cloud::FLOOR_Y - bot, shade);
  fr(x - 6, bot, cloud::GATE_W + 12, 12, white);
  fr(x - 6, bot, cloud::GATE_W + 12, 4, gold);
  // Its number, on the upper bank where there is room for it.
  if (top - cloud::TOP_Y >= 34 && x >= 0 && x + cloud::GATE_W <= W) {
    char buf[8];
    snprintf(buf, sizeof buf, "%d", n);
    render::textCentred(even(x + cloud::GATE_W / 2), top - 32, buf, dark, 1);
  }
}

// The chicken with Dexter in the saddle, facing right, about (x, y).
static void bird(int x, int y, bool wingDown, bool tumbling) {
  const uint16_t white = pack(246, 246, 240), gray = pack(196, 198, 206);
  const uint16_t red = pack(222, 44, 40), yellow = pack(242, 182, 44), black = pack(24, 24, 28);
  const uint16_t brown = pack(156, 94, 44), tunic = pack(0x5c, 0xb8, 0x5c), skin = pack(0xe8, 0xc0, 0x98);
  fr(x - 14, y - 6, 24, 16, white);            // body
  fr(x - 18, y - 10, 6, 10, gray);             // tail
  fr(x + 6, y - 14, 10, 12, white);            // head
  fr(x + 8, y - 18, 6, 4, red);                // comb
  fr(x + 16, y - 10, 6, 4, yellow);            // beak
  fr(x + 12, y - 12, 2, 2, black);             // eye
  fr(x + 12, y - 4, 4, 4, red);                // wattle
  fr(x - 8, y - 8, 12, 4, brown);              // saddle
  if (!tumbling) {
    fr(x - 6, y - 20, 8, 12, tunic);           // Dexter
    fr(x - 6, y - 28, 8, 8, skin);
    fr(x - 6, y - 30, 8, 2, pack(0x5a, 0x3a, 0x1c));
  }
  if (wingDown) fr(x - 10, y, 14, 10, gray);   // wing, down stroke
  else          fr(x - 10, y - 12, 14, 8, gray);
  fr(x - 6, y + 10, 2, 4, yellow);             // legs
  fr(x + 2, y + 10, 2, 4, yellow);
}

}  // namespace cv

void cloudScreen(const cloud::State& s, uint32_t best) {
  using cv::fr;
  // Sky, in bands, paler toward the floor.
  static const uint8_t kSky[6][3] = { {70, 130, 214}, {86, 146, 222}, {104, 162, 230},
                                      {124, 178, 236}, {146, 194, 242}, {170, 210, 246} };
  for (int i = 0; i < 6; ++i)
    render::rect(0, i * (H / 6), W, H / 6 + 4, pack(kSky[i][0], kSky[i][1], kSky[i][2]));
  // Far clouds, drifting at a third of the pace.
  const uint16_t far = pack(206, 224, 246), farShade = pack(184, 206, 236);
  for (int i = 0; i < 6; ++i) {
    const int span = W + 160;
    int x = (i * 137 + 40 - (int)(s.dist * 0.33f)) % span;
    if (x < 0) x += span;
    cv::puff(x - 120, 60 + (i * 53) % 170, 70 + (i * 29) % 50, far, farShade);
  }
  // The gates in view.
  for (int i = (int)s.next - 2; i <= (int)s.next + 3; ++i) {
    if (i < 0) continue;
    const int x = cloud::gateX(i) - (int)s.dist;
    if (x > W || x + cloud::GATE_W + 6 < 0) continue;
    cv::gate(x, cloud::gateGapY(s, i), cloud::gateGapH(i), i + 1);
  }
  // The cloud floor.
  const uint16_t white = pack(246, 248, 252), shade = pack(200, 208, 224);
  render::rect(0, cloud::FLOOR_Y, W, H - cloud::FLOOR_Y, white);
  for (int i = 0; i < 9; ++i) {
    int x = (i * 64 - (int)s.dist) % (W + 64);
    if (x < 0) x += W + 64;
    fr(x - 64, cloud::FLOOR_Y - 6, 44, 6, white);
    fr(x - 40, cloud::FLOOR_Y + 14, 36, 4, shade);
  }
  cv::bird(cloud::BIRD_X, (int)s.y, s.wing > 4, s.phase == cloud::PH_OVER);

  // The top band: the name, the gates so far, the best.
  render::rect(0, 0, W, cloud::TOP_Y - 4, pack(20, 34, 60));
  render::text(8, 8, "Cloud Kingdom", pack(0xb0, 0xb0, 0xb0), 1);
  char buf[40];
  snprintf(buf, sizeof buf, "Gates %u", (unsigned)s.score);
  render::textCentred(W / 2, 8, buf, pack(255, 224, 102), 1);
  snprintf(buf, sizeof buf, "Best %u", (unsigned)(best > s.score ? best : s.score));
  render::text(even(W - 8 - render::textWidth(buf, 1)), 8, buf, pack(0xb0, 0xb0, 0xb0), 1);

  const bool touch = hal::caps().kFly == nullptr;
  if (s.phase == cloud::PH_READY) {
    render::textOutline(even(W / 2 - render::textWidth("Fly through gate 1 to start", 1) / 2), 60,
                        "Fly through gate 1 to start", pack(255, 255, 255), 1);
    const char* k = touch ? "Then tap JUMP to flap" : "Then press SPACE to flap";
    render::textOutline(even(W / 2 - render::textWidth(k, 1) / 2), 82, k, pack(255, 255, 255), 1);
  } else if (s.phase == cloud::PH_OVER && s.phaseT > 30) {
    const int cw = 300, ch = 112, cx = (W - cw) / 2, cy = 96;
    render::rect(cx, cy, cw, ch, pack(20, 34, 60));
    render::rect(cx + 2, cy + 2, cw - 4, 2, pack(255, 224, 102));
    render::textCentred(W / 2, cy + 12, "Round over", pack(255, 255, 255), 2);
    snprintf(buf, sizeof buf, "Gates %u   Best %u", (unsigned)s.score,
             (unsigned)(best > s.score ? best : s.score));
    render::textCentred(W / 2, cy + 50, buf, pack(255, 224, 102), 1);
    if (s.score > best) render::textCentred(W / 2, cy + 68, "A new best!", pack(255, 255, 255), 1);
    render::textCentred(W / 2, cy + 88, touch ? "JUMP again   BACK leaves"
                                              : "ENTER again   ESC leaves",
                        pack(0xb0, 0xb0, 0xb0), 1);
  }
}

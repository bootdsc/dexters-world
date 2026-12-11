// =============================================================================
//  hud_ride.inl -- what he sees of his mount: the chicken's head and its two
//  wings, beating, or the boat's bow. Part of hud.cpp.
//
//  The wings are the flap cue: they are DOWN for the part of the beat in
//  which a press of jump lifts the chicken, and "FLAP!" lights with them.
// =============================================================================

static void drawRide(const game::State& s) {
  const game::Ride& r = game::ride();
  if (r.on == game::RIDE_NONE) return;
  const uint16_t white = pack(246, 246, 240), gray = pack(196, 198, 206);
  const uint16_t red = pack(222, 44, 40), brown = pack(156, 94, 44), dark = pack(92, 56, 26);
  const uint16_t yellow = pack(255, 224, 102);
  if (r.on == game::RIDE_BOAT) {
    // The bow, from behind: planks widening down to the bar.
    for (int i = 0; i < 8; ++i) {
      const int w = 48 + i * 24, y = 232 + i * 6;
      render::rect(even(240 - w / 2), y, even(w), 6, (i & 1) ? dark : brown);
    }
    render::rect(238, 214, 4, 18, dark);
    if (r.hint) render::textOutline(even(240 - tw("Z: get out") / 2), 180, "Z: get out", C_GRAY_LT);
    return;
  }
  const bool down = r.flap < game::FLAP_GOOD;
  const bool air = s.airborne && !s.flying;
  // Wings: three feathers each side, low on the down beat.
  const int wy = (air ? (down ? 246 : 196) : 238);
  for (int i = 0; i < 3; ++i) {
    const int w = 96 - i * 24, y = wy + i * 10;
    render::rect(even(150 - w), y, even(w), 10, i ? gray : white);
    render::rect(330, y, even(w), 10, i ? gray : white);
  }
  // The head, from behind: comb, head, neck, and the saddle's horn.
  render::rect(232, 212, 16, 8, red);
  render::rect(226, 220, 28, 26, white);
  render::rect(230, 246, 20, 22, gray);
  render::rect(222, 268, 36, 12, brown);
  if (air) {
    const char* t = r.good ? "GOOD!" : "FLAP!";
    render::textOutline(even(240 - tw(t)), 150, t, (down || r.good) ? yellow : C_GRAY_LT, 2);
  } else if (r.hint) {
    render::textOutline(even(240 - tw("Z: get off") / 2), 180, "Z: get off", C_GRAY_LT);
  }
}

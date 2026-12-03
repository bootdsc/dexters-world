// =============================================================================
//  scene.cpp — see scene.h
// =============================================================================
#include "scene.h"

#include "raycast.h"
#include "render.h"

namespace scene {

void draw(const game::State& s, bool hand, bool live) {
  // The camera the frame is drawn from, which is not the camera the simulation
  // owns. Screen shake is a copy: shaking State::cam itself would drag the aim
  // ray with it, and the crosshair would stop agreeing with what a swing hits.
  raycast::Camera cam = s.cam;
  if (live) render::markWorldFrame();
  if (s.shake && live) {
    // Alternating rather than random, so it reads as a jolt and cannot wander.
    // The sign flips once a picture (on field 0), not once a tick: by tick
    // parity the two fields of one picture could take opposite offsets and
    // comb, or a steady two ticks a frame never flipped it at all.
    static uint8_t s_pic = 0;
    if (render::field() == 0) ++s_pic;
    const int k = (int)s.shake;
    const int sign = (s_pic & 1) ? 1 : -1;
    raycast::setPitch(cam, s.cam.horizon + sign * (k >> 2));
  }

  render::setWorldGone(s.worldGone);
  render::shadeFor(game::daylight(s), cam.horizon);
  render::setPlayerGlow(game::juiceLeft(s, game::SI_JUICE_GLOW) > 0);
  render::probeSprites(s, cam);
  render::drawWorld(cam,
                    s.aimValid ? s.aimX : -1,
                    s.aimValid ? s.aimY : -1,
                    s.aimValid ? s.aimZ : -1);
  render::drawSky(cam, game::daylight(s));
  render::drawMobs(s, cam);
  render::drawDrops(s, cam);
  render::drawPortal(s, cam);
  render::drawJuice(s, cam);
  render::drawShopRoom(s, cam);
  render::drawParticles(cam);
  if (hand) {
    render::drawBeam(s, cam);
    render::drawTool(s);
  }
  render::drawHurt(s);
}

}  // namespace scene

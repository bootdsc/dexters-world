// =============================================================================
//  unity.cpp — the files in the frame's path, compiled as one translation unit
//  so the compiler can inline across them.
//
//  ui, sfx, the app and the screenshot responder are cold and stay separate.
//  The host test envs compile these files directly instead, so a host failure
//  points at a file, and a part of the renderer that leans on another's
//  file-local state fails to link there rather than working by accident here.
// =============================================================================

#include "world.cpp"              // NOLINT(bugprone-suspicious-include)
#include "raycast.cpp"            // NOLINT(bugprone-suspicious-include)
#include "game.cpp"               // NOLINT(bugprone-suspicious-include)
#include "render/shade.cpp"       // NOLINT(bugprone-suspicious-include)
#include "render/draw2d.cpp"      // NOLINT(bugprone-suspicious-include)
#include "render/world_pass.cpp"  // NOLINT(bugprone-suspicious-include)
#include "render/sky.cpp"         // NOLINT(bugprone-suspicious-include)
#include "render/sprites.cpp"     // NOLINT(bugprone-suspicious-include)
#include "render/particles.cpp"   // NOLINT(bugprone-suspicious-include)
#include "render/hand.cpp"        // NOLINT(bugprone-suspicious-include)
#include "render/frame.cpp"       // NOLINT(bugprone-suspicious-include)

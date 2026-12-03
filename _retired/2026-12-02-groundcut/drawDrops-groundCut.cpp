// Retired 2026-12-02 from src/render/sprites.cpp drawDrops: the drop's own-floor
// retake. The walker now takes each occlusion sample at its edge with the part of
// the crossing cell in front of it, and every drawn sprite gets an edge 1/64 cell
// in front of itself (raycast::setZbucketProbes), so a drop's sample holds its
// floor only below it and this retake has nothing left to undo. Kept for the
// record; it let a wall in front of a drop through when the drop's cell
// straddled the bucket edge (WORKLIST F8, item c).

    // The drop's own floor must not hide it. A bucket's ground cut holds every
    // cell the ray entered before the bucket edge, so when the drop's cell
    // straddles that edge, its own floor, rising toward the horizon behind the
    // drop, cut the drop off at its top rows: a block drop 2 cells ahead was a
    // 3-row sliver, and the modeled item art (clear top rows) not there at all.
    // So a cut no higher than that floor can reach (ownTop) may be the floor,
    // and is retaken from the bucket where the ray enters the cell (nearB),
    // which cannot hold it; a cut above ownTop is a real wall and stands.
    // Depth is linear, so the cell's corners bound every column's entry and
    // exit, padded by half the billboard. Worked example, eye 1.6 over the
    // floor, cell from 1.3 to 2.7 deep, drop at 2.0: the floor reaches up to
    // 1.6 * PROJ / 2.9 below the horizon at most; a cut lower than that is
    // retaken from the bucket at depth 1.1.
    float cellNear = ty, cellFar = ty;
    {
      const float fx = floorf(d.x) - cam.px, fy = floorf(d.y) - cam.py;
      for (int k = 0; k < 4; ++k) {
        const float ex = fx + (float)(k & 1), ey = fy + (float)(k >> 1);
        const float dk = invDet * (-cam.planeY * ex + cam.planeX * ey);
        if (dk < cellNear) cellNear = dk;
        if (dk > cellFar) cellFar = dk;
      }
      cellNear -= 0.2f;
      cellFar += 0.2f;
    }
    const int nearB = raycast::zbucketOf(cellNear);
    const float eye = cam.z - d.z;   // d.z is the floor, or above it in flight
    const float ownD = eye >= 0.0f ? cellFar : (cellNear > 0.05f ? cellNear : 0.05f);
    const int ownTop = (int)((float)cam.horizon + eye * (float)raycast::PROJ / ownD);
    auto groundCut = [&](int c) {
      const int lim = (int)s_limit[c][bucket];
      return lim >= ownTop ? (int)s_limit[c][nearB] : lim;
    };

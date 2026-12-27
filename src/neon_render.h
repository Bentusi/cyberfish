#pragma once
#include <TFT_eSPI.h>
#include <math.h>
#include "neon_palette.h"
#include "neon_geometry.h"

namespace neon {

// ESP32 libm sinf/cosf cost grows sharply with large |x| (slow argument
// reduction). Virtual aquarium time grows monotonically, so every time-based
// trig call must fold its argument to (-2pi,2pi) first.
inline float sinfr(float x) {
  if (x > 6.2832f || x < -6.2832f) x = fmodf(x, 6.2831853f);
  return sinf(x);
}
inline float cosfr(float x) {
  if (x > 6.2832f || x < -6.2832f) x = fmodf(x, 6.2831853f);
  return cosf(x);
}

// Three-pass neon segment: outer halo (dark, offset), core, optional highlight.
inline void lineGlow(TFT_eSprite& s, int x0, int y0, int x1, int y1,
                     uint16_t core, uint16_t glow, uint16_t hi, int lvl) {
  if (lvl >= kGlowFull) {
    s.drawLine(x0 + 1, y0, x1 + 1, y1, glow);
    s.drawLine(x0 - 1, y0, x1 - 1, y1, glow);
    s.drawLine(x0, y0 + 1, x1, y1 + 1, glow);
    s.drawLine(x0, y0 - 1, x1, y1 - 1, glow);
  } else if (lvl == kGlowLite) {
    s.drawLine(x0 + 1, y0 + 1, x1 + 1, y1 + 1, glow);
  }
  s.drawLine(x0, y0, x1, y1, core);
  if (lvl >= kGlowFull && hi != core && abs(x1 - x0) + abs(y1 - y0) > 7) {
    s.drawLine(x0 - 1, y0 - 1, x1 - 1, y1 - 1, hi);
  }
}

// Tail-weighted body wave (head at +halfLen stays still).
inline float waveY(float xlocal, float halfLen, float phase, float t, float w) {
  float u = (halfLen - xlocal) / (2.0f * halfLen);
  if (u < 0.0f) u = 0.0f;
  if (u > 1.0f) u = 1.0f;
  u = u * u * sqrtf(u);
  return sinfr(t * kWaveSpeed + phase + xlocal * kWaveK) * kWaveAmp * w * u;
}

inline void drawCritter(TFT_eSprite& s, const CritterDef& d, float cx, float cy,
                        float phase, bool faceRight,
                        uint16_t body, uint16_t bodyGlow, uint16_t bodyHi,
                        uint16_t acc, uint16_t accGlow,
                        uint16_t back, uint16_t eye, int lvl, float t) {
  const float half = (float)d.halfLen;
  const float sign = faceRight ? 1.0f : -1.0f;
  for (int pi = 0; pi < d.nParts; pi++) {
    const Part& p = d.parts[pi];
    const uint16_t core = (p.role == 0) ? body : acc;
    const uint16_t glow = (p.role == 0) ? bodyGlow : accGlow;
    const uint16_t hi = (p.role == 0) ? bodyHi : core;
    const float w = (float)p.waveW / 7.0f;
    for (int si = 0; si < p.n; si++) {
      const Seg& g = p.segs[si];
      float wx0 = sign * (float)g.x0;
      float wx1 = sign * (float)g.x1;
      int X0 = (int)lroundf(cx + wx0);
      int Y0 = (int)lroundf(cy + (float)g.y0 + waveY(wx0, half, phase, t, w));
      int X1 = (int)lroundf(cx + wx1);
      int Y1 = (int)lroundf(cy + (float)g.y1 + waveY(wx1, half, phase, t, w));
      lineGlow(s, X0, Y0, X1, Y1, core, glow, hi, lvl);
      if (p.back && lvl >= kGlowLite) {
        if (lvl == kGlowLite && (si & 1)) continue;  // rear layer every other segment in Lite
        lineGlow(s, X0 + 3, Y0 + 2, X1 + 3, Y1 + 2, back, back, back, kGlowOff);
      }
    }
  }
  // eye pixel + halo dot
  int ex = (int)lroundf(cx + sign * (float)d.eyeX);
  int ey = (int)lroundf(cy + (float)d.eyeY + waveY(sign * (float)d.eyeX, half, phase, t, 0.0f));
  s.drawPixel(ex, ey, eye);
  if (lvl >= kGlowFull) s.drawPixel(ex + (faceRight ? 1 : -1), ey, bodyGlow);
}

}  // namespace neon

// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 KernAmp contributors. GPLv3 or later (see LICENSE).
//
// DockStyle (round D3, 2026-12-12): drawing helpers shared by the dock's two controls (the bar + tab row, the Signal Chain tab): the
// family's colours (ChainModel.h tok::), Barlow in its three weights at the guide's five sizes, letter-spaced group titles, the
// bar's icons as vector paths, and a small hover bubble. iPlug2 only here; the layout and the logic are in ChainModel / DockModel.
#pragma once

#include "ChainModel.h"

#include "IGraphics.h"

#include <chrono>
#include <cmath>
#include <string>
#include <vector>

namespace kernamp {
namespace dockstyle {

using namespace iplug;
using namespace iplug::igraphics;

inline IColor Rgb(uint32_t c, int a = 255) { return IColor(a, (c >> 16) & 255, (c >> 8) & 255, c & 255); }
inline IColor Mix(uint32_t a, uint32_t b, float t) {
  auto ch = [&](int sh) { return (int)std::lround(((a >> sh) & 255) * (1.f - t) + ((b >> sh) & 255) * t); };
  return IColor(255, ch(16), ch(8), ch(0));
}
inline IRECT R(const CRect& r) { return IRECT(r.l, r.t, r.r, r.b); }

// the type scale at 100 % (guide): 17 display bold, 13 group titles semibold caps, 12 labels / values, 11 secondary, 10 fine
enum class Weight { Regular, SemiBold, Bold };
inline const char* FontName(Weight w) { return w == Weight::Bold ? "Barlow-Bold" : w == Weight::SemiBold ? "Barlow-SemiBold" : "Barlow-Regular"; }
inline IText Text(float size, uint32_t color, Weight w = Weight::Regular, EAlign h = EAlign::Near, EVAlign v = EVAlign::Middle) {
  return IText(size, Rgb(color), FontName(w), h, v);
}

// letter-spaced caps (group titles): drawn glyph by glyph, `spacing` extra points between them
inline void DrawSpaced(IGraphics& g, const std::string& s, float x, float yMid, float size, uint32_t color, float spacing = 1.4f, Weight w = Weight::SemiBold) {
  const IText t = Text(size, color, w, EAlign::Near, EVAlign::Middle);
  float cx = x;
  for (char c : s) {
    const char one[2] = {c, 0};
    IRECT m;
    g.MeasureText(t, one, m);
    float adv = m.W();
    if (c == ' ') adv = size * 0.3f;
    g.DrawText(t, one, IRECT(cx, yMid - size, cx + size * 2.f, yMid + size));
    cx += adv + spacing;
  }
}

// a text that is cut with ".." to fit the width (a name in a chip, a row)
inline std::string Fit(IGraphics& g, const IText& t, const std::string& s, float w) {
  IRECT m;
  g.MeasureText(t, s.c_str(), m);
  if (m.W() <= w) return s;
  std::string out = s;
  while (out.size() > 1) {
    out.pop_back();
    while (!out.empty() && (out.back() & 0xC0) == 0x80) out.pop_back();   // never cut a UTF-8 sequence
    g.MeasureText(t, (out + "..").c_str(), m);
    if (m.W() <= w) return out + "..";
  }
  return out;
}

// the text broken into at most `maxLines` lines of at most `w` points, at spaces; the last line is cut with ".." when it still does not fit
inline std::vector<std::string> Wrap(IGraphics& g, const IText& t, const std::string& s, float w, int maxLines) {
  std::vector<std::string> lines;
  std::string cur;
  size_t i = 0;
  while (i <= s.size()) {
    size_t e = s.find(' ', i);
    if (e == std::string::npos) e = s.size();
    const std::string word = s.substr(i, e - i);
    const std::string tryLine = cur.empty() ? word : cur + " " + word;
    IRECT m;
    g.MeasureText(t, tryLine.c_str(), m);
    if (m.W() <= w || cur.empty()) cur = tryLine;
    else { lines.push_back(cur); cur = word; }
    i = e + 1;
  }
  if (!cur.empty()) lines.push_back(cur);
  if ((int)lines.size() > maxLines) {
    lines.resize((size_t)maxLines);
  }
  for (auto& l : lines) l = Fit(g, t, l, w);
  return lines;
}

// ---- icons (vector, 1.5 pt strokes) ----
inline void IconChevron(IGraphics& g, const IRECT& r, bool down, uint32_t col) {
  const float cx = r.MW(), cy = r.MH(), d = 4.f;
  const float s = down ? 1.f : -1.f;
  g.DrawLine(Rgb(col), cx - d, cy - s * 2.f, cx, cy + s * 2.f, nullptr, 1.8f);
  g.DrawLine(Rgb(col), cx, cy + s * 2.f, cx + d, cy - s * 2.f, nullptr, 1.8f);
}
inline void IconTriangle(IGraphics& g, const IRECT& r, bool left, uint32_t col) {
  const float cx = r.MW(), cy = r.MH(), s = left ? -1.f : 1.f;
  g.PathClear();
  g.PathMoveTo(cx - s * 4.f, cy);
  g.PathLineTo(cx + s * 4.f, cy - 6.f);
  g.PathLineTo(cx + s * 4.f, cy + 6.f);
  g.PathClose();
  g.PathFill(IPattern(Rgb(col)));
}
inline void IconUndo(IGraphics& g, const IRECT& r, bool redo, uint32_t col) {
  const float cx = r.MW(), cy = r.MH() + 1.f, rad = 6.f, s = redo ? -1.f : 1.f;
  // an arc of about 270 degrees with an arrowhead at its start
  const IColor c = Rgb(col);
  g.PathClear();
  const int n = 14;
  for (int k = 0; k <= n; ++k) {
    const float a = (-90.f + s * (-50.f + 230.f * (float)k / (float)n)) * 0.0174533f;
    const float px = cx + std::cos(a) * rad, py = cy + std::sin(a) * rad;
    if (k == 0) g.PathMoveTo(px, py); else g.PathLineTo(px, py);
  }
  g.PathStroke(IPattern(c), 1.6f);
  // the arrowhead at the start of the arc
  const float a0r = (-90.f + s * -50.f) * 0.0174533f;
  const float hx = cx + std::cos(a0r) * rad, hy = cy + std::sin(a0r) * rad;
  g.PathClear();
  g.PathMoveTo(hx - s * 3.f, hy - 4.f);
  g.PathLineTo(hx + s * 5.f, hy - 1.f);
  g.PathLineTo(hx - s * 1.f, hy + 4.f);
  g.PathClose();
  g.PathFill(IPattern(c));
}
inline void IconStar(IGraphics& g, const IRECT& r, bool filled, uint32_t col) {
  const float cx = r.MW(), cy = r.MH(), ro = 7.f, ri = 3.1f;
  g.PathClear();
  for (int k = 0; k < 10; ++k) {
    const float a = -1.5707963f + (float)k * 0.62831853f, rad = (k & 1) ? ri : ro;
    const float px = cx + std::cos(a) * rad, py = cy + std::sin(a) * rad;
    if (k == 0) g.PathMoveTo(px, py); else g.PathLineTo(px, py);
  }
  g.PathClose();
  if (filled) g.PathFill(IPattern(Rgb(col)));
  else g.PathStroke(IPattern(Rgb(col)), 1.4f);
}
inline void IconList(IGraphics& g, const IRECT& r, uint32_t col) {   // the library: three rows
  const float x0 = r.MW() - 7.f, x1 = r.MW() + 7.f;
  for (int i = -1; i <= 1; ++i) g.DrawLine(Rgb(col), x0, r.MH() + i * 5.f, x1, r.MH() + i * 5.f, nullptr, 1.8f);
}
inline void IconDots(IGraphics& g, const IRECT& r, uint32_t col) {
  for (int i = -1; i <= 1; ++i) g.FillCircle(Rgb(col), r.MW() + i * 6.f, r.MH(), 1.8f);
}

// ---- a small hover bubble, used by both controls ----
struct Tip {
  float x = 0, y = 0;
  std::string pending, shown;
  std::chrono::steady_clock::time_point since{};
  bool tracking = false;
  static constexpr int kDelayMs = 600;
  void over(float px, float py, const std::string& tip) {
    const bool moved = std::fabs(px - x) + std::fabs(py - y) > 3.f;
    x = px; y = py; tracking = true;
    if (tip != pending) { pending = tip; since = std::chrono::steady_clock::now(); shown.clear(); }
    else if (moved && !shown.empty() && tip.empty()) shown.clear();
  }
  void out() { tracking = false; pending.clear(); shown.clear(); }
  void hide() { since = std::chrono::steady_clock::now(); shown.clear(); }
  // true when the bubble just came up (the control redraws)
  bool tick() {
    if (tracking && shown.empty() && !pending.empty() && std::chrono::steady_clock::now() - since >= std::chrono::milliseconds(kDelayMs)) { shown = pending; return true; }
    return false;
  }
  void draw(IGraphics& g, const IRECT& bounds) const {
    if (shown.empty()) return;
    const IText f = Text(12.f, tok::text);
    IRECT m;
    g.MeasureText(f, shown.c_str(), m);
    const float pad = 6.f, w = std::min(m.W(), 360.f), h = 20.f;
    float l = x + 12.f, t = y + 22.f;
    if (l + w + 2 * pad > bounds.R) l = std::max(bounds.L, bounds.R - w - 2 * pad);
    if (t + h > bounds.B) t = std::max(bounds.T, y - h - 8.f);
    const IRECT box(l, t, l + w + 2 * pad, t + h);
    g.FillRoundRect(Rgb(tok::field, 245), box, 4.f);
    g.DrawRoundRect(Rgb(tok::edge), box, 4.f, nullptr, 1.f);
    g.DrawText(f, shown.c_str(), IRECT(l + pad, t, l + w + pad + 6.f, t + h));
  }
};

}  // namespace dockstyle
}  // namespace kernamp

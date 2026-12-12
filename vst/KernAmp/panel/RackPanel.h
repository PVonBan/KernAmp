// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
//
// RackPanel: the rack front panel as one self-drawing iPlug2 control (vector only, no bitmaps).
// It draws whatever PanelState says (LCD text, module LEDs, the GAIN ring) and turns clicks/drags into
// RackHost calls; it holds no panel logic of its own. Coordinates are in a 1400 x 392 design space
// scaled to the control's bounds.
#pragma once

#include "IControl.h"
#include "LcdRaster.h"
#include "RackControls.h"

#include <array>
#include <chrono>
#include <string>
#include <vector>

namespace kernamp {

class RackPanel : public iplug::igraphics::IControl {
 public:
  static constexpr float kW = 1400.f, kH = 392.f;
  RackPanel(const iplug::igraphics::IRECT& bounds, RackHost* host);

  void Draw(iplug::igraphics::IGraphics& g) override;
  void OnMouseDown(float x, float y, const iplug::igraphics::IMouseMod& mod) override;
  void OnMouseDrag(float x, float y, float dX, float dY, const iplug::igraphics::IMouseMod& mod) override;
  void OnMouseUp(float x, float y, const iplug::igraphics::IMouseMod& mod) override;
  void OnMouseWheel(float x, float y, const iplug::igraphics::IMouseMod& mod, float d) override;
  // Hover tooltips (Round D, 2026-12-11). The panel is one control with many hot spots, so it draws its own bubble:
  // after the pointer rests for kTipDelayMs over a key, knob, mode label, LCD chain box or the rig name, a small text.
  // TooltipAt is the text for a point ("" over nothing); the others are for the UI test driver.
  void OnMouseOver(float x, float y, const iplug::igraphics::IMouseMod& mod) override;
  void OnMouseOut() override;
  std::string TooltipAt(float x, float y) const;
  void ForceTooltip(float x, float y);            // test driver: the hover has lasted long enough
  const std::string& TooltipShown() const { return mTipText; }   // "" while no bubble is up
  static constexpr int kTipDelayMs = 600;
  bool IsDirty() override;   // also when a key backlight changed (TAP flashes on the beat)
  void OnTextEntryCompletion(const char* str, int valIdx) override;
  // right-click > Enter value...: a text entry over knob `k`, starting with `initial` (RackHost::KnobTextEntered gets the text)
  void BeginKnobText(RackKnob k, const std::string& initial);

  // Round D2 (2026-12-12): drops from the library. DropBegin: a drag of `kind` started -- every target that takes it is outlined;
  // DropMove: the pointer (window coordinates) moved -- the target under it is filled; DropEnd: the button went up -- returns
  // the target under (x, y) ({} = none) and clears the lights; DropCancel clears them. DropHitAt is the bare hit test.
  // A .wav dragged in from the Finder arrives as OnDrop at the place the pointer was last seen over the panel.
  void DropBegin(DropKind kind);
  void DropMove(float x, float y);
  DropHit DropEnd(float x, float y);
  void DropCancel();
  DropHit DropHitAt(DropKind kind, float x, float y) const;
  DropGeometry MakeDropGeometry() const;   // design units; what DropHitAt tests against
  // The centre of a target in window coordinates (the UI test driver drags to it); false when the target is not showing now.
  bool DropTargetCenter(DropTarget t, int slot, float& x, float& y) const;
  bool Dropping() const { return mDropKind != DropKind::None; }
  void OnDrop(const char* str) override;

 private:
  float S() const { return mRECT.W() / kW; }
  float X(float x) const { return mRECT.L + x * S(); }
  float Y(float y) const { return mRECT.T + y * S(); }
  int KnobAt(float x, float y) const;
  int ButtonAt(float x, float y) const;
  int ModeAt(float x, float y) const;
  int ChainAt(float x, float y) const;   // box 0..8 of the LCD signal chain row under the point, -1 none
  bool ChainActive() const;              // the chain row is showing (Browse mode, rig page, rig loaded)

  void DrawPanel(iplug::igraphics::IGraphics& g);
  void DrawLcd(iplug::igraphics::IGraphics& g);
  void DrawKnob(iplug::igraphics::IGraphics& g, int k);
  void DrawButton(iplug::igraphics::IGraphics& g, int b);
  void DrawArcText(iplug::igraphics::IGraphics& g, const char* text, float cx, float cy, float r, float size);

  // NanoVG resources (created lazily per drawing context): the LCD dot texture and the powder-coat texture
  void* mVg = nullptr;
  int mLcdImg = -1, mGrainImg = -1;
  uint32_t mLcdRev = 0xFFFFFFFF;
  LcdRaster mLcd;
  std::vector<uint8_t> mLcdTex;

  RackHost* mHost;
  std::array<float, (size_t)RackButton::Count> mLight{};   // backlights as last drawn
  int mDragKnob = -1;
  int mPressedButton = -1;
  float mDragAccum = 0;   // detent knobs (TYPE, BROWSE): pixels toward the next step
  std::array<float, (size_t)RackKnob::Count> mKnobAngle{};   // cap rotation in degrees (encoders: free)
  std::chrono::steady_clock::time_point mLastFlicker{};      // the last redraw for the PWM flicker
  // double-click on a knob resets it (RackHost::KnobReset): the last press on a knob, and whether it was dragged since
  int mLastKnobDown = -1;
  // a press on an LCD chain box: a click opens its menu, a drag onto another box moves the effect (RackHost::ChainDropped)
  int mChainDown = -1, mChainOver = -1;
  bool mChainDragged = false;
  int mTextKnob = -1;   // the knob of the open text entry
  // hover tooltip state
  float mHoverX = 0, mHoverY = 0;
  std::string mHoverTip;                 // what the point under the pointer would say
  std::chrono::steady_clock::time_point mHoverSince{};
  bool mHoverTracking = false;
  std::string mTipText;                  // the bubble that is up ("" none)
  float mTipX = 0, mTipY = 0;
  void HideTip();
  void DrawTip(iplug::igraphics::IGraphics& g);
  bool mKnobDragged = false;
  DropKind mDropKind = DropKind::None;   // a library drag in progress
  DropHit mDropOver;                      // the target under the pointer
  void DrawDropTargets(iplug::igraphics::IGraphics& g);
  std::chrono::steady_clock::time_point mLastKnobDownAt{};
};

}  // namespace kernamp

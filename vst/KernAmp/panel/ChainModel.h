// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 KernAmp contributors. GPLv3 or later (see LICENSE).
//
// ChainModel (round D3, 2026-12-12): the logic of the dock's Signal Chain tab that needs no iPlug2 and no firmware, so
// tests/signal_chain_test.cpp can run it anywhere:
//   - the eleven slots in signal order (Stomps A-D | Stack AMP, EQ, CAB | Effects X, MOD, DLY, REV), their sections and tints;
//   - the geometry of the chain strip (section panels, chips, on/off switches, arrows) and its hit tests;
//   - what a drag may land on (accepting chips) and what it does there (load a type, swap, empty, use an amp / cabinet);
//   - the Effects browser's categories (from the firmware's colour sets) and its search;
//   - the effect preset files (own presets in a folder next to the rigs);
//   - the editor's control grid and the knob arc rules (origin / centre, fine drag, value steps);
//   - the "try, keep, back" step logic of the left column (click or arrow keys try, Enter keeps, Esc goes back).
#pragma once

#include "PanelModel.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace kernamp {

// ---- slots -------------------------------------------------------------------------------------------------------

enum class ChainSection { Stomps = 0, Stack = 1, Effects = 2 };
constexpr int kChainSlotCount = 11;

struct ChainSlotDef {
  Module module;
  const char* tag;       // the chip's slot name: "A" .. "REV"
  ChainSection section;
};
const ChainSlotDef& ChainSlotAt(int i);   // 0..10: A B C D | AMP EQ CAB | X MOD DLY REV
int ChainIndexOf(Module m);               // -1 for a module that is not a slot of the chain
inline int ChainSlotCountIn(ChainSection s) { return s == ChainSection::Stomps ? 4 : s == ChainSection::Stack ? 3 : 4; }
inline bool ChainIsEffectSlot(int i) { return i >= 0 && i < kChainSlotCount && (i < 4 || i >= 7); }   // holds an effect (A-D, X, MOD, DLY, REV)
inline bool ChainIsAmp(int i) { return i == 4; }
inline bool ChainIsEq(int i) { return i == 5; }
inline bool ChainIsCab(int i) { return i == 6; }
const char* ChainSectionTitle(ChainSection s);   // "STOMPS", "STACK", "EFFECTS"

// Family tokens (dci-core tokens: base neutrals, semantic on / attention, the KernAmp accent) and the section tints.
// 0xRRGGBB. The accent is the family's effects hue (OKLCH L .80 C .12 H 250), as for every plug-in of its kind.
namespace tok {
constexpr uint32_t bg = 0x121214, surface = 0x1C1C20, raised = 0x2A2A30, field = 0x0E0E10, border = 0x3E3E47, edge = 0x767682;
constexpr uint32_t text = 0xECECEF, textDim = 0xB9B9C2, textFaint = 0x9A9AA5, on = 0x5BC98A, attention = 0xF2B84B, clip = 0xFF6B5E;
constexpr uint32_t focus = 0x7FB2FF, accent = 0x8FB6F2, onAccent = 0x121214;
}  // namespace tok

struct ChainTint {
  uint32_t panel;    // the section panel's fill
  uint32_t edge;     // its outline
  uint32_t accent;   // the editor's heading line and the selected chip's accent under this tint
};
ChainTint ChainTintOf(ChainSection s);   // Stomps cool blue, Stack warm, Effects green

// ---- geometry (design units; the control draws them scaled) -------------------------------------------------------

struct CRect {
  float l = 0, t = 0, r = 0, b = 0;
  float w() const { return r - l; }
  float h() const { return b - t; }
  float cx() const { return (l + r) * 0.5f; }
  float cy() const { return (t + b) * 0.5f; }
  bool contains(float x, float y) const { return x >= l && x < r && y >= t && y < b; }
  CRect inset(float d) const { return {l + d, t + d, r - d, b - d}; }
};

constexpr float kChipW = 100.f, kChipH = 72.f, kSwitchSize = 20.f;
constexpr float kTitleH = 20.f;

struct ChainStripLayout {
  CRect strip;                          // the whole strip
  CRect section[3];                     // the tinted panels
  CRect title[3];                       // their titles ("STOMPS" ...)
  CRect chip[kChainSlotCount];
  CRect sw[kChainSlotCount];            // the on / off switch inside each chip (top right)
  CRect arrow[kChainSlotCount - 1];     // between chip i and i + 1 (the arrow is drawn centred in it)
  CRect nameBox[kChainSlotCount];       // the effect's name, up to two lines (lower part of the chip)
};
// The strip laid out over a rect of `w` x its natural height with its top-left at (x, y). Chips keep kChipW; the free width goes
// into the gaps (arrows) so the strip always fills `w`.
ChainStripLayout MakeChainStrip(float x, float y, float w);
float ChainStripHeight();
int ChainChipAt(const ChainStripLayout& L, float x, float y);       // 0..10, -1 none
int ChainSwitchAt(const ChainStripLayout& L, float x, float y);     // the chip whose on / off switch is under the point, -1 none

// The three areas below the strip, in a content rect of w x h at (x, y): the left column (browser) and the editor.
struct ChainPaneLayout {
  CRect strip, left, editor;
  CRect search, cats, list;       // inside the left column
  CRect editHeader, editBody;     // inside the editor
};
ChainPaneLayout MakeChainPanes(float x, float y, float w, float h);

// ---- what a drag may land on -------------------------------------------------------------------------------------

// What is being dragged over the chain: an effect type (the Effects browser, or a saved effect preset: `type` is its type id), a
// chip of the chain itself (`from` = its slot), an amp / cabinet entry or a rig of the library (Amplifiers / Cabinets sections, the
// rig list), or an impulse response.
enum class ChainDrag { None, EffectType, Chip, Amp, Cab, Rig, Ir };
enum class ChainAction { None, SetType, Swap, UseAmp, UseCab, LoadIrAsCab };

// May effect type `type` sit in slot `slot` (0..10)? A DLY slot takes the delay types 145-166, a REV slot the reverb types 177-193,
// every other effect slot any type; type 0 (empty) always; AMP / EQ / CAB take no effect type.
bool ChainSlotTakesType(int slot, int type);
// What dropping `kind` on chip `target` does; `type` is the effect type for EffectType, `from` the slot for Chip. None = refused (the
// chip does not light up).
ChainAction ChainActionFor(ChainDrag kind, int target, int type = 0, int from = -1, int typeInTarget = 0, int typeInFrom = 0);
// The chips that light up while `kind` is dragged.
std::vector<int> ChainAcceptors(ChainDrag kind, int type = 0, int from = -1, const std::vector<int>& typeInSlot = {});
// A chip dragged out of the strip: a release outside every chip and outside the strip's panels empties an effect slot (A-D, X, MOD,
// DLY, REV). AMP / EQ / CAB cannot be emptied. `moved` = the pointer travelled at least kDragStart since the press.
constexpr float kDragStart = 6.f;
bool ChainDragEmpties(const ChainStripLayout& L, int from, float x, float y, bool moved);

// ---- Effects browser: categories, search ---------------------------------------------------------------------------

struct EffectItem { int type = 0; std::string name; std::string category; uint32_t color = 0; };
struct EffectCategory { std::string name; uint32_t color = 0; std::vector<int> types; };

// Categories from the firmware's colour sets ("ReverbColorSet", "DelayColorSet", ... : every set whose name ends in "ColorSet"). Input:
// the sets as (set name, member type ids) in the firmware's order, and every type (id, name) in list order. A type goes to the first
// set that holds it; a type in no set goes to "Other". The category's colour is `colorOf` of its first type. Names drop "ColorSet" and
// get a space before every capital ("StompColorSet" -> "Stomp"). Categories with no type in `types` are left out.
std::vector<EffectCategory> BuildEffectCategories(const std::vector<std::pair<std::string, std::vector<int>>>& sets,
                                                  const std::vector<std::pair<int, std::string>>& types,
                                                  uint32_t (*colorOf)(int type, void* ctx), void* ctx);
// The rows of the browser: only the types `slot` takes, in the category `category` ("" = all), whose name or category matches every
// word of `search` (case-blind), grouped by category in the categories' order.
std::vector<EffectItem> FilterEffects(const std::vector<EffectCategory>& cats, const std::vector<std::pair<int, std::string>>& types,
                                      int slot, const std::string& category, const std::string& search);

// ---- effect preset files -----------------------------------------------------------------------------------------

// An effect preset: the type and the values of the slot's unit, as (offset in the unit, value) pairs -- offset 0 is the type itself and
// is not stored, the enable parameter is not stored either, so a preset applies to any slot that takes the type.
struct EffectPreset {
  std::string name;
  int type = 0;
  std::vector<std::pair<int, int>> values;   // (unit offset, 14-bit value)
  std::string file;                          // where it was read from / written to
};
std::string EffectPresetText(const EffectPreset& p);                      // the file's text
bool ParseEffectPreset(const std::string& text, EffectPreset& out);       // false: not a preset file
// <folder>/Effect Presets, next to the rigs: the first user rig location, else the folder of the rig that is loaded, else `fallback`.
std::string EffectPresetDir(const std::string& rigLocations, const std::string& currentRigPath, const std::string& fallback);
// Writes the preset into `dir` (made if missing) as "<safe name>.kfx", never over an existing file ("name 2.kfx"). Returns the path or "".
std::string SaveEffectPreset(const std::string& dir, EffectPreset& p);
std::vector<EffectPreset> ListEffectPresets(const std::string& dir);      // every .kfx in the folder, sorted by name without case
bool DeleteEffectPreset(const std::string& file);                        // the file only; nothing else is touched
std::string SafePresetName(const std::string& name);

// ---- editor knobs ------------------------------------------------------------------------------------------------

constexpr int kRawMax = 16383;
// The arc of a knob at raw value v: from the origin to the value. Unipolar: origin at the minimum; bipolar (centre above the minimum): at
// the centre. a0 / a1 are the arc's start and end as 0..1 positions on the knob's sweep (0 = fully counter-clockwise, 1 = fully clockwise).
struct KnobArc { float a0 = 0, a1 = 0; bool bipolar = false; };
KnobArc ComputeKnobArc(int v, int minV, int maxV, int center);
// A vertical drag: 200 design points are the full range, `fine` (Shift or Cmd) one tenth. Returns the new raw value, clamped.
int DragValue(int start, float dyUp, bool fine, int minV, int maxV);
// A wheel notch: one step (1 / 100 of the range, at least 1), fine one tenth of that (at least 1); `dir` +1 / -1.
int WheelValue(int v, int dir, bool fine, int minV, int maxV);
// A keyboard step (arrows): the same step size as the wheel; Home / End go to the ends.
int KeyValue(int v, int dir, bool fine, int minV, int maxV);

struct ControlCell { CRect r; CRect label, body, value; };
// Cells of the editor body: `n` controls flowing left to right, top to bottom in rows of as many cells as fit `body.w()`.
// Each cell is 76 x 96: the label above (12 pt), the control (a 40 pt knob, a switch or a menu) in the middle, the value box below.
std::vector<ControlCell> LayoutControls(const CRect& body, int n);
constexpr float kCellW = 76.f, kCellH = 96.f;
int ControlsPerPage(const CRect& body);

// ---- try, keep, back ---------------------------------------------------------------------------------------------

// The left column's list: the selected row moves with the arrow keys and wraps; a mouse click selects a row. Each move "tries" that
// row on the rig; Enter keeps (the try becomes one undo step), Esc puts the slot back as it was.
int StepRow(int cur, int dir, int count);
enum class TryState { Idle, Trying };
struct TrySession {
  TryState state = TryState::Idle;
  int slot = -1;
  int row = -1;                               // the row being tried
  std::vector<std::pair<int, int>> snapshot;  // the unit's values before the first try
  int snapshotType = 0;
};

}  // namespace kernamp

// Round D3 (2026-12-12): the dock's logic without firmware or iPlug2 -- the bar and tab layout, the chain strip and its hit tests, which
// chips accept which drag, the Effects browser's categories and search, effect preset files, the knob rules, the try / keep / back steps.
#include "panel/ChainModel.h"
#include "panel/DockModel.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

using namespace kernamp;
namespace fs = std::filesystem;

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)
#define NEAR(a, b) CHECK(std::fabs((double)(a) - (double)(b)) < 1e-3)

static uint32_t colorOfTest(int t, void*) { return t >= 177 && t <= 193 ? 0x40C060 : t >= 145 && t <= 166 ? 0x30B0A0 : t == 5 ? 1u : 0xC08030; }

int main() {
  // ---- slots
  CHECK(kChainSlotCount == 11);
  CHECK(std::string(ChainSlotAt(0).tag) == "A" && std::string(ChainSlotAt(4).tag) == "AMP" && std::string(ChainSlotAt(10).tag) == "REV");
  CHECK(ChainSlotAt(0).section == ChainSection::Stomps && ChainSlotAt(5).section == ChainSection::Stack && ChainSlotAt(7).section == ChainSection::Effects);
  CHECK(ChainIndexOf(Module::Cab) == 6 && ChainIndexOf(Module::Delay) == 9 && ChainIndexOf(Module::Input) == -1);
  CHECK(ChainIsEffectSlot(3) && !ChainIsEffectSlot(4) && !ChainIsEffectSlot(6) && ChainIsEffectSlot(7));
  CHECK(ChainTintOf(ChainSection::Stomps).panel != ChainTintOf(ChainSection::Stack).panel);
  CHECK(ChainTintOf(ChainSection::Effects).panel != ChainTintOf(ChainSection::Stack).panel);

  // ---- strip layout: fills the width, chips in signal order, no overlaps, targets >= 20, arrows between chips
  for (float w : {1384.f, 1100.f}) {
    const ChainStripLayout L = MakeChainStrip(8.f, 8.f, w);
    NEAR(L.strip.w(), w);
    CHECK(L.chip[0].l >= L.strip.l && L.chip[10].r <= L.strip.r + 0.01f);
    for (int i = 0; i + 1 < kChainSlotCount; ++i) {
      CHECK(L.chip[i].r < L.chip[i + 1].l);
      CHECK(L.arrow[i].w() > 0.f);
      NEAR(L.arrow[i].l, L.chip[i].r);
    }
    for (int i = 0; i < kChainSlotCount; ++i) {
      CHECK(L.sw[i].w() >= 20.f && L.sw[i].h() >= 20.f);
      CHECK(L.chip[i].contains(L.sw[i].cx(), L.sw[i].cy()));
      CHECK(ChainChipAt(L, L.chip[i].cx(), L.chip[i].cy()) == i);
      CHECK(ChainSwitchAt(L, L.sw[i].cx(), L.sw[i].cy()) == i);
      CHECK(ChainSwitchAt(L, L.chip[i].l + 6, L.chip[i].b - 6) == -1);
      CHECK(L.nameBox[i].h() >= 28.f);   // two lines of 12 pt
    }
    // space sets the sections apart: the gap between sections is wider than between chips of one section
    const float inner = L.chip[1].l - L.chip[0].r, outer = L.chip[4].l - L.chip[3].r;
    CHECK(outer > inner);
    CHECK(ChainChipAt(L, -5, -5) == -1);
    CHECK(L.section[0].r <= L.section[1].l && L.section[1].r <= L.section[2].l);
  }
  const ChainPaneLayout P = MakeChainPanes(0, 0, 1400, 400);
  CHECK(P.left.w() == 320.f && P.editor.l > P.left.r && P.list.b <= P.left.b && P.editBody.h() > 2.f * kCellH);

  // ---- slots and types
  CHECK(ChainSlotTakesType(9, 150) && !ChainSlotTakesType(9, 180) && ChainSlotTakesType(10, 180) && !ChainSlotTakesType(10, 150));
  CHECK(ChainSlotTakesType(0, 150) && ChainSlotTakesType(0, 180) && ChainSlotTakesType(7, 3) && ChainSlotTakesType(8, 3));
  CHECK(ChainSlotTakesType(0, 0) && ChainSlotTakesType(9, 0) && !ChainSlotTakesType(4, 3) && !ChainSlotTakesType(6, 0));

  // ---- drags: accepting chips
  {
    auto acc = ChainAcceptors(ChainDrag::EffectType, 150);   // a delay type: A-D, X, MOD, DLY
    CHECK((acc == std::vector<int>{0, 1, 2, 3, 7, 8, 9}));
    acc = ChainAcceptors(ChainDrag::EffectType, 180);        // a reverb type: A-D, X, MOD, REV
    CHECK((acc == std::vector<int>{0, 1, 2, 3, 7, 8, 10}));
    acc = ChainAcceptors(ChainDrag::EffectType, 3);          // anything else: not DLY, not REV
    CHECK((acc == std::vector<int>{0, 1, 2, 3, 7, 8}));
    CHECK(ChainAcceptors(ChainDrag::Amp) == std::vector<int>{4});
    CHECK(ChainAcceptors(ChainDrag::Cab) == std::vector<int>{6});
    CHECK((ChainAcceptors(ChainDrag::Rig) == std::vector<int>{4, 6}));
    CHECK((ChainAcceptors(ChainDrag::Ir) == std::vector<int>{4, 6}));
    // a chip onto another: swaps when both slots take each other's type; an empty target takes the move
    std::vector<int> types(kChainSlotCount, 0);
    types[0] = 150; types[9] = 160; types[7] = 3; types[1] = 0;
    acc = ChainAcceptors(ChainDrag::Chip, 0, 0, types);       // the delay in A: B, C, D, X, MOD, DLY (swap with DLY's delay); not REV (its empty slot takes a delay? no: REV refuses a delay)
    CHECK((acc == std::vector<int>{1, 2, 3, 7, 8, 9}));
    acc = ChainAcceptors(ChainDrag::Chip, 0, 7, types);       // X holds type 3: DLY would get a non-delay -> refused
    CHECK((acc == std::vector<int>{0, 1, 2, 3, 8}));
    CHECK(ChainActionFor(ChainDrag::Chip, 4, 0, 0) == ChainAction::None);   // never onto AMP
    CHECK(ChainActionFor(ChainDrag::Chip, 0, 0, 4) == ChainAction::None);   // AMP never moves
    CHECK(ChainActionFor(ChainDrag::Chip, 0, 0, 0) == ChainAction::None);   // not onto itself
    CHECK(ChainActionFor(ChainDrag::EffectType, 7, 5) == ChainAction::SetType);
    CHECK(ChainActionFor(ChainDrag::EffectType, 7, 0) == ChainAction::None);
    CHECK(ChainActionFor(ChainDrag::Amp, 4) == ChainAction::UseAmp && ChainActionFor(ChainDrag::Cab, 6) == ChainAction::UseCab);
    CHECK(ChainActionFor(ChainDrag::Cab, 4) == ChainAction::None && ChainActionFor(ChainDrag::Amp, 6) == ChainAction::None);
    CHECK(ChainActionFor(ChainDrag::Ir, 4) == ChainAction::LoadIrAsCab && ChainActionFor(ChainDrag::Ir, 6) == ChainAction::LoadIrAsCab);
    CHECK(ChainActionFor(ChainDrag::Rig, 4) == ChainAction::UseAmp && ChainActionFor(ChainDrag::Rig, 6) == ChainAction::UseCab);
    CHECK(ChainActionFor(ChainDrag::None, 0) == ChainAction::None && ChainActionFor(ChainDrag::Amp, 11) == ChainAction::None);
    // a chip dragged out empties it; out of the strip only, and only an effect slot, and only after a real drag
    const ChainStripLayout L = MakeChainStrip(8, 8, 1384);
    CHECK(ChainDragEmpties(L, 0, 700, 300, true));
    CHECK(!ChainDragEmpties(L, 0, 700, 300, false));
    CHECK(!ChainDragEmpties(L, 0, L.chip[5].cx(), L.chip[5].cy(), true));
    CHECK(!ChainDragEmpties(L, 0, (L.chip[0].r + L.chip[1].l) / 2, L.chip[0].cy(), true));
    CHECK(!ChainDragEmpties(L, 4, 700, 300, true) && !ChainDragEmpties(L, 5, 700, 300, true) && !ChainDragEmpties(L, 6, 700, 300, true));
    CHECK(ChainDragEmpties(L, 10, 20, 300, true));
  }

  // ---- Effects browser
  {
    const std::vector<std::pair<std::string, std::vector<int>>> sets = {
        {"ReverbColorSet", {64, 177, 178, 193}}, {"DelayColorSet", {145, 150, 160}}, {"WahPedalSet", {1}}, {"GateColorSet", {2}},
        {"StompColorSet", {3, 4}}, {"DelayColorSet", {3}}};
    const std::vector<std::pair<int, std::string>> types = {{0, "Empty"}, {1, "Wah Wah"}, {2, "Noise Gate"}, {3, "Green Scream"}, {4, "Distortion"}, {5, "Orphan"},
                                                           {145, "Single Delay"}, {150, "Tape Delay"}, {160, "Dual Delay"}, {177, "Hall Reverb"}, {178, "Room Reverb"}, {193, "Spring Reverb"}};
    const auto cats = BuildEffectCategories(sets, types, colorOfTest, nullptr);
    CHECK(cats.size() == 5);   // Reverb, Delay, Gate, Stomp, Other (the set that is not a colour set is ignored, the duplicate set too)
    CHECK(cats.size() == 5 && cats[0].name == "Reverb" && cats[1].name == "Delay" && cats[2].name == "Gate" && cats[3].name == "Stomp" && cats[4].name == "Other");
    CHECK(cats.size() == 5 && cats[0].types == std::vector<int>({177, 178, 193}));   // 64 is in the set but not in the type list
    CHECK(cats.size() == 5 && cats[4].types == std::vector<int>({1, 5}));           // Wah (its set is not a colour set) and the orphan
    CHECK(cats.size() == 5 && cats[0].color == 0x40C060 && cats[1].color == 0x30B0A0);
    CHECK(cats.size() == 5 && cats[4].color == 0xC08030);   // the first type whose colour is a real colour (5 gives 1 = off): Wah's
    // filters: by slot, category, words
    auto all = FilterEffects(cats, types, 0, "", "");
    CHECK(all.size() == 11);   // everything but "Empty"
    auto dly = FilterEffects(cats, types, 9, "", "");
    CHECK(dly.size() == 3 && dly[0].type == 145);
    auto rev = FilterEffects(cats, types, 10, "", "");
    CHECK(rev.size() == 3 && rev[0].category == "Reverb");
    CHECK(FilterEffects(cats, types, 0, "Reverb", "").size() == 3);
    CHECK(FilterEffects(cats, types, 0, "", "tape").size() == 1);
    CHECK(FilterEffects(cats, types, 0, "", "REVERB room").size() == 1);   // the category name counts, words are all required, case-blind
    CHECK(FilterEffects(cats, types, 0, "", "zzz").empty());
    CHECK(FilterEffects(cats, types, 4, "", "").empty());   // the amp takes no effect
  }

  // ---- effect presets
  {
    const std::string dir = (fs::temp_directory_path() / "kernamp_chain_test_presets").string();
    std::error_code ec;
    fs::remove_all(dir, ec);
    EffectPreset p;
    p.name = "Slap: 120 ms / wide";
    p.type = 150;
    p.values = {{2, 8000}, {5, 123}, {9, 16383}};
    const std::string f1 = SaveEffectPreset(dir, p);
    CHECK(!f1.empty() && fs::exists(f1));
    CHECK(f1.find("Slap- 120 ms - wide.kfx") != std::string::npos);
    const std::string f2 = SaveEffectPreset(dir, p);   // same name: never over the first
    CHECK(!f2.empty() && f2 != f1 && fs::exists(f1) && fs::exists(f2));
    EffectPreset q;
    p.name = "Another";
    p.type = 180;
    p.values.clear();
    SaveEffectPreset(dir, p);
    const auto list = ListEffectPresets(dir);
    CHECK(list.size() == 3);
    CHECK(list.size() == 3 && list[0].name == "Another" && list[0].type == 180 && list[0].values.empty());
    CHECK(list.size() == 3 && list[1].name == "Slap: 120 ms / wide" && list[1].type == 150 && list[1].values.size() == 3);
    CHECK(list.size() == 3 && list[1].values[0].first == 2 && list[1].values[0].second == 8000 && list[1].values[2].second == 16383);
    CHECK(DeleteEffectPreset(f2) && !fs::exists(f2) && ListEffectPresets(dir).size() == 2);
    { std::ofstream bad(dir + "/junk.kfx"); bad << "not a preset"; }
    { std::ofstream other(dir + "/notes.txt"); other << "x"; }
    CHECK(ListEffectPresets(dir).size() == 2);
    CHECK(!DeleteEffectPreset(dir + "/notes.txt") && fs::exists(dir + "/notes.txt"));   // only presets are ever removed
    CHECK(!ParseEffectPreset("KernAmp effect preset 1\nname=x\n", q));                   // no type
    CHECK(ParseEffectPreset("KernAmp effect preset 1\r\nname=x\r\ntype=7\r\nv=3:40\r\nv=0:5\r\nv=4:99999\r\n", q) && q.values.size() == 1);
    CHECK(SafePresetName("  ..  ") == "Effect" && SafePresetName("a/b\\c") == "a-b-c" && SafePresetName("").size() > 0);
    CHECK(EffectPresetDir("/rigs/mine|/rigs/other", "/x/y/z.kipr", "/cfg") == "/rigs/mine/Effect Presets");
    CHECK(EffectPresetDir("", "/x/y/z.kipr", "/cfg") == "/x/y/Effect Presets");
    CHECK(EffectPresetDir("", "preview:3", "/cfg") == "/cfg/Effect Presets");
    CHECK(EffectPresetDir("", "", "") == "Effect Presets");
    fs::remove_all(dir, ec);
  }

  // ---- knobs
  {
    KnobArc a = ComputeKnobArc(0, 0, 16383, 0);
    NEAR(a.a0, 0); NEAR(a.a1, 0); CHECK(!a.bipolar);
    a = ComputeKnobArc(8192, 0, 16383, 0);
    NEAR(a.a0, 0); CHECK(std::fabs(a.a1 - 0.5f) < 0.001f);
    a = ComputeKnobArc(4096, 0, 16383, 8192);   // bipolar: the arc runs from the centre
    CHECK(a.bipolar && std::fabs(a.a0 - 0.5f) < 0.001f && std::fabs(a.a1 - 0.25f) < 0.001f);
    a = ComputeKnobArc(8192, 0, 16383, 8192);
    CHECK(a.bipolar && std::fabs(a.a0 - a.a1) < 1e-6f);
    // full range in 200 points, fine = a tenth, clamped
    CHECK(DragValue(0, 200.f, false, 0, 16383) == 16383);
    CHECK(DragValue(0, 100.f, false, 0, 16383) == 8192 || DragValue(0, 100.f, false, 0, 16383) == 8191);
    CHECK(std::abs(DragValue(5000, 100.f, true, 0, 16383) - 5819) <= 1);
    CHECK(DragValue(100, -500.f, false, 0, 16383) == 0 && DragValue(16000, 500.f, false, 0, 16383) == 16383);
    CHECK(WheelValue(1000, 1, false, 0, 16383) == 1163 && WheelValue(1000, -1, true, 0, 16383) == 984);
    CHECK(WheelValue(5, -1, false, 0, 16383) == 0 && WheelValue(16380, 1, false, 0, 16383) == 16383);
    CHECK(WheelValue(3, 1, false, 0, 9) == 4 && WheelValue(3, 1, true, 0, 9) == 4);   // small ranges: at least one step
    CHECK(KeyValue(1000, 1, false, 0, 16383) == WheelValue(1000, 1, false, 0, 16383));
  }

  // ---- editor grid
  {
    const ChainPaneLayout Q = MakeChainPanes(0, 0, 1400, 400);
    const int perPage = ControlsPerPage(Q.editBody);
    CHECK(perPage >= 24);   // an effect's parameters fit on one page
    const auto cells = LayoutControls(Q.editBody, 30);
    CHECK(cells.size() == 30);
    for (size_t i = 0; i < cells.size(); ++i) {
      CHECK(cells[i].body.w() >= 36.f && cells[i].body.h() >= 36.f);
      CHECK(cells[i].label.b <= cells[i].body.t && cells[i].body.b <= cells[i].value.t);   // label above, knob, value box below
      if (i + 1 < cells.size() && cells[i].r.t == cells[i + 1].r.t) CHECK(cells[i].r.r <= cells[i + 1].r.l + 0.01f);
    }
    CHECK(cells[0].r.l == Q.editBody.l && cells[0].r.t == Q.editBody.t);
  }

  // ---- try / keep / back steps
  CHECK(StepRow(-1, 1, 5) == 0 && StepRow(-1, -1, 5) == 4 && StepRow(4, 1, 5) == 0 && StepRow(0, -1, 5) == 4 && StepRow(2, 1, 5) == 3);
  CHECK(StepRow(0, 1, 0) == -1 && StepRow(9, 1, 5) == 0);

  // ---- dock bar and tabs
  {
    const DockLayout L = MakeDockLayout(0, 0, 1400, 400);
    NEAR(L.bar.h(), 38.f);
    // the order, left to right: fold, undo, redo, prev, name, next, favourite, library, A/B, readout, OUT, Save, menu, zoom, bypass
    const BarItem order[] = {BarItem::Fold, BarItem::Undo, BarItem::Redo, BarItem::Prev, BarItem::RigName, BarItem::Next, BarItem::Favourite, BarItem::Library,
                             BarItem::Compare, BarItem::Readout, BarItem::Out, BarItem::Save, BarItem::Menu, BarItem::Zoom, BarItem::Bypass};
    for (size_t i = 0; i + 1 < sizeof order / sizeof order[0]; ++i) CHECK(L.item[(size_t)order[i]].r <= L.item[(size_t)order[i + 1]].l);
    for (size_t i = 0; i < (size_t)BarItem::Count; ++i) {
      CHECK(L.item[i].h() >= 20.f && L.item[i].w() >= 20.f);
      CHECK(L.item[i].l >= 0 && L.item[i].r <= 1400 && L.item[i].t >= L.bar.t && L.item[i].b <= L.bar.b);
      CHECK(std::string(BarItemName((BarItem)i)).size() > 0);
      CHECK(DockBarItemAt(L, L.item[i].cx(), L.item[i].cy()) == (BarItem)i);
    }
    // the rig group stays centred on the bar
    const float gl = L.item[(size_t)BarItem::Prev].l, gr = L.item[(size_t)BarItem::Library].r;
    CHECK(std::fabs((gl + gr) / 2.f - 700.f) < 0.5f);
    CHECK(DockBarItemAt(L, 1, 1) == BarItem::Count && DockBarItemAt(L, 700, 60) == BarItem::Count);
    // tabs: Library | Signal Chain; modes on the right: Overlay, Docked, Hidden
    CHECK(L.tab[0].r <= L.tab[1].l && DockTabAt(L, L.tab[1].cx(), L.tab[1].cy()) == 1 && DockTabAt(L, L.tab[0].cx(), L.tab[0].cy()) == 0 && DockTabAt(L, 700, 50) == -1);
    CHECK(L.mode[0].r <= L.mode[1].l && L.mode[1].r <= L.mode[2].l && L.mode[2].r <= 1400 - kBarPad + 0.01f);
    CHECK(DockModeAt(L, L.mode[2].cx(), L.mode[2].cy()) == 2 && DockModeAt(L, L.mode[0].cx(), L.mode[0].cy()) == 0);
    CHECK(L.tabRow.t == L.bar.b && L.content.t == L.tabRow.b && std::fabs(L.content.h() - 400.f) < 0.01f);
    CHECK(MakeDockLayout(0, 0, 1400, 0).content.h() == 0.f);
  }
  CHECK(BarRigText(12, "Value Crunch", true) == "12 Value Crunch *" && BarRigText(0, "X", false) == "X" && BarRigText(3, "", false) == "3 (no rig)");
  CHECK(FormatOutDb(1.54) == "+1.5 dB" && FormatOutDb(-3.0) == "-3.0 dB" && FormatOutDb(0.0) == "0.0 dB" && FormatOutDb(0.04) == "0.0 dB");
  CHECK(DockModeFromName("overlay") == DockMode::Overlay && DockModeFromName("hidden") == DockMode::Hidden && DockModeFromName("docked") == DockMode::Docked);
  CHECK(DockModeFromName("junk") == DockMode::Docked && std::string(DockModeName(DockMode::Hidden)) == "hidden");
  CHECK(ZoomStepFromScale("auto") == 0 && ZoomStepFromScale("1.25") == 125 && ZoomStepFromScale("1.3") == 125 && ZoomStepFromScale("0.5") == 75 && ZoomStepFromScale("3") == 200);
  CHECK(ZoomScaleFor(125) == "1.25" && ZoomScaleFor(100) == "1" && ZoomScaleFor(75) == "0.75" && ZoomLabel(150) == "150 %" && ZoomLabel(0) == "Auto");

  if (g_fail == 0) std::printf("signal_chain_test: all passed\n");
  else std::printf("signal_chain_test: %d FAILED\n", g_fail);
  return g_fail ? 1 : 0;
}

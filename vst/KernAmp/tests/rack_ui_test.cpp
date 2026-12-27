// The approved interface changes of 2026-12-11 that run without firmware or iPlug2: the UNDO history (PanelModel::UndoHistory),
// A/B compare (PanelModel::SetCompare), the slots an effect may be dragged into (RackEngine::SlotAccepts) and the rig
// listing behind the library search (ListRigFiles). Type-in values and the drag itself need firmware data: rack_e2e / the Mac.
#include "panel/ClickMenus.h"
#include "panel/DropTargets.h"
#include "panel/Kipr.h"
#include "panel/PanelModel.h"
#include "panel/RackEngine.h"
#include "panel/RigLibrary.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

using namespace kernamp;
namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

static void ev(Bytes& t, const Bytes& p) { t.push_back(0); t.push_back(0xF0); t.push_back((uint8_t)p.size()); t.insert(t.end(), p.begin(), p.end()); }
static Bytes params(int id, std::initializer_list<int> vals) {
  Bytes p = {0x00, 0x20, 0x33, 0x02, 0x7F, 0x02, (uint8_t)(id >> 14), (uint8_t)((id >> 7) & 0x7F), (uint8_t)(id & 0x7F)};
  for (int v : vals) { p.push_back((uint8_t)(v >> 7)); p.push_back((uint8_t)(v & 0x7F)); }
  p.push_back(0xF7);
  return p;
}
static Bytes rigFile() {
  Bytes t;
  ev(t, params(1280, {5, 6, 7}));
  Bytes f = {'K', 'T', 'h', 'd', 0, 0, 0, 6, 0, 1, 0, 1, 0, 96, 'K', 'T', 'r', 'k'};
  const uint32_t L = (uint32_t)t.size();
  for (int s : {24, 16, 8, 0}) f.push_back((uint8_t)(L >> s));
  f.insert(f.end(), t.begin(), t.end());
  return f;
}

int main() {
  KiprRig rig;
  std::string err;
  CHECK(ParseKipr(rigFile(), rig, err));
  PanelModel pm;
  pm.SetRig(&rig);
  CHECK(pm.Value(1280) == 5 && pm.Value(1281) == 6);

  // ---- UNDO history: most recent first; a grouped step counts its changes; merged knob turns are one step
  pm.SetValue(1280, 9);
  std::this_thread::sleep_for(std::chrono::milliseconds(1600));   // the next change of 1280 is a new step
  pm.ApplyValues({{1281, 1}, {1282, 2}}, true);
  pm.SetValue(1280, 11);
  auto h = pm.UndoHistory(10);
  CHECK(h.size() == 3);
  CHECK(h.size() == 3 && h[0].nrpn == 1280 && h[0].before == 9 && h[0].after == 11 && h[0].changes == 1);
  CHECK(h.size() == 3 && h[1].nrpn == 1281 && h[1].changes == 2);
  CHECK(h.size() == 3 && h[2].nrpn == 1280 && h[2].before == 5 && h[2].after == 9);
  CHECK(pm.UndoHistory(2).size() == 2);
  // undoing two steps (what the history menu's second line does) leaves the first change
  pm.Undo(); pm.Undo();
  CHECK(pm.Value(1280) == 9 && pm.Value(1281) == 6 && pm.Value(1282) == 7);
  CHECK(pm.UndoHistory(10).size() == 1);

  // ---- A/B compare: the stored values play, the edits stay and come back; editing ends the compare
  pm.SetValue(1282, 3);
  (void)pm.TakePendingWrites();
  CHECK(pm.Edits().count(1280) && pm.Edits().at(1280) == 9 && pm.Edits().count(1282) && pm.Edits().at(1282) == 3);
  pm.SetCompare(true);
  CHECK(pm.Comparing() && pm.Value(1280) == 5 && pm.Value(1282) == 7 && pm.Edits().at(1280) == 9);
  CHECK(!pm.State().lcd.edited);
  auto w = pm.TakePendingWrites();
  CHECK(w.size() == 2);   // the two values that differ from the stored rig are sent to the DSP
  const size_t undoBefore = pm.UndoHistory(50).size();
  pm.SetCompare(false);
  CHECK(!pm.Comparing() && pm.Value(1280) == 9 && pm.Value(1282) == 3);
  CHECK(pm.UndoHistory(50).size() == undoBefore);   // comparing is no undo step
  pm.SetCompare(true);
  pm.SetValue(1281, 4);   // an edit while comparing: back to the edits first, then the edit
  CHECK(!pm.Comparing() && pm.Value(1280) == 9 && pm.Value(1282) == 3 && pm.Value(1281) == 4);
  pm.SetCompare(true);
  pm.Undo();              // an undo while comparing: the same
  CHECK(!pm.Comparing() && pm.Value(1281) == 6 && pm.Value(1280) == 9);
  pm.SetCompare(true);
  pm.ClearEdits();        // STORE while comparing stores the edits, not the compare state
  CHECK(!pm.Comparing() && pm.Value(1280) == 9 && pm.LoadedValue(1280) == 9 && pm.Edits().empty());
  pm.SetCompare(true);    // nothing edited: nothing to compare
  CHECK(!pm.Comparing());

  // ---- UNDO names a grouped step by its first change (a type change by the type, not by a default), as REDO does
  {
    PanelModel g;
    g.SetRig(&rig);
    g.ApplyValues({{1280, 1}, {1281, 2}, {1282, 3}}, true);
    CHECK(g.UndoNrpn() == 1280);
    g.Undo();
    CHECK(g.UndoNrpn() == -1 && g.RedoNrpn() == 1280);
  }

  // ---- A/B compare leaves a held parameter alone (the cabinet switch while an IR is the cabinet)
  {
    PanelModel g;
    g.SetRig(&rig);
    g.SetValue(1280, 9);
    g.SyncValue(1282, 0);   // switched off from outside the rig; stored as 7
    g.HoldInCompare(1282, true);
    (void)g.TakePendingWrites();
    g.SetCompare(true);
    CHECK(g.Comparing() && g.Value(1280) == 5 && g.Value(1282) == 0);
    for (const auto& nv : g.TakePendingWrites()) CHECK(nv.first != 1282);
    g.SetCompare(false);
    CHECK(g.Value(1280) == 9 && g.Value(1282) == 0);
    g.HoldInCompare(1282, false);
    g.SetCompare(true);
    CHECK(g.Value(1282) == 7);
  }

  // ---- slots an effect may be dragged into (the module-key menu's type ranges)
  CHECK(RackEngine::SlotAccepts(Module::StompA, 1) && RackEngine::SlotAccepts(Module::X, 150) && RackEngine::SlotAccepts(Module::Mod, 180));
  CHECK(RackEngine::SlotAccepts(Module::Delay, 150) && !RackEngine::SlotAccepts(Module::Delay, 1) && !RackEngine::SlotAccepts(Module::Delay, 180));
  CHECK(RackEngine::SlotAccepts(Module::Reverb, 180) && !RackEngine::SlotAccepts(Module::Reverb, 150));
  CHECK(RackEngine::SlotAccepts(Module::Delay, 0) && RackEngine::SlotAccepts(Module::Reverb, 0));   // an empty slot fits anywhere
  CHECK(!RackEngine::SlotAccepts(Module::Amp, 1) && !RackEngine::SlotAccepts(Module::Cab, 1));

  // ---- Round D (2026-12-11): the menu helpers the UI test driver uses (labels, nesting, exact-then-prefix lookup, actions)
  {
    int ran = 0;
    std::vector<MenuItem> items(3);
    items[0].label = "Open the page";
    items[0].action = [&] { ran = 1; };
    items[1].label = "Position";
    items[1].sub.resize(2);
    items[1].sub[0].label = "0 %";
    items[1].sub[0].action = [&] { ran = 2; };
    items[1].sub[1].label = "100 %";
    items[1].sub[1].checked = true;
    items[1].sub[1].action = [&] { ran = 3; };
    items[2].label = "Heading";   // no action: disabled
    items[2].separatorBefore = true;
    const MenuItem* a = FindMenuItem(items, "Open the page");
    CHECK(a && a->action);
    if (a) a->action();
    CHECK(ran == 1);
    const MenuItem* b = FindMenuItem(items, "100 %");   // inside the submenu
    CHECK(b && b->checked);
    if (b) b->action();
    CHECK(ran == 3);
    CHECK(FindMenuItem(items, "Open") != nullptr && FindMenuItem(items, "Open")->label == "Open the page");   // prefix
    CHECK(FindMenuItem(items, "nothing like this") == nullptr);
    const std::string txt = MenuToText(items);
    CHECK(txt.find("Open the page") != std::string::npos && txt.find("[x]") != std::string::npos && txt.find("(off)") != std::string::npos);
  }

  // ---- a module reset to the rig's values: one undo step, only what was edited in that module
  {
    PanelModel rm;
    rm.SetRig(&rig);
    rm.SetValue(1280, 40);
    CHECK(rm.Value(1280) == 40);
    // 1280 belongs to no module unit of the synthetic rig, so nothing is reset; the call must not change anything
    CHECK(!rm.ResetModuleToRig(Module::Amp));
    CHECK(rm.Value(1281) == 6);
  }

  // ---- ListRigFiles: rig files only, no hidden files, sorted by name
  const fs::path dir = fs::temp_directory_path() / ("rack_ui_test_" + std::to_string(std::rand()));
  fs::create_directories(dir / "sub");
  for (const char* n : {"b.kipr", "A.krig", ".hidden.kipr", "c.wav", "sub/d.kipr"}) std::ofstream(dir / n) << "x";
  const auto files = ListRigFiles(dir.string());
  CHECK(files.size() == 2 && fs::path(files[0]).filename() == "A.krig" && fs::path(files[1]).filename() == "b.kipr");
  fs::remove_all(dir);

  // ---- round D2 (2026-12-12): drop targets on the rack panel (panel/DropTargets.h). What each kind does where:
  CHECK(ActionFor(DropTarget::RigName, DropKind::Rig) == DropAction::LoadRig);
  CHECK(ActionFor(DropTarget::BrowseKnob, DropKind::Rig) == DropAction::LoadRig);
  CHECK(ActionFor(DropTarget::AmpKey, DropKind::Rig) == DropAction::UseAmp && ActionFor(DropTarget::ChainAmp, DropKind::Rig) == DropAction::UseAmp);
  CHECK(ActionFor(DropTarget::CabKey, DropKind::Rig) == DropAction::UseCab);
  CHECK(ActionFor(DropTarget::PerfSlot, DropKind::Rig) == DropAction::StoreSlot);
  CHECK(ActionFor(DropTarget::AmpKey, DropKind::Amp) == DropAction::UseAmp && ActionFor(DropTarget::CabKey, DropKind::Cab) == DropAction::UseCab);
  CHECK(ActionFor(DropTarget::CabKey, DropKind::Ir) == DropAction::LoadIrAsCab);
  CHECK(ActionFor(DropTarget::AmpKey, DropKind::Ir) == DropAction::LoadIrAsCab && ActionFor(DropTarget::ChainAmp, DropKind::Ir) == DropAction::LoadIrAsCab);   // owner 4:18 AM: the wrong spot
  // refused: a cabinet on AMP, an amp on CABINET, an amp / cabinet / IR on the rig name, BROWSE or a PERFORM slot, nothing anywhere
  CHECK(ActionFor(DropTarget::AmpKey, DropKind::Cab) == DropAction::None && ActionFor(DropTarget::CabKey, DropKind::Amp) == DropAction::None);
  for (DropKind k : {DropKind::Amp, DropKind::Cab, DropKind::Ir})
    for (DropTarget t : {DropTarget::RigName, DropTarget::BrowseKnob, DropTarget::PerfSlot}) CHECK(ActionFor(t, k) == DropAction::None);
  for (DropTarget t : {DropTarget::None, DropTarget::RigName, DropTarget::AmpKey, DropTarget::CabKey, DropTarget::PerfSlot}) CHECK(ActionFor(t, DropKind::None) == DropAction::None);
  {   // the hit test: a made-up geometry in the panel's design units
    DropGeometry g;
    g.rigName = {100, 100, 300, 130}; g.chainAmp = {200, 60, 260, 75}; g.ampKey = {400, 50, 440, 80}; g.cabKey = {500, 50, 540, 80};
    g.browseCx = 700; g.browseCy = 200; g.browseR = 25;
    for (int i = 0; i < 5; ++i) g.perfSlot[i] = {100.f + 80.f * i, 200, 170.f + 80.f * i, 245};
    // the LCD-dependent targets only exist while their page is showing
    CHECK(HitDropTarget(g, DropKind::Rig, 150, 115).target == DropTarget::None);
    CHECK(HitDropTarget(g, DropKind::Rig, 230, 65).target == DropTarget::None);
    CHECK(HitDropTarget(g, DropKind::Rig, 120, 220).target == DropTarget::None);
    g.rigNameOn = g.chainOn = true;
    CHECK(HitDropTarget(g, DropKind::Rig, 150, 115).target == DropTarget::RigName);
    CHECK(HitDropTarget(g, DropKind::Rig, 230, 65).target == DropTarget::ChainAmp);
    CHECK(HitDropTarget(g, DropKind::Ir, 150, 115).target == DropTarget::None);            // an IR on the rig name: nothing
    CHECK(HitDropTarget(g, DropKind::Ir, 230, 65).target == DropTarget::ChainAmp);         // on the amp box: the cabinet IR
    g.perfOn = true;
    for (int i = 0; i < 5; ++i) {
      const DropHit h = HitDropTarget(g, DropKind::Rig, 130.f + 80.f * i, 220);
      CHECK(h.target == DropTarget::PerfSlot && h.slot == i);
    }
    CHECK(HitDropTarget(g, DropKind::Amp, 130, 220).target == DropTarget::None);
    CHECK(HitDropTarget(g, DropKind::Rig, 700, 215).target == DropTarget::BrowseKnob);
    CHECK(HitDropTarget(g, DropKind::Rig, 700, 240).target == DropTarget::None);           // outside the knob's radius
    CHECK(HitDropTarget(g, DropKind::Rig, 420, 60).target == DropTarget::AmpKey && HitDropTarget(g, DropKind::Cab, 420, 60).target == DropTarget::None);
    CHECK(HitDropTarget(g, DropKind::Cab, 520, 60).target == DropTarget::CabKey && HitDropTarget(g, DropKind::Amp, 520, 60).target == DropTarget::None);
    CHECK(HitDropTarget(g, DropKind::Rig, 20, 20).target == DropTarget::None);             // anywhere else: nothing
    CHECK(HitDropTarget(g, DropKind::None, 420, 60).target == DropTarget::None);
  }

  std::printf(g_fail ? "rack_ui_test: %d FAILED\n" : "rack_ui_test: all passed\n", g_fail);
  return g_fail ? 1 : 0;
}

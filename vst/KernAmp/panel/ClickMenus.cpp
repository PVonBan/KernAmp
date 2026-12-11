// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 KernAmp contributors. GPLv3 or later (see LICENSE).
#include "ClickMenus.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace kernamp {

const MenuItem* FindMenuItem(const std::vector<MenuItem>& items, const std::string& label) {
  for (const auto& it : items) {
    if (it.label == label) return &it;
    if (const MenuItem* s = FindMenuItem(it.sub, label)) return s;
  }
  for (const auto& it : items) {
    if (!label.empty() && it.label.compare(0, label.size(), label) == 0) return &it;
    if (const MenuItem* s = FindMenuItem(it.sub, label)) return s;
  }
  return nullptr;
}

std::string MenuToText(const std::vector<MenuItem>& items, int depth) {
  std::string out;
  for (const auto& it : items) {
    if (it.separatorBefore) out += std::string((size_t)depth * 2, ' ') + "--\n";
    out += std::string((size_t)depth * 2, ' ') + (it.checked ? "[x] " : "") + it.label;
    if (it.sub.empty() && !it.action) out += " (off)";
    out += "\n";
    out += MenuToText(it.sub, depth + 1);
  }
  return out;
}

std::vector<MenuItem> BuildPagesMenu(RackEngine& e, RackButton b) {
  using B = RackButton;
  using M = Module;
  Module m = b == B::Input ? M::Input : b == B::Output ? M::Output : b == B::System ? M::System : M::Quick;
  std::vector<MenuItem> out;
  PanelModel& pm = e.Model();
  const auto labels = pm.PageLabels(m);
  const bool open = pm.OpenModule() == m;
  const char* name = m == M::Input ? "INPUT" : m == M::Output ? "OUTPUT" : m == M::System ? "SYSTEM" : "QUICK";
  MenuItem head;
  head.label = std::string(name) + (labels.empty() ? ": no pages" : ": pages");
  out.push_back(head);
  for (size_t p = 0; p < labels.size(); ++p) {
    MenuItem it;
    it.label = "Page " + std::to_string(p + 1) + ": " + labels[p];
    it.checked = open && pm.CurrentPage() == (int)p;
    const int page = (int)p;
    if (e.Mode() == 2) it.action = [&e, m, page] { e.Model().GoToPage(m, page); e.RequestRedraw(); };
    out.push_back(it);
  }
  if (open) {
    MenuItem close;
    close.label = "Close the page";
    close.separatorBefore = true;
    close.action = [&e] { e.Model().PressExit(); e.RequestRedraw(); };
    out.push_back(close);
  }
  if (m == M::Input || m == M::Output) {
    MenuItem reset;
    reset.label = "Reset the module to the rig's values";
    reset.separatorBefore = true;
    if (m == M::Input && pm.State().rigLoaded) reset.action = [&e, m] { e.Model().ResetModuleToRig(m); e.RequestRedraw(); };
    out.push_back(reset);
  }
  return out;
}

std::vector<MenuItem> BuildMorphMenu(RackEngine& e) {
  std::vector<MenuItem> out;
  const bool has = e.MorphHasTargets();
  MenuItem head;
  head.label = has ? "Morph" : "Morph: this rig has no morph values";
  out.push_back(head);
  if (!has) return out;
  const bool held = e.MorphMomentary();
  MenuItem key;
  key.label = held ? "Morph key (hold the pointer on the MORPH button)" : "Morph key: switch the morph sound on / off";
  if (!held) key.action = [&e] { e.MorphPress(true); e.MorphPress(false); };
  out.push_back(key);
  MenuItem pos;
  pos.label = "Position";
  pos.separatorBefore = true;
  const int cur = e.MorphPosition();
  for (int pct : {0, 25, 50, 75, 100}) {
    MenuItem p;
    p.label = std::to_string(pct) + " %" + (pct == 0 ? " (the rig's sound)" : pct == 100 ? " (the morph sound)" : "");
    const int v = pct == 100 ? 16383 : pct * 16384 / 100;
    p.checked = std::abs(cur - v) < 820;
    p.action = [&e, v] { e.MorphSet(v); };
    pos.sub.push_back(p);
  }
  out.push_back(pos);
  MenuItem mode;
  mode.label = "Key mode";
  MenuItem mh; mh.label = "Held: morph while the key is down"; mh.checked = held; mh.action = [&e] { e.SetMorphMomentary(true); };
  MenuItem mt; mt.label = "Toggle: each press switches"; mt.checked = !held; mt.action = [&e] { e.SetMorphMomentary(false); };
  mode.sub = {mh, mt};
  out.push_back(mode);
  char buf[96];
  std::snprintf(buf, sizeof buf, "Rise %.1f s, fall %.1f s (set in the rig)", e.MorphRiseSeconds(), e.MorphFallSeconds());
  MenuItem times;
  times.label = buf;
  times.separatorBefore = true;
  out.push_back(times);
  return out;
}

std::vector<MenuItem> BuildEffectButtonMenu(RackEngine& e, int index) {
  static const char* const kRoman[4] = {"I", "II", "III", "IIII"};
  std::vector<MenuItem> out;
  if (index < 0 || index > 3) return out;
  MenuItem press;
  press.label = std::string("Press effect button ") + kRoman[index];
  press.action = [&e, index] { e.EffectButton(index, true); e.EffectButton(index, false); };
  out.push_back(press);
  MenuItem what;
  what.label = "Does: " + e.EffectButtonSummary(index);
  out.push_back(what);
  const auto ts = e.EffectButtonTargets(index);
  const auto& list = e.EffectTargetList();
  bool first = true;
  for (const auto& t : ts) {
    MenuItem tm;
    tm.label = "Target " + std::to_string(t.slot) + ": " + t.name;
    tm.separatorBefore = first;
    first = false;
    MenuItem thru; thru.label = "Thru: follows the key"; thru.checked = t.modifier == 0;
    thru.action = [&e, index, slot = t.slot] { e.EffectButtonSetMode(index, slot, 0); };
    MenuItem tog; tog.label = "Toggle: each press inverts"; tog.checked = t.modifier != 0;
    tog.action = [&e, index, slot = t.slot] { e.EffectButtonSetMode(index, slot, 1); };
    MenuItem change; change.label = "Change target";
    for (size_t k = 1; k < list.size(); ++k) {
      MenuItem c; c.label = list[k].second; c.checked = list[k].first == t.nrpn;
      c.action = [&e, index, slot = t.slot, n = list[k].first] { e.EffectButtonSetTarget(index, slot, n); };
      change.sub.push_back(c);
    }
    MenuItem rem; rem.label = "Remove"; rem.separatorBefore = true;
    rem.action = [&e, index, slot = t.slot] { e.EffectButtonSetTarget(index, slot, 0); };
    tm.sub = {thru, tog, change, rem};
    out.push_back(tm);
  }
  const int freeSlot = e.EffectButtonFreeSlot(index);
  MenuItem add;
  add.label = "Add a target";
  add.separatorBefore = ts.empty();
  if (freeSlot > 0 && list.size() > 1) {
    for (size_t k = 1; k < list.size(); ++k) {
      MenuItem c; c.label = list[k].second;
      c.action = [&e, index, freeSlot, n = list[k].first] { e.EffectButtonSetTarget(index, freeSlot, n); };
      add.sub.push_back(c);
    }
  }
  out.push_back(add);
  if (!ts.empty()) {
    MenuItem clear;
    clear.label = "Clear all targets";
    clear.action = [&e, index, ts] { for (const auto& t : ts) e.EffectButtonSetTarget(index, t.slot, 0); };
    out.push_back(clear);
  }
  MenuItem page;
  page.label = "Assignment page on the LCD";
  page.separatorBefore = true;
  page.action = [&e, index] { e.OpenEffectButtonPage(index); };
  out.push_back(page);
  return out;
}

std::vector<MenuItem> BuildRigHistoryItems(RackEngine& e) {
  std::vector<MenuItem> out;
  const auto back = e.RigBackNames(8), fwd = e.RigForwardNames(8);
  MenuItem b;
  b.label = back.empty() ? "Back to the previous rig" : "Back to " + back[0];
  if (!back.empty()) b.action = [&e] { e.RigBack(1); };
  b.separatorBefore = true;
  out.push_back(b);
  MenuItem f;
  f.label = fwd.empty() ? "Forward to the next rig" : "Forward to " + fwd[0];
  if (!fwd.empty()) f.action = [&e] { e.RigForward(1); };
  out.push_back(f);
  if (back.size() + fwd.size() > 1) {
    MenuItem h;
    h.label = "Rig history";
    for (size_t i = fwd.size(); i > 0; --i) {   // the farthest forward first, so the list reads like a timeline
      MenuItem it; it.label = fwd[i - 1];
      it.action = [&e, n = (int)i] { e.RigForward(n); };
      h.sub.push_back(it);
    }
    MenuItem now; now.label = "(this rig)"; now.checked = true;
    h.sub.push_back(now);
    for (size_t i = 0; i < back.size(); ++i) {
      MenuItem it; it.label = back[i];
      it.action = [&e, n = (int)i + 1] { e.RigBack(n); };
      h.sub.push_back(it);
    }
    out.push_back(h);
  }
  return out;
}

}  // namespace kernamp

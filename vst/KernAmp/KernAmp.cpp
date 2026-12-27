// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Andre Zaiats (Zamphenom)
// Copyright (C) 2026 KernAmp contributors (modifications)
//
// This program is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 3 of the License, or (at your option) any later
// version.
//
// This program is distributed in the hope that it will be useful, but WITHOUT
// ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
// FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along with
// this program. If not, see <https://www.gnu.org/licenses/>.

#include "KernAmp.h"
#include "update/FirmwareImport.h"
#include "panel/MidiAssign.h"
#ifdef KERNAMP_RIGMANAGER_NET
#include "net/RmLink.h"   // Rig Manager over the network (not on Windows yet: BSD sockets)
#else
namespace kernamp { class RmLink {}; }
#endif

#include <fstream>

// generated from resources/fonts (CMakeLists.txt): the UI font, for when the resource lookup fails
extern const unsigned char* const kUiFontData;
extern const int kUiFontSize;
// Barlow Regular / SemiBold / Bold (round D3): the DCI family's UI typeface, used by the dock (CMakeLists.txt embeds them)
extern const unsigned char* const kBarlowData[3];
extern const int kBarlowSize[3];
#include "IPlug_include_in_plug_src.h"
#include "IControls.h"
#include "IVNumberBoxControl.h"
#include "IVSpectrumAnalyzerControl.h"


#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#endif

// ---- constants -------------------------------------------------------------

static constexpr double kDspSampleRate = 44100.0;   // fixed internal DSP rate
static constexpr double k24BitScale = 8388608.0;    // 2^23
// Frontend Output gain (kOutputGain) after the DSP: a leveling stage, NOT part of the emulation.
// It used to default to +26 dB, set when the engine's main output sat near -40 dBFS. Since the engine
// fixes of 2026-11-18 the main output is at its real level (RMS about -20..-30 dBFS, peaks about
// -7..-14 dBFS with a -12 dB DI), and the UI test driver measured the old default driving the plugin
// output to an RMS of +4.5 dBFS -- clipping. 0 dB now; the range allows +-24 dB of trim.
static constexpr double kDefaultOutputDb = 0.0;

// ---- parameter -> NRPN map --------------------------------------------------
// Indexed by EParams. These 8 NRPNs are the ones measured to move the processed amp path.
// Values are 14-bit (0..16383); kCabinet is a 0/1 toggle.
static const int kParamNRPN[kNumNrpnParams] = {
  1284, // kGain
  1283, // kAmpVol
  1286, // kDefinition
  1291, // kTube
  1414, // kTreble -- was 1413, which is Stack/Tonestack/Middle: measured 2026-11-18 (6505 #2,
        //   Guitar DI): 1413 moves 200 Hz-2.5 kHz by ~2.4 dB, 1414 moves 2.5-16 kHz by up to 11 dB
  1295, // kDirectMix
  513,  // kRigVol
  1538, // kCabinet: Stack/Cabinet/[EnableParam] (CabEnabled). 1536 is the cabinet Type, 1537 "Enabled" -- neither
        // changes the sound; 1538 does (2026-11-19: cab off = +18..+35 dB above 5 kHz on Crunch). Until then this
        // parameter sent 1536 and did nothing.
};

// Encode a single NRPN parameter change as on-wire SysEx (matches kwire.py enc_single,
// func 0x0B "WriteSingle", slot 0). 8 bytes.
static inline void EncSingle(uint8_t out[8], int id, int value)
{
  out[0] = 0xF4;
  out[1] = 0x0B;
  out[2] = 0x00;
  out[3] = (uint8_t)((id >> 7) & 0x7F);
  out[4] = (uint8_t)(id & 0x7F);
  out[5] = (uint8_t)((value >> 7) & 0x7F);
  out[6] = (uint8_t)(value & 0x7F);
  out[7] = 0xF7;
}

// ---- helpers ---------------------------------------------------------------

// Test driver input (KERNAMP_TESTINPUT): a mono 16/24-bit PCM WAV as floats; empty on any problem.
static std::vector<float> LoadMonoWav(const char* path)
{
  std::vector<float> out;
  std::ifstream f(path, std::ios::binary);
  std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  if (b.size() < 44 || memcmp(b.data(), "RIFF", 4) != 0) return out;
  size_t i = 12;
  int ch = 1, bits = 16;
  while (i + 8 <= b.size())
  {
    const uint32_t n = b[i + 4] | (b[i + 5] << 8) | (b[i + 6] << 16) | ((uint32_t)b[i + 7] << 24);
    if (!memcmp(&b[i], "fmt ", 4) && i + 24 <= b.size()) { ch = b[i + 10]; bits = b[i + 22]; }
    if (!memcmp(&b[i], "data", 4))
    {
      const size_t step = (size_t)ch * (bits / 8), end = std::min(b.size(), i + 8 + (size_t)n);
      for (size_t k = i + 8; k + step <= end; k += step)
      {
        if (bits == 24) { int32_t v = (b[k] | (b[k + 1] << 8) | (b[k + 2] << 16)); if (v & 0x800000) v -= 0x1000000; out.push_back(v / 8388608.f); }
        else if (bits == 16) out.push_back((int16_t)(b[k] | (b[k + 1] << 8)) / 32768.f);
      }
      break;
    }
    i += 8 + n + (n & 1);
  }
  return out;
}


static inline int32_t ToDsp24(double x) { return kernamp::ToDsp24(x, k24BitScale); }   // Dsp24.h: NaN = 0

static inline sample FromDsp24(int32_t v, double gain)
{
  return (sample)((double)v / k24BitScale * gain);
}


// ---- construction ----------------------------------------------------------

KernAmp::KernAmp(const InstanceInfo& info)
: Plugin(info, MakeConfig(kNumParams, kNumPresets))
{
  // NOTE: nothing heavy here -- no DSP, no threads, never throws (scanner safety).
  kernamp::LoadConfig(mConfig);   // best-effort; leaves mConfig empty if no file yet
  // starred rigs live in config.json (the rig files' own "Favourite" text is an owner name, see RackEngine::rigInfo)
  mRack.SetFavourites(mConfig.favouriteRigs,
    [this](const std::string& favs) { mConfig.favouriteRigs = favs; kernamp::SaveConfig(mConfig); });
  mConfigLoadedOnce = true;
  mIrBuf.resize(8192);
  mIrBuf2.resize(8192);   // the IR stage's scratch: sized here so the audio thread rarely has to grow it (ApplyIr)

  // Parameters (host automation + MIDI map come for free). Continuous ones display as 0..100 %
  // and map to the NRPN 14-bit range; Cabinet is a bypass toggle. Defaults are neutral -- they are
  // NOT pushed to the engine until the user moves the control (see SyncChangedParams).
  GetParam(kGain)->InitDouble("Gain", 50., 0., 100., 0.1, "%");
  GetParam(kAmpVol)->InitDouble("Amp Volume", 50., 0., 100., 0.1, "%");
  GetParam(kDefinition)->InitDouble("Definition", 50., 0., 100., 0.1, "%");
  GetParam(kTube)->InitDouble("Tube Shape", 50., 0., 100., 0.1, "%");
  GetParam(kTreble)->InitDouble("Treble", 50., 0., 100., 0.1, "%");
  GetParam(kDirectMix)->InitDouble("Direct Mix", 50., 0., 100., 0.1, "%");
  GetParam(kRigVol)->InitDouble("Rig Volume", 100., 0., 100., 0.1, "%");
  GetParam(kCabinet)->InitBool("Cabinet", false);
  GetParam(kOutputGain)->InitGain("Output", kDefaultOutputDb, -24., 24., 0.1);  // frontend trim
  // On: the rig tempo follows the host's tempo (what tempo synced delays / modulation use), and TAP only
  // moves the beat. Off: the rig's own tempo and TAP, as before. Not a rig parameter.
  GetParam(kTempoSync)->InitBool("Tempo Sync", true);
  // Live mode (2026-11-19): saved with the project, not automatable (switching it re-warms the engine)
  GetParam(kLiveMode)->InitBool("Live Mode", false, "", IParam::kFlagCannotAutomate);
  // DSP thread (2026-12-11, round C): this instance's DSP on its own thread, one buffer of added latency (reported);
  // saved with the project, off by default (DspPipeline.h)
  GetParam(kDspThread)->InitBool("DSP Thread", false, "", IParam::kFlagCannotAutomate);
  // Bypass (round D3, 2026-12-12): the bar's Bypass plays the dry input (crossfaded over about 5 ms); the DSP keeps running
  GetParam(kBypass)->InitBool("Bypass", false);
  mBypassDry.assign(16384, (sample)0);

  for (int p = 0; p < kNumNrpnParams; ++p) { mLastSent[p] = -1; mRigValue[p].store(-1); }

  // Panel data + rig (cheap file parsing, never throws by design; no threads, no engine -- the engine
  // is claimed and warmed by the first audio block).
  {
    kernamp::RackSettings rs;
    rs.segDir = mConfig.segDir;
    rs.fwDir = mConfig.fwDir;
  rs.model = mConfig.model;
    rs.model = mConfig.model;
    rs.realDspClock = mConfig.dspClock == "real";
    rs.rigPath = mConfig.rigStream;
    mRack.SetPedalLinks(mConfig.pedalLinks);   // SYSTEM > pedal links, a device setting (config.json)
    mRack.Configure(rs);
    SeedParamsFromModel(false);
  }
  mRack.onSent = [this](int n, int v) {   // audio thread; feeds the test driver's dumps
    mNrpnSent.fetch_add(1, std::memory_order_relaxed);
    mLastNrpn.store(n, std::memory_order_relaxed);
    mLastNrpnValue.store(v, std::memory_order_relaxed);
  };
  if (const char* t = getenv("KERNAMP_UITEST"))
  {
    std::ifstream f(t);
    for (std::string line; std::getline(f, line);) if (!line.empty() && line[0] != '#') mUiTest.push_back(line);
    const std::string sp = t;
    mUiTestDir = sp.substr(0, sp.find_last_of('/') + 1);
    mUiTestNext = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  }
  if (const char* w = getenv("KERNAMP_TESTINPUT"))
    mTestInput = LoadMonoWav(w);

#if IPLUG_EDITOR
  mMakeGraphicsFunc = [&]() {
    return MakeGraphics(*this, PLUG_WIDTH, (int)DesignHeight(), PLUG_FPS, UiScale());
  };

  mLayoutFunc = [&](IGraphics* pGraphics) {
    pGraphics->AttachCornerResizer(EUIResizerMode::Scale, false);
    pGraphics->SetScaleConstraints(0.4f, 2.0f);
    pGraphics->AttachPanelBackground(IColor(255, 12, 12, 13));
    // the panel's UI font: from the plug-in's resources, else the copy compiled into the binary
    if (!pGraphics->LoadFont("Roboto-Regular", ROBOTO_FN))
      pGraphics->LoadFont("Roboto-Regular", const_cast<unsigned char*>(kUiFontData), kUiFontSize);
    {
      static const char* const kBarlowNames[3] = {"Barlow-Regular", "Barlow-SemiBold", "Barlow-Bold"};
      for (int i = 0; i < 3; ++i) pGraphics->LoadFont(kBarlowNames[i], const_cast<unsigned char*>(kBarlowData[i]), kBarlowSize[i]);
    }
    const IRECT b = pGraphics->GetBounds();
    // the rack and its bottom bar are laid out in PLUG_WIDTH x PLUG_HEIGHT; the docked library (round D2) lies below that
    const IRECT rackB(b.L, b.T, b.R, b.T + (float)PLUG_HEIGHT);

    // The rack front panel: LEDs and LCD follow the panel model, which reads the user's own
    // firmware resources (fwDir) and rig -- see panel/PanelModel.h.
    pGraphics->AttachControl(new kernamp::RackPanel(rackB.GetFromTop(kernamp::RackPanel::kH), this), kCtrlPanel);
    // the version label, top left of the panel (design units: the panel's corner is free there); click: version menu / check for updates
    pGraphics->AttachControl(new kernamp::VersionLabel(IRECT(b.L + 14.f, b.T + 8.f, b.L + 214.f, b.T + 28.f), PLUG_VERSION_STR,
      [this] { return mUpdate ? mUpdate->Status() : kernamp::UpdateStatus(); },
      [this](float x, float y) { ShowVersionMenu(x, y); }), kCtrlVersion);

    // Bottom bar: BYOF/BYOR paths, status, and the NRPN debug sender.
    const IRECT bar = rackB.GetFromBottom(rackB.H() - kernamp::RackPanel::kH).GetPadded(-6.f);
    const IVStyle kStyle = DEFAULT_STYLE
      .WithColor(kBG, IColor(255, 34, 36, 40))
      .WithColor(kFG, IColor(255, 60, 64, 72))
      .WithColor(kPR, IColor(255, 255, 165, 0))
      .WithColor(kFR, IColor(255, 80, 84, 94))
      .WithColor(kHL, IColor(60, 255, 255, 255))
      .WithLabelText(IText(12.f, COLOR_WHITE))
      .WithValueText(IText(12.f, COLOR_WHITE))
      .WithDrawShadows(false)
      .WithShowLabel(false);
    auto cell = [&](float l, float w) { return IRECT(bar.L + l, bar.T, bar.L + l + w, bar.B); };
    // Every button returns to its idle look after the click: IVButtonControl shows "pressed" from mouse-down
    // until its click animation ends, and an action of our own starts no animation -- so (until
    // 2026-11-19) the buttons stayed orange. The splash animation ends the press.
    auto click = [](std::function<void()> f) { return [f](IControl* c) { SplashClickActionFunc(c); f(); }; };
    pGraphics->AttachControl(new IVButtonControl(cell(0, 130), click([this] { OnLoadUiDataClicked(); }),
      "Import kaos.bin...", kStyle.WithShowLabel(true), true), kCtrlLoadUi);
    // the DSP segment folder: set by the import; this picks another one (e.g. when the import could not take them)
    pGraphics->AttachControl(new IVButtonControl(cell(136, 100), click([this] { OnChooseSegmentsClicked(); }),
      "Segments...", kStyle.WithShowLabel(true), true), kCtrlSegmentsBtn);
    float x = 242.f;
    pGraphics->AttachControl(new IVButtonControl(cell(x, 90), click([this] { OnLoadRigClicked(); }),
      "Rig...", kStyle.WithShowLabel(true), true), kCtrlLoadRig);
    x += 96.f;
    pGraphics->AttachControl(new IVButtonControl(cell(x, 110), click([this] { ToggleRigManager(); }),
      "Rig Manager", kStyle.WithShowLabel(true), true), kCtrlRigMgrBtn);
    x += 116.f;
    pGraphics->AttachControl(new IVButtonControl(cell(x, 90), click([this] { ToggleDspInfo(); }),
      "DSP Info", kStyle.WithShowLabel(true), true), kCtrlDspInfoBtn);
    x += 96.f;
    // (the Size... button went in round D3: the zoom menu is in the dock's bar)
    // Live mode (2026-11-19): the "Live Mode" parameter
    pGraphics->AttachControl(new IVButtonControl(cell(x, 90), click([this] { ToggleLiveMode(); }),
      "Live: Off", kStyle.WithShowLabel(true), true), kCtrlLiveBtn);
    x += 96.f;
    float statusL = x;
#ifdef KERNAMP_RIGMANAGER_NET
    // Rig Manager network device: off until turned on here (per instance, not saved; 2026-11-19)
    pGraphics->AttachControl(new IVButtonControl(cell(x, 120), click([this] { ToggleRmLink(); }),
      "RM Link: Off", kStyle.WithShowLabel(true), true), kCtrlRmLinkBtn);
    statusL = x + 128.f;
#endif
    // effect buttons I-IIII (2026-11-21): the Remote / Stage keys the rack panel lacks (panel/EffectButtonsView.h)
    pGraphics->AttachControl(new kernamp::EffectButtonsView(cell(statusL, 184), mRack, [this] { FlushPanelWrites(); RedrawPanel(); },
                                                            [this](int i, float x, float y) { ShowEffectButtonMenu(i, x, y); }),
                             kCtrlFxButtons);
    statusL += 192.f;
    // the Morph key (Round D, 2026-12-11): CC 80 / CC 11 from the mouse; right-click = the Morph menu
    pGraphics->AttachControl(new kernamp::MorphView(cell(statusL, 76), mRack, [this] { FlushPanelWrites(); RedrawPanel(); },
                                                    [this](float x, float y) { ShowMorphMenu(x, y); }),
                             kCtrlMorph);
    statusL += 84.f;
    pGraphics->AttachControl(new kernamp::StatusBarView(cell(statusL, bar.W() - statusL), "not configured",
      IText(13.f, IColor(255, 200, 204, 210), nullptr, EAlign::Near), [this](float x, float y) { ShowStatusMenu(x, y); }), kCtrlStatus);
    // hover tooltips (Round D, 2026-12-11): the bottom bar's buttons through iPlug2's own tooltips, the rack panel draws its own
    pGraphics->EnableTooltips(true);
    pGraphics->EnableMouseOver(true);
    if (auto* c = pGraphics->GetControlWithTag(kCtrlLoadUi)) c->SetTooltip("Import kaos.bin: unpack your own Profiler update file (panel pages, parameters, DSP segments, factory rigs)");
    if (auto* c = pGraphics->GetControlWithTag(kCtrlSegmentsBtn)) c->SetTooltip("Segments: choose the folder with your DSP segment files");
    if (auto* c = pGraphics->GetControlWithTag(kCtrlLoadRig)) c->SetTooltip("Rig: open a rig file (.kipr / .krig) from anywhere");
    if (auto* c = pGraphics->GetControlWithTag(kCtrlRigMgrBtn)) c->SetTooltip("Rig Manager: the library of rigs (folders on the left, rigs on the right) and impulse responses");
    if (auto* c = pGraphics->GetControlWithTag(kCtrlDspInfoBtn)) c->SetTooltip("DSP Info: firmware, program, engine state and registers");
    if (auto* c = pGraphics->GetControlWithTag(kCtrlLiveBtn)) c->SetTooltip("Live mode: play the output 64 frames earlier (latency 129 instead of 193 frames)");
#ifdef KERNAMP_RIGMANAGER_NET
    if (auto* c = pGraphics->GetControlWithTag(kCtrlRmLinkBtn)) c->SetTooltip("RM Link: act as a Kemper device for the Rig Manager program on this network (this instance only)");
#endif

    // Rig manager: the rig folder as a list over the rack panel (Rig Manager button toggles it)
    mLibPrev = mConfig.libraryView == "overlay" ? "overlay" : "docked";
    auto* rigMgr = new kernamp::RigManagerView(rackB.GetFromTop(kernamp::RackPanel::kH), mRack, [this]() { RedrawPanel(); },
      [this]() { return mConfig.rigLocations; },
      [this](const std::string& locs) { mConfig.rigLocations = locs; kernamp::SaveConfig(mConfig); });
    {
      kernamp::LibraryHost host;
      host.getIrLocations = [this]() { return mConfig.irLocations; };
      host.setIrLocations = [this](const std::string& v) { mConfig.irLocations = v; kernamp::SaveConfig(mConfig); };
      host.activeIr = [this]() { return ActiveIr(); };
      host.loadIr = [this](const std::string& path) { return SetIr(path); };
      host.auditionIr = [this](const std::string& path) { return AuditionIr(path); };
      host.stopAudition = [this]() { StopIrAudition(); };
      host.auditioning = [this]() { return mIrAudition; };
      host.getColumns = [this]() { return mConfig.libraryColumns; };
      host.setColumns = [this](const std::string& v) { mConfig.libraryColumns = v; kernamp::SaveConfig(mConfig); };
      // round D2: drags out of the library onto the rack panel, and the close button / Esc (docked: hides the library)
      auto panelOf = [this]() -> kernamp::RackPanel* {
        IGraphics* gr = GetUI();
        return gr ? dynamic_cast<kernamp::RackPanel*>(gr->GetControlWithTag(kCtrlPanel)) : nullptr;
      };
      host.dropBegin = [panelOf](kernamp::DropKind k) { if (auto* pn = panelOf()) pn->DropBegin(k); };
      host.dropMove = [panelOf](float px, float py) { if (auto* pn = panelOf()) pn->DropMove(px, py); };
      host.dropCancel = [panelOf]() { if (auto* pn = panelOf()) pn->DropCancel(); };
      host.dropEnd = [this, panelOf](float px, float py, kernamp::DropKind k, const std::string& path) -> std::string {
        auto* pn = panelOf();
        if (!pn) return std::string();
        const kernamp::DropHit hit = pn->DropEnd(px, py);
        return hit.target == kernamp::DropTarget::None ? std::string() : DropOnRack(hit, k, path);
      };
      host.requestHide = [this]() { SetLibraryView("hidden"); };
      rigMgr->SetHost(std::move(host));
    }
    pGraphics->AttachControl(rigMgr, kCtrlRigMgr);
    rigMgr->Hide(true);   // ApplyLibraryView below shows it docked (the default) or leaves it for the button (overlay / hidden)
    mDockTab = mConfig.dockTab == "chain" ? 1 : 0;
    // round D3: the Signal Chain tab (same place as the library) and the dock's header below the rack
    {
      kernamp::ChainHooks ch;
      ch.parts = [rigMgr](bool amp) { return rigMgr->PartCatalog(amp); };
      ch.rigLocations = [this]() { return mConfig.rigLocations; };
      ch.flush = [this]() { FlushPanelWrites(); };
      ch.note = [this](const std::string& t) { mRack.ShowKnobValue("Chain", t); };
      ch.menu = [this](const std::vector<kernamp::MenuItem>& m, float x, float y) { ShowActionMenu(m, x, y); };
      ch.activeIr = [this]() { return ActiveIr(); };
      ch.setIr = [this](const std::string& p) { return SetIr(p); };
      ch.touched = [this](const std::string& l, const std::string& v) { mRack.ShowKnobValue(l, v); };
      ch.selected = [this](int slot) { mChainSel = slot; };
      auto* chain = new kernamp::SignalChainView(IRECT(0.f, (float)PLUG_HEIGHT + kDockHeaderH, (float)PLUG_WIDTH, (float)PLUG_HEIGHT + kDockHeaderH + kLibraryDockH),
                                                 mRack, std::move(ch));
      pGraphics->AttachControl(chain, kCtrlChain);
      chain->Hide(true);
      chain->Select(mChainSel);
      kernamp::BarHooks bh;
      bh.state = [this]() { return MakeBarState(); };
      bh.click = [this](kernamp::BarItem it, float x, float y) { BarClicked(it, x, y); };
      bh.setOut = [this](double db) {
        GetParam(kOutputGain)->Set(db);
        SendParameterValueFromUI(kOutputGain, GetParam(kOutputGain)->GetNormalized());
        mRack.ShowKnobValue("Output", kernamp::FormatOutDb(db));
      };
      bh.resetOut = [this]() {
        GetParam(kOutputGain)->Set(kDefaultOutputDb);
        SendParameterValueFromUI(kOutputGain, GetParam(kOutputGain)->GetNormalized());
        mRack.ShowKnobValue("Output", kernamp::FormatOutDb(kDefaultOutputDb));
      };
      bh.setTab = [this](kernamp::DockTab t) {
        const int tab = t == kernamp::DockTab::SignalChain ? 1 : 0;
        if (mConfig.libraryView == "overlay" && mOverlayOpen && mDockTab == tab) { mOverlayOpen = false; ApplyLibraryView(); }
        else SetDockTab(tab);
      };
      bh.setMode = [this](kernamp::DockMode m) { SetLibraryView(kernamp::DockModeName(m)); };
      pGraphics->AttachControl(new kernamp::DockBarView(IRECT(0.f, (float)PLUG_HEIGHT, (float)PLUG_WIDTH, (float)PLUG_HEIGHT + kDockHeaderH), std::move(bh)),
                               kCtrlDockBar);
    }
    // DSP info: firmware / program / engine / registers, over the panel (DSP Info button)
    auto* dspInfo = new kernamp::DspInfoView(b.GetFromTop(kernamp::RackPanel::kH), mRack,
      [this](const std::string& model) {   // switch MK1 / MK2, or the DSP clock ("clock:real" / "clock:emulator"): stored, re-warmed
        if (model.rfind("clock:", 0) == 0) mConfig.dspClock = model.substr(6);
        else mConfig.model = model;
        kernamp::SaveConfig(mConfig);
        RequestRewarm();
      },
      [this]() { RedrawPanel(); });
    pGraphics->AttachControl(dspInfo, kCtrlDspInfo);
    dspInfo->Hide(true);

    UpdateStatusText();
    UpdateRmLinkButton();
    UpdateLiveButton();
    ApplyLibraryView();
  };
#endif
}

// "RM Link": this instance becomes the Rig Manager network device (net/RmLink.h). Off by default
// (owner, 2026-11-19): several instances must not all announce themselves, and Rig Manager writes an
// autobackup of the device every time one connects. Turning it on here turns it off in the instance
// that had it (one device per process).
void KernAmp::ToggleRmLink()
{
#ifdef KERNAMP_RIGMANAGER_NET
  if (!mRmLink) mRmLink = std::make_unique<kernamp::RmLink>(this);
  mRmLink->SetEnabled(!mRmLink->Enabled());
  UpdateRmLinkButton();
  UpdateStatusText();
#endif
}

void KernAmp::UpdateRmLinkButton()
{
#ifdef KERNAMP_RIGMANAGER_NET
  IGraphics* g = GetUI();
  auto* b = g ? dynamic_cast<IVButtonControl*>(g->GetControlWithTag(kCtrlRmLinkBtn)) : nullptr;
  if (!b) return;
  const bool on = mRmLink && mRmLink->Enabled();
  const char* want = on ? "RM Link: On" : "RM Link: Off";
  if (strcmp(b->GetLabelStr(), want) != 0)
  {
    b->SetLabelStr(want);
    b->SetColor(kFG, on ? IColor(255, 40, 110, 66) : IColor(255, 60, 64, 72));   // kFG = the face (kBG is hidden)
    b->SetDirty(false);
  }
#endif
}

void KernAmp::ToggleDspInfo()
{
  IGraphics* g = GetUI();
  if (!g) return;
  auto* v = dynamic_cast<kernamp::DspInfoView*>(g->GetControlWithTag(kCtrlDspInfo));
  if (!v) return;
  if (mConfig.libraryView == "overlay" && v->IsHidden())   // an overlay (library / Signal Chain) and the DSP info share the place over the panel
  { mOverlayOpen = false; ApplyLibraryView(); }
  if (v->IsHidden()) v->Open();
  else { StopIrAudition(); v->Hide(true); }
  RedrawPanel();
}

void KernAmp::ToggleRigManager()
{
  IGraphics* g = GetUI();
  if (!g) return;
  auto* v = dynamic_cast<kernamp::RigManagerView*>(g->GetControlWithTag(kCtrlRigMgr));
  if (!v) return;
  // the Library button of the bar (and the old Rig Manager button): the library tab. Docked: it hides the dock when the library is
  // what shows (round D2), else brings the library tab up; hidden: back to the mode it was in; overlay: opens / closes the content.
  if (mConfig.libraryView == "hidden") { mDockTab = 0; mConfig.dockTab = "library"; SetLibraryView(mLibPrev); }
  else if (mConfig.libraryView == "docked") { if (mDockTab == 0) SetLibraryView("hidden"); else SetDockTab(0); }
  else {
    if (mDockTab == 0 && mOverlayOpen) mOverlayOpen = false;
    else { mDockTab = 0; mConfig.dockTab = "library"; mOverlayOpen = true; }
    ApplyLibraryView();
  }
  RedrawPanel();
}

// "Choose ... from Rig Manager...": the library is shown (never hidden by this)
void KernAmp::ShowLibrary()
{
  IGraphics* g = GetUI();
  if (!g) return;
  auto* v = dynamic_cast<kernamp::RigManagerView*>(g->GetControlWithTag(kCtrlRigMgr));
  if (v && (v->IsHidden() || mDockTab != 0)) { if (mDockTab != 0 && !v->IsHidden()) return; if (mConfig.libraryView == "docked") SetDockTab(0); else ToggleRigManager(); }
}

float KernAmp::DesignHeight() const
{
  // round D3: the dock's header (bar + tab row) is always below the rack; its content (library / Signal Chain) only when docked
  return (float)PLUG_HEIGHT + kDockHeaderH + (mConfig.libraryView == "docked" ? kLibraryDockH : 0.f);
}

// Round D2: where the library is in the window. docked: below the rack and its bottom bar, always shown, the window grows by
// kLibraryDockH; overlay: over the rack panel, shown by the Rig Manager button; hidden: not shown. The rack keeps its place, look
// and scale in all three (the layout width decides the scale, as before).
void KernAmp::SetLibraryView(const std::string& mode)
{
  if (mode != "docked" && mode != "overlay" && mode != "hidden") return;
  if (mode != "hidden") mLibPrev = mode;
  if (mConfig.libraryView == mode) { ApplyLibraryView(); return; }
  mConfig.libraryView = mode;
  mOverlayOpen = false;
  kernamp::SaveConfig(mConfig);
  ApplyLibraryView();
}

void KernAmp::ApplyLibraryView()
{
  IGraphics* g = GetUI();
  if (!g) return;
  auto* v = dynamic_cast<kernamp::RigManagerView*>(g->GetControlWithTag(kCtrlRigMgr));
  auto* ch = dynamic_cast<kernamp::SignalChainView*>(g->GetControlWithTag(kCtrlChain));
  if (!v) return;
  const std::string& mode = mConfig.libraryView;
  // the content: docked, below the header; overlay, over the rack panel (shown by a tab); hidden: only the header is left
  const IRECT place = mode == "docked" ? IRECT(0.f, (float)PLUG_HEIGHT + kDockHeaderH, (float)PLUG_WIDTH, (float)PLUG_HEIGHT + kDockHeaderH + kLibraryDockH)
                                       : IRECT(0.f, 0.f, (float)PLUG_WIDTH, kernamp::RackPanel::kH);
  v->SetTargetAndDrawRECTs(place);
  if (ch) ch->SetTargetAndDrawRECTs(place);
  const bool open = mode == "docked" || (mode == "overlay" && mOverlayOpen);
  if (mode == "overlay" && mOverlayOpen)
    if (auto* di = g->GetControlWithTag(kCtrlDspInfo)) di->Hide(true);   // the DSP info and an overlay share the place
  if (!(open && mDockTab == 0)) { if (!v->IsHidden()) { StopIrAudition(); v->Hide(true); } }
  else if (v->IsHidden()) v->Open();
  else v->SetDirty(false);
  if (ch) {
    if (open && mDockTab == 1) { if (ch->IsHidden()) { ch->Hide(false); ch->Refresh(); } ch->SetDirty(false); }
    else if (!ch->IsHidden()) ch->Hide(true);
  }
  // the window: PLUG_HEIGHT, the header, and the content while docked, at the scale it has
  const float scale = g->GetDrawScale();
  if (mAppliedDesignH != (int)DesignHeight())
  {
    mAppliedDesignH = (int)DesignHeight();
    g->Resize(PLUG_WIDTH, mAppliedDesignH, scale);
    if (IControl* bg = g->GetControl(0)) bg->SetTargetAndDrawRECTs(g->GetBounds());   // the panel background follows the new height
  }
  RedrawPanel();
}

// Round D3: the dock's tab. In "hidden" mode the dock comes back in the mode it had; in overlay the tab opens its content.
void KernAmp::SetDockTab(int tab)
{
  mDockTab = tab == 1 ? 1 : 0;
  mConfig.dockTab = mDockTab == 1 ? "chain" : "library";
  kernamp::SaveConfig(mConfig);
  if (mConfig.libraryView == "hidden") { SetLibraryView(mLibPrev); return; }
  if (mConfig.libraryView == "overlay") mOverlayOpen = true;
  ApplyLibraryView();
}

void KernAmp::ToggleFold()
{
  if (mConfig.libraryView == "hidden") SetLibraryView(mLibPrev);
  else SetLibraryView("hidden");
}

static kernamp::Module ModuleOfButton(kernamp::RackButton b, bool& ok)
{
  using B = kernamp::RackButton;
  using M = kernamp::Module;
  ok = true;
  switch (b)
  {
    case B::StompA: return M::StompA; case B::StompB: return M::StompB; case B::StompC: return M::StompC; case B::StompD: return M::StompD;
    case B::X: return M::X; case B::Mod: return M::Mod; case B::Delay: return M::Delay; case B::Reverb: return M::Reverb;
    case B::Amp: return M::Amp; case B::Eq: return M::Eq; case B::Cab: return M::Cab;
    default: ok = false; return M::Input;
  }
}

// A rack stomp key / "Edit...": the slot is selected in the Signal Chain tab. `show`: also bring the tab up (Edit...).
void KernAmp::OpenChainSlot(kernamp::Module m)
{
  IGraphics* g = GetUI();
  auto* ch = g ? dynamic_cast<kernamp::SignalChainView*>(g->GetControlWithTag(kCtrlChain)) : nullptr;
  if (!ch) return;
  const int slot = kernamp::ChainIndexOf(m);
  if (slot < 0) return;
  ch->Select(slot);
  SetDockTab(1);
}

kernamp::BarState KernAmp::MakeBarState()
{
  kernamp::BarState b;
  const std::string& path = mRack.Settings().rigPath;
  std::string name = mRack.Info(path).name;
  if (name.empty() && !path.empty()) { const size_t sep = path.find_last_of("/\\"); name = sep == std::string::npos ? path : path.substr(sep + 1); }
  if (!mRack.HaveRig()) name = "(no rig)";
  b.rigName = name;
  if (path != mBarRigPath)
  {
    mBarRigPath = path;
    mBarRigNum = 0;
    const auto list = mRack.BrowseList();
    const auto it = std::find(list.begin(), list.end(), path);
    if (it != list.end()) mBarRigNum = (int)(it - list.begin()) + 1;
  }
  b.rigNumber = mBarRigNum;
  b.edited = !mRack.Model().Edits().empty();
  b.favourite = kernamp::RackEngine::IsFilePath(path) && mRack.IsFavourite(path);
  b.canUndo = mRack.Model().CanUndo();
  b.canRedo = mRack.Model().CanRedo();
  b.canCompare = mRack.CanCompare();
  b.comparing = mRack.Comparing();
  b.canSave = mRack.CanStore() || mRack.CanStoreSlot();
  b.readout = mRack.LastKnob();
  b.outDb = GetParam(kOutputGain)->Value();
  b.bypassed = GetParam(kBypass)->Bool();
  b.zoomStep = kernamp::ZoomStepFromScale(mConfig.uiScale);
  b.mode = kernamp::DockModeFromName(mConfig.libraryView);
  b.tab = mDockTab == 1 ? kernamp::DockTab::SignalChain : kernamp::DockTab::Library;
  return b;
}

void KernAmp::BarClicked(kernamp::BarItem it, float x, float y)
{
  using BI = kernamp::BarItem;
  using B = kernamp::RackButton;
  switch (it)
  {
    case BI::Fold: ToggleFold(); break;
    case BI::Undo: mRack.HandleButton(B::Undo); FlushPanelWrites(); break;
    case BI::Redo: mRack.HandleButton(B::Redo); FlushPanelWrites(); break;
    case BI::Prev: mRack.StepRig(-1); break;
    case BI::Next: mRack.StepRig(1); break;
    case BI::RigName: RigNameClicked(x, y); break;
    case BI::Favourite: if (kernamp::RackEngine::IsFilePath(mRack.Settings().rigPath)) mRack.ToggleFavourite(mRack.Settings().rigPath); break;
    case BI::Library: ToggleRigManager(); break;
    case BI::Compare: if (mRack.CanCompare()) mRack.ToggleCompare(); break;
    case BI::Readout: break;
    case BI::Out: break;
    case BI::Save: MenuRequested(kernamp::RackMenu::Store, 0, x, y); break;
    case BI::Menu: ShowStatusMenu(x, y); break;
    case BI::Zoom: ShowZoomMenu(x, y); break;
    case BI::Bypass:
    {
      const double v = GetParam(kBypass)->Bool() ? 0.0 : 1.0;
      GetParam(kBypass)->Set(v);
      SendParameterValueFromUI(kBypass, v);
      mRack.ShowKnobValue("Bypass", v > 0.5 ? "On" : "Off");
      break;
    }
    default: break;
  }
  RedrawPanel();
}

// The zoom menu (round D3, replaces the bottom bar's Size...): the DESIGN_GUIDE's steps, and Auto. Stored like the old Size menu.
void KernAmp::SetZoomStep(int percent)
{
  mConfig.uiScale = percent <= 0 ? "auto" : kernamp::ZoomScaleFor(percent);
  kernamp::SaveConfig(mConfig);
  if (IGraphics* g = GetUI()) g->Resize(PLUG_WIDTH, (int)DesignHeight(), UiScale());
}

void KernAmp::ShowZoomMenu(float x, float y)
{
  mTestMenuName = "zoom";
  std::vector<MenuEntry> m;
  const int cur = kernamp::ZoomStepFromScale(mConfig.uiScale);
  MenuEntry a; a.label = "Auto (fit the screen)"; a.checked = cur == 0; a.action = [this] { SetZoomStep(0); };
  m.push_back(a);
  for (int pct : kernamp::kZoomSteps)
  {
    MenuEntry e; e.label = kernamp::ZoomLabel(pct); e.checked = cur == pct; e.separatorBefore = pct == kernamp::kZoomSteps[0];
    e.action = [this, pct] { SetZoomStep(pct); };
    m.push_back(e);
  }
  ShowActionMenu(m, x, y);
}

KernAmp::~KernAmp()
{
  mPipe.Stop();   // the DSP thread's last buffer may still be rendering
  mRack.Release();
  delete mIrPending.exchange(nullptr);
  delete mIrRetired.exchange(nullptr);
  delete mIrActive;
  mIrActive = nullptr;
  delete mIrOld;
  mIrOld = nullptr;
}

// ---- impulse-response cabinet -----------------------------------------------------------------------------------------
// 2026-12-11 (owner: "drag an IR ... and it loads"): the filter runs on the main output after the DSP, the Kemper cabinet is
// switched off while it is used (a Kemper cabinet profile cannot be made from an IR, see IrConvolver.h). Choosing a rig's
// cabinet (library view: Use as Cabinet), or "Kemper Cabinet", takes the IR out again and gives the cabinet its previous state.
void KernAmp::CollectIr()
{
  delete mIrRetired.exchange(nullptr);
}

// Audition (Round D): the IR plays as the cabinet, nothing is remembered. The first audition notes what was in use; each
// later one only switches (a crossfade, ApplyIr). Stopping goes back to the noted cabinet (an IR, or "" = the Kemper cabinet,
// whose switch SetIr gives back as it was). A real choice (SetIr with remember) ends the audition and keeps its IR.
std::string KernAmp::AuditionIr(const std::string& path)
{
  if (path.empty()) { StopIrAudition(); return std::string(); }
  const bool was = mIrAudition;
  const std::string base = mIrAudition ? mIrAuditionBase : ActiveIr();
  const std::string err = SetIr(path, false);
  if (!err.empty()) return err;
  mIrAudition = true;
  mIrAuditionBase = was ? mIrAuditionBase : base;
  return std::string();
}

void KernAmp::StopIrAudition()
{
  if (!mIrAudition) return;
  const std::string base = mIrAuditionBase;
  mIrAudition = false;
  mIrAuditionBase.clear();
  SetIr(base, false);
}

std::string KernAmp::SetIr(const std::string& path, bool remember)
{
  if (remember) { mIrAudition = false; mIrAuditionBase.clear(); }   // a real choice: the auditioned IR (or this one) is the cabinet
  CollectIr();
  const std::string before = ActiveIr();
  std::unique_ptr<IrSlot> slot(new IrSlot);
  if (!path.empty())
  {
    kernamp::IrData ir;
    std::string err;
    // the DSP's output is at the host's rate once resampled (HostRate); the filter is made for that rate
    if (!kernamp::LoadIr(path, mHostSampleRate > 0 ? mHostSampleRate : GetSampleRate(), ir, err)) return err.empty() ? "cannot read it" : err;
    slot->conv.reset(new kernamp::IrConvolver(ir.taps));
    slot->path = path;
  }
  if (before.empty() != path.empty())   // the cabinet changes hands: an A/B compare ends first (the edits play again)
  {
    if (mRack.Comparing()) { mRack.Model().SetCompare(false); FlushPanelWrites(); }
    mRack.Model().HoldInCompare(kParamNRPN[kCabinet], !path.empty());   // a later compare leaves the switch off
  }
  if (before.empty() && !path.empty())   // the Kemper cabinet goes off, and comes back to this value on clearing
  {
    mIrPrevCabinet = GetParam(kCabinet)->Value() > 0.5 ? 1 : 0;
    MirrorWrite(kParamNRPN[kCabinet], 0);
  }
  else if (!before.empty() && path.empty())
    MirrorWrite(kParamNRPN[kCabinet], mIrPrevCabinet);
  {
    std::lock_guard<std::mutex> g(mIrMutex);
    mIrPath = path;
  }
  mIrEnforcedRig = mRack.Settings().rigPath;
  delete mIrPending.exchange(slot.release());   // a filter the audio thread never took is simply replaced
  mIrRate = mHostSampleRate;
  if (remember) { mConfig.irSelected = path; kernamp::SaveConfig(mConfig); }
  SyncPanelFromParams();
  RedrawPanel();
  return std::string();
}

void KernAmp::EnforceIrCabinet()
{
  CollectIr();
  if (!mIrRestored)   // a new instance: the IR the library view last chose (config.json is the default, as for rigs)
  {
    mIrRestored = true;
    mIrRestorePath = mConfig.irSelected;
  }
  if (mIrRestorePath != "\x01")
  {
    const std::string want = mIrRestorePath;
    mIrRestorePath = "\x01";   // handled (whatever the outcome: an IR file that is gone must not be retried every tick)
    if (want.empty() && !ActiveIr().empty()) SetIr("", false);   // the project says: Kemper cabinet
    else if (!want.empty() && ActiveIr().empty() && std::ifstream(want, std::ios::binary).good())
    {
      if (SetIr(want, false).empty()) mIrPrevCabinet = 1;
    }
  }
  // the host rate changed since the filter was made: build it again (the same file, the cabinet switch untouched)
  if (!ActiveIr().empty() && mHostSampleRate > 0 && std::fabs(mHostSampleRate - mIrRate) > 0.5) SetIr(ActiveIr(), false);
  if (ActiveIr().empty() || mRack.GetStatus() != kernamp::RackEngine::kReady || !mRack.PendingRig().empty()) return;
  const std::string& rig = mRack.Settings().rigPath;
  if (rig == mIrEnforcedRig) return;   // the same rig: whatever the user did with the CABINET switch since stays
  mIrEnforcedRig = rig;
  if (GetParam(kCabinet)->Value() > 0.5) MirrorWrite(kParamNRPN[kCabinet], 0);
}

void KernAmp::ApplyIr(sample** outputs, int nOut, int nFrames)
{
  // A fade from the old cabinet (an IR, or the Kemper cabinet = null) to the new one takes ~20 ms; a filter that arrives
  // while one is fading waits in mIrPending until it is done.
  const int fadeLen = std::max(1, (int)((mHostSampleRate > 0 ? mHostSampleRate : 44100.0) * 0.020));
  if (!mIrFading && !mIrOld && !mIrRetired.load(std::memory_order_acquire) && mIrPending.load(std::memory_order_acquire))
    if (IrSlot* p = mIrPending.exchange(nullptr))
    {
      mIrOld = mIrActive;
      mIrActive = p;
      mIrFading = true;
      mIrFadePos = 0;
    }
  if (!mIrActive && !mIrOld) return;
  if (nOut < 1) return;
  if ((int)mIrBuf.size() < nFrames) mIrBuf.resize((size_t)std::max(nFrames, 8192));
  if ((int)mIrBuf2.size() < nFrames) mIrBuf2.resize((size_t)std::max(nFrames, 8192));
  kernamp::IrConvolver* nc = mIrActive ? mIrActive->conv.get() : nullptr;
  kernamp::IrConvolver* oc = mIrFading && mIrOld ? mIrOld->conv.get() : nullptr;
  if (!nc && !oc) { if (mIrFading) { mIrFading = false; } }
  else
  {
    const int chans = nOut > 1 ? 2 : 1;
    for (int c = 0; c < chans; ++c)
    {
      for (int s = 0; s < nFrames; ++s) mIrBuf[(size_t)s] = (double)outputs[c][s];
      kernamp::ProcessIrBlock(oc, nc, mIrFading, c, mIrBuf.data(), mIrBuf2.data(), nFrames, mIrFadePos, fadeLen);
      for (int s = 0; s < nFrames; ++s) outputs[c][s] = (sample)mIrBuf[(size_t)s];
    }
    for (int c = 2; c < nOut; ++c)   // more than two outputs: the right channel's signal, as the DSP path writes it
      for (int s = 0; s < nFrames; ++s) outputs[c][s] = outputs[1][s];
  }
  if (mIrFading)
  {
    mIrFadePos += nFrames;
    if (mIrFadePos >= fadeLen) mIrFading = false;
  }
  // the old filter goes back to the UI thread once the fade is over (and only when that hand-over slot is free)
  if (!mIrFading && mIrOld && !mIrRetired.load(std::memory_order_acquire))
  {
    mIrRetired.store(mIrOld, std::memory_order_release);
    mIrOld = nullptr;
  }
}

// The VST3 wrapper builds its own parameter objects (what the host reads with getParamNormalized, shows,
// automates and may send back to the processor) in initialize(), AFTER the constructor -- from each
// parameter's DEFAULT, not its value. The constructor seeds the mirrored params from the rig without telling
// a host (there is none yet), so until 2026-11-19 the first rig of a freshly inserted instance had the host
// believing Gain 50 %, Amp Volume 50 %, Rig Volume 100 %... while the plugin held the rig's values (6505 #2:
// Gain 70 %, Amp Volume 42 %, Rig Volume 50 %). Every later rig load seeds with SendParameterValueFromUI,
// and a project reopen ends in SetState -> UpdateParams, both of which update the host's copy: only the
// first rig was affected. Anything the host sends back from its copy is a real change that SyncChangedParams
// plays (measured with the rack_e2e harness by sending the defaults to the DSP: Rig Volume 100 % instead of the rig's 0 dB is
// +11.6 dB on 6505 #2 with a -12 dB DI, all the defaults together +8.3 dB). Suspected cause of "the level
// does not match the rig on the first load" (2026-11-19), not reproduced in a host: the stale copy follows
// from the code, whether and when a host sends it back is up to the host. initialize() calls this right
// after building those objects (VST3 single component: IPlugVST3::initialize, after
// IPlugVST3ControllerBase::Initialize -- nothing calls it earlier): copy the seeded values in.
void KernAmp::OnHostIdentified()
{
#if defined(VST3_API)
  UpdateParams(this, GetBypassed() ? 1 : 0);
#endif
}

// ---- engine (kernamp::RackEngine) ------------------------------------------

void KernAmp::ToggleLiveMode()
{
  const double v = GetParam(kLiveMode)->Bool() ? 0.0 : 1.0;
  GetParam(kLiveMode)->Set(v);
  SendParameterValueFromUI(kLiveMode, v);   // the host saves it with the project
  UpdateLiveButton();
}

// DSP thread (round C): the host parameter; the worker is started here (not real time) and kept until the plug-in goes
void KernAmp::ToggleDspThread()
{
  const double v = GetParam(kDspThread)->Bool() ? 0.0 : 1.0;
  GetParam(kDspThread)->Set(v);
  SendParameterValueFromUI(kDspThread, v);   // the host saves it with the project
  if (v > 0.5) StartDspThread();
  UpdateLatency();
}

void KernAmp::StartDspThread()
{
#if IPLUG_DSP
  if (mPipeReady.load() && mPipe.Latency() == mPipeLatency.load()) return;
  // the audio thread does not use the worker while it is being set up (mPipeReady false); OnActivate runs with no buffer
  // in flight
  mPipeReady.store(false, std::memory_order_release);
  const int block = mPipeLatency.load() > 0 ? mPipeLatency.load() : (GetBlockSize() > 0 ? GetBlockSize() : 512);
  mPipe.Start(2, 2, block, mHostSampleRate, [this](const sample* const* in, sample* const* out, int n, const BlockCtx& c) {
    ProcessBlockDirect(const_cast<sample**>(in), const_cast<sample**>(out), n, c);
  });
  mPipeLatency.store(block);
  mPipeReady.store(true, std::memory_order_release);
#endif
}

void KernAmp::UpdateLiveButton()
{
  IGraphics* g = GetUI();
  if (!g) return;
  if (auto* c = dynamic_cast<IVButtonControl*>(g->GetControlWithTag(kCtrlLiveBtn)))
  {
    const bool on = GetParam(kLiveMode)->Bool();
    const char* want = on ? "Live: On" : "Live: Off";
    if (strcmp(c->GetLabelStr(), want) != 0)
    {
      c->SetLabelStr(want);
      c->SetColor(kFG, on ? IColor(255, 40, 110, 66) : IColor(255, 60, 64, 72));   // kFG = the face (kBG is hidden)
      c->SetDirty(false);   // redraw with the new colour now
    }
  }
}

void KernAmp::RequestRewarm()
{
  kernamp::RackSettings rs;
  rs.segDir = mConfig.segDir;
  rs.fwDir = mConfig.fwDir;
  rs.model = mConfig.model;
  rs.realDspClock = mConfig.dspClock == "real";
  rs.rigPath = mConfig.rigStream;
  mRack.Configure(rs);       // tears the old engine down; the next audio block warms a new one
  SeedParamsFromModel(true);
  RedrawPanel();
}

// ---- window size ----------------------------------------------------------------
// The whole UI scales (vector panel, LCD texture, controls). "auto": 1.3x where the screen has room -- at 1x
// the LCD's 416 dots are under one point each and the dot matrix is hard to see -- shrunk to fit smaller
// screens. A fixed factor from the Size menu is kept in the config (all instances, next start too).
float KernAmp::UiScale()
{
  if (mConfig.uiScale != "auto")
  {
    const float f = (float)std::atof(mConfig.uiScale.c_str());
    if (f >= 0.4f && f <= 3.0f) return f;
  }
  const float kPreferred = 1.3f;
  return kPreferred * GetScaleForScreen((int)(PLUG_WIDTH * kPreferred), (int)(DesignHeight() * kPreferred));
}

void KernAmp::ShowSizeMenu(IControl* caller)
{
  static const struct { const char* label; const char* value; } kSizes[] = {
    {"Auto (fit the screen)", "auto"}, {"50 %", "0.5"}, {"60 %", "0.6"}, {"70 %", "0.7"}, {"80 %", "0.8"}, {"90 %", "0.9"},
    {"100 %", "1"}, {"115 %", "1.15"}, {"130 %", "1.3"}, {"150 %", "1.5"}, {"175 %", "1.75"}, {"200 %", "2"}};
  mSizeMenu.Clear();
  // The tag carries the index. Note IPopupMenu::AddItem(str, index, flags) takes an insert *position*, not a
  // tag (the tag stays -1): until 2026-11-19 the menu was built that way and every choice was dropped below.
  for (int i = 0; i < (int)(sizeof kSizes / sizeof kSizes[0]); ++i)
    mSizeMenu.AddItem(new IPopupMenu::Item(kSizes[i].label,
                                           mConfig.uiScale == kSizes[i].value ? IPopupMenu::Item::kChecked : IPopupMenu::Item::kNoFlags, i));
  mSizeMenu.SetFunction([this](IPopupMenu* menu) {
    const IPopupMenu::Item* it = menu->GetChosenItem();
    IGraphics* g = GetUI();
    if (!it || !g) return;
    const int i = it->GetTag();
    if (i < 0 || i >= (int)(sizeof kSizes / sizeof kSizes[0])) return;
    mConfig.uiScale = kSizes[i].value;
    kernamp::SaveConfig(mConfig);
    g->Resize(PLUG_WIDTH, (int)DesignHeight(), UiScale());
  });
  float x, y;
  caller->GetUI()->GetMouseDownPoint(x, y);
  caller->GetUI()->CreatePopupMenu(*caller, mSizeMenu, x, y);
}

#if IPLUG_EDITOR
// The host resized the window (a drag in the DAW, or its answer to the Size menu): the layout is fixed at
// PLUG_WIDTH x PLUG_HEIGHT design units, so a window size is a scale. iPlug2's default would make the window
// size the new design size at scale 1, which stretches the bottom bar and leaves the panel alone.
void KernAmp::OnParentWindowResize(int width, int height)
{
  IGraphics* g = GetUI();
  if (!g || width <= 0 || height <= 0) return;
  const float pws = g->GetPlatformWindowScale();
  const float s = std::min(width / (pws * PLUG_WIDTH), height / (pws * DesignHeight()));
  g->Resize(PLUG_WIDTH, (int)DesignHeight(), std::clamp(s, 0.4f, 2.0f), false);
}

bool KernAmp::ConstrainEditorResize(int& w, int& h) const
{
  // the width decides; the height follows the layout's aspect (also for the design size IGraphics passes)
  const int w0 = w, h0 = h;
  const double s = std::clamp((double)w / PLUG_WIDTH, 0.4, 2.0);
  w = (int)std::lround(PLUG_WIDTH * s);
  h = (int)std::lround(DesignHeight() * s);   // round D2: the docked library makes the window taller; the width still decides the scale
  return w == w0 && h == h0;
}
#endif

// ---- project state ---------------------------------------------------------------
// Until 2026-11-19 the state was iPlug2's default (the parameters only, 9 doubles), and the rig came from
// config.json -- one file for every instance, so with several instances all of them came back with the rig
// the last one had loaded, and every panel edit not stored into the rig file was lost with the project.
// Now: magic, version, this instance's rig path, its panel edits (nrpn -> value, what STORE would write),
// then the parameters. A state without the magic is the old layout (its first 4 bytes are the low half of
// the first parameter's double, which matching the magic by chance is a 1 in 2^32 event). The VST3 wrapper
// writes its bypass flag after whatever SerializeState wrote and reads it at the position
// UnserializeState returns.
namespace {
constexpr int32_t kStateMagic = 0x5A504832;   // "ZPH2"
constexpr int32_t kStateVersion = 7;          // 1: rig path; 2: + panel edits; 3: the Cabinet parameter means
                                              // something (1538); before, its saved value is not a choice;
                                              // 4: + the Live Mode parameter (kNumParams params; before: 10)
                                              // 5: + the impulse-response cabinet (its path, after the params)
                                              // 6: + the DSP Thread parameter (kNumParams params; 4 and 5: 11)
                                              // 7: + the Bypass parameter (kNumParams params; 6: 12)
constexpr int kPreBypassStateParams = 12;     // kGain .. kDspThread, the layout of version 6
constexpr int kPreThreadStateParams = 11;     // kGain .. kLiveMode, the layout of versions 4 and 5
constexpr int kPreLiveStateParams = 10;       // kGain .. kTempoSync, the layout before kLiveMode
constexpr int kLegacyStateParams = 9;         // kGain .. kOutputGain, the layout before kTempoSync
}

bool KernAmp::SerializeState(IByteChunk& chunk) const
{
  const std::string& cur = mRack.Settings().rigPath;
  // a performance slot ("perf:...") or a Rig Manager preview ("preview:...") is not a file; the config field
  // keeps the last rig file (the edits belong to the slot / preview rig, so they are not kept either)
  const bool perf = !kernamp::RackEngine::IsFilePath(cur);
  const std::string rig = perf ? mConfig.rigStream : cur;
  chunk.Put(&kStateMagic);
  chunk.Put(&kStateVersion);
  chunk.PutStr(rig.c_str());
  const int32_t nEdits = perf ? 0 : (int32_t)mRack.Model().Edits().size();
  chunk.Put(&nEdits);
  if (!perf)
    for (const auto& e : mRack.Model().Edits())
    {
      const int32_t n = e.first, v = e.second;
      chunk.Put(&n);
      chunk.Put(&v);
    }
  if (!SerializeParams(chunk)) return false;
  const std::string ir = IrForState();
  chunk.PutStr(ir.c_str());   // version 5: the impulse-response cabinet ("" = the Kemper cabinet)
  return true;
}

int KernAmp::UnserializeState(const IByteChunk& chunk, int startPos)
{
  int32_t magic = 0, version = 0;
  int pos = chunk.Get(&magic, startPos);
  if (pos < 0 || magic != kStateMagic)
  {
    // the old layout: the parameters there were, nothing else (the rig stays what config.json said)
    pos = startPos;
    ENTER_PARAMS_MUTEX
    for (int p = 0; p < kLegacyStateParams && pos >= 0; ++p)
    {
      double v = 0.0;
      pos = chunk.Get(&v, pos);
      if (pos >= 0) GetParam(p)->Set(v);
    }
    OnParamReset(kPresetRecall);
    LEAVE_PARAMS_MUTEX
    // Builds before 2026-11-18 did not seed the mirrored params from the rig, so their projects saved the
    // constructor defaults there (Gain 50 %, ..., Rig Volume 100 %, Cabinet off), not values anyone chose.
    // Since priming plays every param that differs from the rig (SyncChangedParams, 2026-11-19), such a project
    // came back off on its first rig (Rig Volume 100 %: +11.6 dB on 6505 #2, -12 dB DI) and right again after
    // any rig change, which re-seeds from the new rig. Exactly that signature -- every mirrored param at its
    // default -- is replaced by the loaded rig's values; anything else is kept and played, as a deliberate
    // setting (the 2026-11-19 priming fix). The Output trim is not a rig parameter and is kept either way.
    bool unseeded = true;
    for (int p = 0; p < kNumNrpnParams; ++p) unseeded &= GetParam(p)->Value() == GetParam(p)->GetDefault();
    if (unseeded) SeedParamsFromModel(false);
    // the Cabinet parameter did nothing in these builds (it sent 1536): the rig's own cabinet switch
    GetParam(kCabinet)->Set(mRack.Model().Value(kParamNRPN[kCabinet], 1) ? 1.0 : 0.0);
    return pos;
  }
  pos = chunk.Get(&version, pos);
  WDL_String rig;
  if (pos >= 0) pos = chunk.GetStr(rig, pos);
  std::map<int, int> edits;
  if (pos >= 0 && version >= 2)
  {
    int32_t count = 0;
    pos = chunk.Get(&count, pos);
    for (int32_t i = 0; i < count && pos >= 0; ++i)
    {
      int32_t n = 0, v = 0;
      pos = chunk.Get(&n, pos);
      if (pos >= 0) pos = chunk.Get(&v, pos);
      if (pos >= 0) edits[n] = v;
    }
  }
  if (pos < 0) return pos;

  // The rig first, then its edits, then the parameters: the mirrored ones (Gain, Treble...) end up with the
  // saved values, as when the constructor loaded the rig and the host restored the parameters. A rig file
  // that is gone keeps the current rig and drops the edits (they were made to the other rig). No
  // SaveConfig: config.json stays the default for new instances. Seed without notifying the host (this is
  // the host restoring, not the user editing). The engine is rebuilt only when it must be: another rig, or
  // the current one carrying edits other than the saved ones. Before the first audio block (opening a
  // project) there is no engine yet and Configure is just file parsing.
  const std::string path = rig.Get();
  const bool exists = !path.empty() && std::ifstream(path, std::ios::binary).good();
  if (exists)
  {
    // compared by value: an edit turned back to the rig's own value is no longer in the model's edit list
    const auto& model = mRack.Model();
    bool foreign = false;   // the current rig carries a change the saved state does not have
    for (const auto& kv : model.Edits())
    {
      const auto it = edits.find(kv.first);
      if (it == edits.end() ? true : it->second != kv.second) { foreign = true; break; }
    }
    if (path != mRack.Settings().rigPath || foreign)
    {
      mConfig.rigStream = path;
      kernamp::RackSettings rs = mRack.Settings();
      rs.segDir = mConfig.segDir;
      rs.fwDir = mConfig.fwDir;
      rs.model = mConfig.model;
      rs.realDspClock = mConfig.dspClock == "real";
      rs.rigPath = path;
      mRack.Configure(rs);
      SeedParamsFromModel(false);
    }
    bool missing = false;
    for (const auto& kv : edits) missing |= mRack.Model().Value(kv.first, -1) != kv.second;
    if (missing)
    {
      // written like a panel change (an edit: STORE writes it, the rig shows as changed), not undoable;
      // reaches the DSP through the ring once the engine has loaded the rig. NRPNs a host parameter
      // mirrors are left to that parameter (restored below), without telling the host.
      mRack.Model().ApplyValues(std::vector<std::pair<int, int>>(edits.begin(), edits.end()), false);
      mRack.Flush([](int nrpn, int) {
        for (int p = 0; p < kNumNrpnParams; ++p)
          if (kParamNRPN[p] == nrpn) return true;
        return false;
      });
    }
    RedrawPanel();
  }
  // The parameters this version saved -- not iPlug2's UnserializeParams, which reads as many as there are now:
  // a state from before kLiveMode has 10 (versions 4 and 5: 11, before kDspThread), and the VST3 wrapper's bypass flag
  // follows right after them.
  {
    const int count = version >= 7 ? (int)kNumParams : version >= 6 ? kPreBypassStateParams : version >= 4 ? kPreThreadStateParams : kPreLiveStateParams;
    ENTER_PARAMS_MUTEX
    for (int p = 0; p < count && pos >= 0; ++p)
    {
      double v = 0.0;
      pos = chunk.Get(&v, pos);
      if (pos >= 0) GetParam(p)->Set(v);
    }
    OnParamReset(kPresetRecall);
    LEAVE_PARAMS_MUTEX
  }
  // version 5: the impulse-response cabinet the project used. It replaces the config default for this instance
  // (mIrRestored); the file is loaded in OnIdle, on the UI thread, once the host rate is known. The Cabinet parameter was
  // saved as off while it was in use, so "back to the Kemper cabinet" must restore ON, not that saved value.
  mIrRestored = true;
  mIrRestorePath.clear();
  if (version >= 5 && pos >= 0)
  {
    WDL_String ir;
    const int p2 = chunk.GetStr(ir, pos);
    if (p2 >= 0) { pos = p2; mIrRestorePath = ir.Get(); }
  }
  // Before state version 3 the Cabinet parameter sent the cabinet Type (1536), which changes nothing, so the
  // value saved for it was never a choice -- mostly the constructor's "off". Restored as is it would now switch
  // every old project's cabinet off; it takes the rig's own value instead.
  if (version < 3)
  {
    const int v = mRack.Model().Value(kParamNRPN[kCabinet], 1);
    GetParam(kCabinet)->Set(v ? 1.0 : 0.0);
  }
  // The saved rig is gone (2026-11-19): its mirrored values (Gain, Rig Volume...) were set for that rig, not
  // for the one that stays loaded, and priming would play them on it -- that rig's own values instead.
  if (!exists) SeedParamsFromModel(false);
  return pos;
}

void KernAmp::OnLoadRigClicked()
{
  IGraphics* g = GetUI();
  if (!g) return;
  WDL_String fileName, path;
  g->PromptForFile(fileName, path, EFileAction::Open, "kipr krig stream");
  if (fileName.GetLength() == 0) return;   // cancelled
  mConfig.rigStream = fileName.Get();
  kernamp::SaveConfig(mConfig);
  RequestRewarm();
}

void KernAmp::OnLoadUiDataClicked()
{
  // One step from the user's own update file (kaos.bin): unpacked next to the config, DSP segments and factory rigs
  // extracted, the folders set; the engine re-warms. If the update gave no segments and none are set yet, ask for
  // a folder right away.
  IGraphics* g = GetUI();
  if (!g) return;
  WDL_String fileName, path;
  g->PromptForFile(fileName, path, EFileAction::Open, "bin");
  if (fileName.GetLength() == 0) return;   // cancelled
  ImportKaos(fileName.Get());
  if (!mConfig.fwDir.empty() && kernamp::CountSegmentFiles(mConfig.segDir) == 0) OnChooseSegmentsClicked();
}

void KernAmp::OnChooseSegmentsClicked()
{
  IGraphics* g = GetUI();
  if (!g) return;
  WDL_String dir(mConfig.segDir.c_str());
  g->PromptForDirectory(dir);
  if (dir.GetLength() == 0) return;   // cancelled
  if (!SetSegmentFolder(dir.Get()))
  {
    mImportNote = std::string("No DSP segment files (seg*.p24) in ") + dir.Get();
    UpdateStatusText();
  }
}

bool KernAmp::SetSegmentFolder(const std::string& folder)
{
  std::string dir = folder;
  while (dir.size() > 1 && (dir.back() == '/' || dir.back() == '\\')) dir.pop_back();   // dialogs end it with a separator
  const int n = kernamp::CountSegmentFiles(dir);
  if (n == 0) return false;
  mConfig.segDir = dir;
  kernamp::SaveConfig(mConfig);
  mImportNote = std::to_string(n) + " DSP segment files in " + dir;
  RequestRewarm();
  UpdateStatusText();
  return true;
}

void KernAmp::ImportKaos(const std::string& kaosPath)
{
  std::string base = kernamp::GetConfigPath();
  base = base.substr(0, base.find_last_of("\\/"));
  kernamp::ImportResult r;
  std::string err;
  if (!kernamp::ImportUpdate(kaosPath, base, r, err))
  {
    mImportNote = "Import failed: " + err;
    UpdateStatusText();
    return;
  }
  mConfig.fwDir = r.fwDir;
  if (!r.segDir.empty()) mConfig.segDir = r.segDir;
  std::ifstream rigFile(mConfig.rigStream, std::ios::binary);
  if ((mConfig.rigStream.empty() || !rigFile) && !r.firstRig.empty()) mConfig.rigStream = r.firstRig;
  kernamp::SaveConfig(mConfig);
  mImportNote = "Firmware " + r.version + " imported: " + std::to_string(r.segments) + " DSP segments, " + std::to_string(r.rigs) + " factory rigs" +
                (r.engineVersion ? "" : " -- the engine is only verified with 14.2.1 / 14.2.2") +
                (kernamp::CountSegmentFiles(mConfig.segDir) > 0 ? ""
                 : ". No DSP segments (" + r.segError + "): choose a segment folder (Segments...)");
  RequestRewarm();
  UpdateStatusText();
}

void KernAmp::RedrawPanel()
{
  if (IGraphics* g = GetUI())
    if (IControl* c = g->GetControlWithTag(kCtrlPanel)) c->SetDirty(false);
}

// ---- front panel <-> engine ---------------------------------------------------

// Start the mirrored host params at the rig's values, so the first (priming) pass of
// SyncChangedParams captures exactly what the engine was loaded with and sends nothing.
void KernAmp::SeedParamsFromModel(bool fromUi)
{
  for (int p = 0; p < kNumNrpnParams; ++p)
  {
    const int v = mRack.Model().Value(kParamNRPN[p], -1);
    mRigValue[p].store(v < 0 ? -1 : p == kCabinet ? (v ? 1 : 0) : v, std::memory_order_relaxed);
    if (v < 0) continue;
    const double norm = p == kCabinet ? (v ? 1.0 : 0.0) : v / 16383.0;
    GetParam(p)->SetNormalized(norm);
    if (fromUi) SendParameterValueFromUI(p, norm);
  }
}

// NRPNs a host parameter mirrors go through that parameter, so host automation stays the single
// source of truth (SyncChangedParams sends them); everything else goes through RackEngine's ring.
bool KernAmp::MirrorWrite(int nrpn, int value)
{
  for (int p = 0; p < kNumNrpnParams; ++p)
  {
    if (kParamNRPN[p] != nrpn) continue;
    const double norm = p == kCabinet ? (value ? 1.0 : 0.0) : value / 16383.0;
    GetParam(p)->SetNormalized(norm);
    SendParameterValueFromUI(p, norm);
    return true;
  }
  return false;
}

void KernAmp::FlushPanelWrites()
{
  mRack.Flush([this](int n, int v) { return MirrorWrite(n, v); });
  RedrawPanel();
}

void KernAmp::SyncPanelFromParams()
{
  bool changed = false;
  for (int p = 0; p < kNumNrpnParams; ++p)
  {
    const int v = p == kCabinet ? (GetParam(p)->Value() > 0.5 ? 1 : 0) : (int)std::lround(GetParam(p)->GetNormalized() * 16383.0);
    if (mRack.Model().Value(kParamNRPN[p], -1) != v) { mRack.Model().SyncValue(kParamNRPN[p], v); changed = true; }
  }
  if (changed) RedrawPanel();
}

double KernAmp::KnobValue(kernamp::RackKnob k) const
{
  double v = 0.0;
  if (mRack.KnobValue(k, v)) return v;
  if (k == kernamp::RackKnob::Gain) return GetParam(kGain)->GetNormalized();
  if (k == kernamp::RackKnob::Volume) return GetParam(kRigVol)->GetNormalized();
  return 0.0;
}

void KernAmp::KnobMoved(kernamp::RackKnob k, double delta)
{
  if (!mRack.HandleKnob(k, delta))
  {
    // host-owned knobs: GAIN (mirrors Stack/Amp/Gain) and VOLUME (mirrors Patch/Volume, the rig volume, as on
    // the device; until 2026-11-19 it was the plugin's output trim, which is not part of the rig and so never
    // followed it -- that one is the host parameter "Output" now)
    const int p = k == kernamp::RackKnob::Gain ? kGain : k == kernamp::RackKnob::Volume ? kRigVol : -1;
    if (p >= 0)
    {
      const double v = std::clamp(GetParam(p)->GetNormalized() + delta, 0.0, 1.0);
      GetParam(p)->SetNormalized(v);
      SendParameterValueFromUI(p, v);
      SyncPanelFromParams();
      if (p == kGain) mRack.ShowKnobValue("Gain", mRack.FormatValue("Stack/Amp/Gain", (int)std::lround(v * 16383.0)));
      else mRack.ShowKnobValue("Rig Volume", mRack.FormatValue("Patch/Volume", (int)std::lround(v * 16383.0)));
    }
  }
  FlushPanelWrites();
}

// Double-click on a knob: back to the loaded rig's value (RackEngine::ResetKnob). GAIN and VOLUME are host parameters
// mirroring Stack/Amp/Gain and Patch/Volume: the rig's value of those, set like a turn of the knob (the host sees it).
void KernAmp::KnobReset(kernamp::RackKnob k)
{
  if (!mRack.ResetKnob(k))
  {
    const int p = k == kernamp::RackKnob::Gain ? kGain : k == kernamp::RackKnob::Volume ? kRigVol : -1;
    const int v = p >= 0 ? mRack.Model().LoadedValue(kParamNRPN[p], -1) : -1;
    if (v >= 0)
    {
      const double norm = v / 16383.0;
      GetParam(p)->SetNormalized(norm);
      SendParameterValueFromUI(p, norm);
      SyncPanelFromParams();
      if (p == kGain) mRack.ShowKnobValue("Gain", mRack.FormatValue("Stack/Amp/Gain", v));
      else mRack.ShowKnobValue("Rig Volume", mRack.FormatValue("Patch/Volume", v));
    }
  }
  FlushPanelWrites();
}

void KernAmp::ChainDropped(int from, int to)
{
  using M = kernamp::Module;
  static const M kChain[9] = {M::StompA, M::StompB, M::StompC, M::StompD, M::Amp, M::X, M::Mod, M::Delay, M::Reverb};
  if (from < 0 || from > 8 || to < 0 || to > 8) return;
  mRack.MoveEffect(kChain[from], kChain[to]);
  FlushPanelWrites();
  RedrawPanel();
}

// Round D2: what a drop from the library (or a Finder .wav) does on a lit target of the rack panel (panel/DropTargets.h).
// Returns a short note for the library's header line ("" = nothing was done).
std::string KernAmp::DropOnRack(const kernamp::DropHit& hit, kernamp::DropKind kind, const std::string& path)
{
  using kernamp::DropAction;
  auto base = [](const std::string& p) { const size_t sep = p.find_last_of("\\/"); return sep == std::string::npos ? p : p.substr(sep + 1); };
  std::string note;
  switch (kernamp::ActionFor(hit.target, kind))
  {
    case DropAction::LoadRig:
      mRack.SelectRig(path, false);
      note = "loaded " + mRack.Info(path).name;
      break;
    case DropAction::UseAmp:
      note = mRack.UseRigPart(path, true) ? "amp from " + mRack.Info(path).name + " (unsaved)" : "no amp swap: load a rig first";
      break;
    case DropAction::UseCab:
      if (mRack.UseRigPart(path, false))
      {
        if (!ActiveIr().empty()) SetIr("");   // the rig's cabinet is a Kemper one: it replaces an IR in use
        note = "cabinet from " + mRack.Info(path).name + " (unsaved)";
      }
      else note = "no cabinet swap: load a rig first";
      break;
    case DropAction::LoadIrAsCab:
    {
      const std::string err = SetIr(path);
      note = err.empty() ? "cabinet: " + base(path) + " (Kemper cabinet off)" : "not loaded: " + err;
      break;
    }
    case DropAction::StoreSlot:
    {
      std::string what;
      note = mRack.StoreFileToSlot(path, hit.slot, &what) ? "stored " + mRack.Info(path).name + " in " + what : "not stored: " + mRack.Error();
      break;
    }
    default: break;
  }
  FlushPanelWrites();
  RedrawPanel();
  return note;
}

void KernAmp::KnobTextEntered(kernamp::RackKnob k, const char* text)
{
  const int r = mRack.SetKnobText(k, text ? text : "");
  if (r < 0)   // GAIN / VOLUME: host parameters, the same way KnobReset sets them
  {
    const int p = k == kernamp::RackKnob::Gain ? kGain : k == kernamp::RackKnob::Volume ? kRigVol : -1;
    const char* path = p == kGain ? "Stack/Amp/Gain" : "Patch/Volume";
    const int v = p >= 0 ? mRack.ParseValue(path, text ? text : "") : -1;
    if (v >= 0)
    {
      const double norm = v / 16383.0;
      GetParam(p)->SetNormalized(norm);
      SendParameterValueFromUI(p, norm);
      SyncPanelFromParams();
      mRack.ShowKnobValue(p == kGain ? "Gain" : "Rig Volume", mRack.FormatValue(path, v));
    }
    else if (p >= 0) mRack.ShowKnobValue(p == kGain ? "Gain" : "Rig Volume", "?");
  }
  FlushPanelWrites();
  RedrawPanel();
}

void KernAmp::ButtonPressed(kernamp::RackButton b)
{
  using B = kernamp::RackButton;
  // 2026-12-11 (owner): a click on an effect or stack module key opens a menu for that slot (pick its effect type,
  // switch it on / off, open its page) instead of only opening the page. Only in Browse mode on the rig page / an
  // edit page with no dialog; the keys behave as before for the effect-button assignment page and in other modes.
  const bool slotKey = b == B::StompA || b == B::StompB || b == B::StompC || b == B::StompD || b == B::X || b == B::Mod ||
                       b == B::Delay || b == B::Reverb || b == B::Amp || b == B::Eq || b == B::Cab;
  // soft keys 1 / 2 on the rig page are the filter / sort tabs: a menu of every choice instead of one step per press
  if ((b == B::Soft1 || b == B::Soft2) && mPanelMode == 2 && mRack.HaveRig()) {
    const kernamp::LcdState& L = mRack.Model().State().lcd;
    if (L.home && !L.dialog && L.softIcon[b == B::Soft1 ? 0 : 1] == (b == B::Soft1 ? 1 : 2)) { ShowFilterSortMenu(b == B::Soft2); return; }
  }
  if (slotKey)   // round D3: with the dock open, the key selects the slot in the Signal Chain tab (the tab itself stays as it is)
  {
    bool ok = false;
    const kernamp::Module sm = ModuleOfButton(b, ok);
    const bool open = mConfig.libraryView == "docked" || (mConfig.libraryView == "overlay" && mOverlayOpen);
    IGraphics* gr = GetUI();
    if (ok && open && gr)
      if (auto* ch = dynamic_cast<kernamp::SignalChainView*>(gr->GetControlWithTag(kCtrlChain))) ch->Select(kernamp::ChainIndexOf(sm));
  }
  if (slotKey && mPanelMode == 2 && mRack.HaveRig() && !mRack.Model().State().lcd.dialog && !mRack.Model().State().lcd.profiling) {
    ShowModuleMenu(b);
    return;
  }
  mRack.HandleButton(b);
  FlushPanelWrites();
}

// 2026-12-11 (owner: click the rig name and pick a rig from a menu). The list is the browser's: the folder shown in the
// library view with the rig page's filter and sort (BrowseList), the loaded rig checked. A long list is split into
// submenus by first letter (a flat 363-item menu does not fit a screen). A choice loads like BROWSE / the library view
// (SelectRig); "Rig Manager..." at the end opens the library view.
void KernAmp::RigNameClicked(float x, float y)
{
  IGraphics* g = GetUI();
  if (!g) return;
  mRigMenuPaths = mRack.BrowseList();
  const std::string cur = mRack.Settings().rigPath;
  IPopupMenu* subMenusRecent = nullptr;
  mRigMenu.Clear();
  auto nameOf = [&](const std::string& p) {
    const std::string n = mRack.Info(p).name;
    if (!n.empty()) return n;
    const size_t s = p.find_last_of("/\\");
    return s == std::string::npos ? p : p.substr(s + 1);
  };
  auto item = [&](size_t i) {
    return new IPopupMenu::Item(nameOf(mRigMenuPaths[i]).c_str(),
                                mRigMenuPaths[i] == cur ? IPopupMenu::Item::kChecked : IPopupMenu::Item::kNoFlags, (int)i);
  };
  const size_t nList = mRigMenuPaths.size();
  for (const std::string& rp : mRecentRigs)   // recent rigs first: appended to the path list so their tags index it
  {
    if (rp == cur) continue;
    mRigMenuPaths.push_back(rp);
  }
  if (mRigMenuPaths.size() > nList)
  {
    auto* recent = new IPopupMenu("Recent");
    for (size_t i = nList; i < mRigMenuPaths.size(); ++i) recent->AddItem(item(i));
    mRigMenu.AddItem("Recent", recent);
    mRigMenu.AddSeparator();
    subMenusRecent = recent;
  }
  std::vector<IPopupMenu*> subMenus;   // owned by mRigMenu; each needs the choice function too (iPlug2 calls the menu the item is in)
  if (nList <= 40) {
    for (size_t i = 0; i < nList; ++i) mRigMenu.AddItem(item(i));
  } else {
    // sorted by name: one submenu per first letter; any other sort: blocks of 30 in list order (letters would repeat)
    const bool byName = mRack.RigSort() / 2 == 0;
    std::string key;
    IPopupMenu* sub = nullptr;
    for (size_t i = 0; i < nList; ++i) {
      std::string k;
      if (byName) {
        const std::string n = nameOf(mRigMenuPaths[i]);
        k = n.empty() ? "#" : std::string(1, (char)std::toupper((unsigned char)n[0]));
        if (!std::isalpha((unsigned char)k[0])) k = "#";
      } else {
        k = std::to_string(i / 30 * 30 + 1) + "-" + std::to_string(std::min(nList, i / 30 * 30 + 30));
      }
      if (!sub || k != key) {
        key = k;
        sub = new IPopupMenu(key.c_str());
        mRigMenu.AddItem(key.c_str(), sub);
        subMenus.push_back(sub);
      }
      sub->AddItem(item(i));
    }
  }
  mRigMenu.AddSeparator();
  mRigMenu.AddItem(new IPopupMenu::Item("Rig Manager...", IPopupMenu::Item::kNoFlags, 100000));
  auto choose = [this](IPopupMenu* menu) {
    const IPopupMenu::Item* it = menu->GetChosenItem();
    if (!it) return;
    const int t = it->GetTag();
    if (t == 100000) { ShowLibrary(); return; }
    if (t >= 0 && (size_t)t < mRigMenuPaths.size()) mRack.SelectRig(mRigMenuPaths[(size_t)t], false);
  };
  mRigMenu.SetFunction(choose);
  for (IPopupMenu* m : subMenus) m->SetFunction(choose);
  if (subMenusRecent) subMenusRecent->SetFunction(choose);
  IControl* panelCtrl = g->GetControlWithTag(kCtrlPanel);
  if (panelCtrl) g->CreatePopupMenu(*panelCtrl, mRigMenu, x, y);
}

void KernAmp::ShowModuleMenu(kernamp::RackButton b)
{
  using B = kernamp::RackButton;
  using M = kernamp::Module;
  IGraphics* g = GetUI();
  IControl* panelCtrl = g ? g->GetControlWithTag(kCtrlPanel) : nullptr;
  if (!panelCtrl) return;
  const M m = b == B::StompA ? M::StompA : b == B::StompB ? M::StompB : b == B::StompC ? M::StompC : b == B::StompD ? M::StompD
            : b == B::X ? M::X : b == B::Mod ? M::Mod : b == B::Delay ? M::Delay : b == B::Reverb ? M::Reverb
            : b == B::Amp ? M::Amp : b == B::Eq ? M::Eq : M::Cab;
  kernamp::PanelModel& pm = mRack.Model();
  const bool stomp = pm.ModuleHasSwitch(m) || (m != M::Amp && m != M::Eq && m != M::Cab);
  enum { kEdit = 1, kOnOff = 2, kLibrary = 3, kTypeBase = 1000 };
  mModuleMenu.Clear();
  mModuleMenu.AddItem(new IPopupMenu::Item("Edit...", IPopupMenu::Item::kNoFlags, kEdit));
  if (pm.ModuleHasSwitch(m)) {
    const bool on = pm.State().moduleLed[(size_t)m].on;
    mModuleMenu.AddItem(new IPopupMenu::Item("On", on ? IPopupMenu::Item::kChecked : IPopupMenu::Item::kNoFlags, kOnOff));
  }
  mRigMenuPaths.clear();
  if (m == M::Amp || m == M::Cab) {
    mModuleMenu.AddSeparator();
    mModuleMenu.AddItem(new IPopupMenu::Item(m == M::Amp ? "Choose Amp from Rig Manager..." : "Choose Cabinet from Rig Manager...",
                                             IPopupMenu::Item::kNoFlags, kLibrary));
  }
  std::vector<IPopupMenu*> subMenus;
  if (stomp && m != M::Amp && m != M::Eq && m != M::Cab) {
    // the firmware's type list; the DLY / REV slots only take their own kinds (ids 145-166 / 177-193, from the effect
    // parameter ranges), everything else takes any type. An empty list (no firmware data) leaves just Edit / On.
    std::vector<std::pair<int, std::string>> types;
    if (const auto* all = mRack.Firmware().listEntries("ClassicTypes")) {
      for (const auto& t : *all) {
        const bool dly = t.first >= 145 && t.first <= 166, rev = t.first >= 177 && t.first <= 193;
        if (t.first == 0 || (m == M::Delay ? dly : m == M::Reverb ? rev : true)) types.push_back(t);
      }
      if (types.size() <= 1) types = *all;
    }
    const int cur = pm.SlotType(m);
    if (!types.empty()) mModuleMenu.AddSeparator();
    for (const auto& t : types) {
      const char* label = t.first == 0 ? "(empty)" : t.second.c_str();
      mModuleMenu.AddItem(new IPopupMenu::Item(label, t.first == cur ? IPopupMenu::Item::kChecked : IPopupMenu::Item::kNoFlags,
                                               kTypeBase + t.first));
    }
  }
  auto choose = [this, m, b](IPopupMenu* menu) {
    const IPopupMenu::Item* it = menu->GetChosenItem();
    if (!it) return;
    const int t = it->GetTag();
    if (t == kEdit) { mRack.HandleButton(b); OpenChainSlot(m); }   // round D3: Edit... selects the slot in the Signal Chain tab
    else if (t == kOnOff) mRack.Model().ToggleModuleOn(m);
    else if (t == kLibrary) ShowLibrary();
    else if (t >= kTypeBase) mRack.Model().SetSlotType(m, t - kTypeBase);
    FlushPanelWrites();
    RedrawPanel();
  };
  mModuleMenu.SetFunction(choose);
  float x, y;
  g->GetMouseDownPoint(x, y);
  g->CreatePopupMenu(*panelCtrl, mModuleMenu, x, y);
}

void KernAmp::AddMenuEntries(IPopupMenu& menu, const std::vector<MenuEntry>& entries, std::vector<IPopupMenu*>& subs)
{
  for (const MenuEntry& e : entries)
  {
    if (e.separatorBefore) menu.AddSeparator();
    if (!e.sub.empty())
    {
      auto* sub = new IPopupMenu(e.label.c_str());
      subs.push_back(sub);
      AddMenuEntries(*sub, e.sub, subs);
      menu.AddItem(e.label.c_str(), sub);
      continue;
    }
    int flags = e.checked ? IPopupMenu::Item::kChecked : IPopupMenu::Item::kNoFlags;
    if (!e.action) flags |= IPopupMenu::Item::kDisabled;
    mMenuActions.push_back(e.action);
    menu.AddItem(new IPopupMenu::Item(e.label.c_str(), flags, (int)mMenuActions.size() - 1));
  }
}

void KernAmp::ShowActionMenu(const std::vector<MenuEntry>& entries, float x, float y)
{
  IGraphics* g = GetUI();
  IControl* panelCtrl = g ? g->GetControlWithTag(kCtrlPanel) : nullptr;
  if (!panelCtrl || entries.empty()) return;
  if (!mUiTest.empty()) { mTestMenu = entries; return; }   // the UI test driver lists and picks it (`menu` / `pick`)
  mMenuActions.clear();
  mActionMenu.Clear();
  std::vector<IPopupMenu*> subs;
  AddMenuEntries(mActionMenu, entries, subs);
  auto choose = [this](IPopupMenu* menu) {
    const IPopupMenu::Item* it = menu->GetChosenItem();
    if (!it) return;
    const int t = it->GetTag();
    if (t < 0 || (size_t)t >= mMenuActions.size() || !mMenuActions[(size_t)t]) return;
    auto act = mMenuActions[(size_t)t];
    act();
    FlushPanelWrites();
    RedrawPanel();
  };
  mActionMenu.SetFunction(choose);
  for (IPopupMenu* s : subs) s->SetFunction(choose);
  g->CreatePopupMenu(*panelCtrl, mActionMenu, x, y);
}

// the rig page's two tabs (soft keys 1 and 2): every filter / sort the firmware lists, the current one ticked
void KernAmp::ShowFilterSortMenu(bool sort)
{
  const auto* l = mRack.Firmware().listEntries(sort ? "SortList" : "FilterList");
  if (!l) return;
  std::vector<MenuEntry> m;
  for (const auto& e : *l)
  {
    if (!sort && !kernamp::RackEngine::FilterSupported(e.first)) continue;
    MenuEntry me;
    me.label = e.second;
    me.checked = (sort ? mRack.RigSort() : mRack.RigFilter()) == e.first;
    const int code = e.first;
    me.action = [this, sort, code] { if (sort) mRack.SetRigSort(code); else mRack.SetRigFilter(code); };
    m.push_back(me);
  }
  float x, y;
  GetUI()->GetMouseDownPoint(x, y);
  ShowActionMenu(m, x, y);
}

// 2026-12-11 (owner: more of the knob / key functions as click menus): the MODE knob, the LCD's signal-chain boxes,
// the TYPE and BROWSE knobs, and right-click on TAP (tempo, host tempo sync, looper).
void KernAmp::MenuRequested(kernamp::RackMenu what, int arg, float x, float y)
{
  using R = kernamp::RackMenu;
  using B = kernamp::RackButton;
  using M = kernamp::Module;
  static const B kChain[9] = {B::StompA, B::StompB, B::StompC, B::StompD, B::Amp, B::X, B::Mod, B::Delay, B::Reverb};
  switch (what)
  {
    case R::Mode:
    {
      static const char* kNames[5] = {"Off", "Tuner", "Browser", "Perform", "Profiler"};
      std::vector<MenuEntry> m;
      for (int i = 0; i < 5; ++i)
      {
        MenuEntry e; e.label = kNames[i]; e.checked = mPanelMode == i;
        e.action = [this, i] { SetMode(i); };
        m.push_back(e);
      }
      ShowActionMenu(m, x, y);
      break;
    }
    case R::Chain:
      if (arg >= 0 && arg < 9) ShowModuleMenu(kChain[arg]);
      break;
    case R::TypeKnob:
    {
      static const M kMods[8] = {M::StompA, M::StompB, M::StompC, M::StompD, M::X, M::Mod, M::Delay, M::Reverb};
      static const B kBtns[8] = {B::StompA, B::StompB, B::StompC, B::StompD, B::X, B::Mod, B::Delay, B::Reverb};
      const M open = mRack.Model().OpenModule();
      for (int i = 0; i < 8; ++i) if (open == kMods[i]) { ShowModuleMenu(kBtns[i]); break; }
      break;
    }
    case R::BrowseKnob:
      if (mPanelMode == 2 && mRack.HaveRig()) RigNameClicked(x, y);
      else if (mPanelMode == 3) ShowPerformMenu(x, y);
      break;
    case R::Store:
    {
      std::vector<MenuEntry> m;
      if (mRack.CanStore())
      {
        MenuEntry a; a.label = "Replace the rig file (old one goes to Trash)"; a.action = [this] { mRack.StoreRig(false); };
        MenuEntry b; b.label = "Store as new rig"; b.action = [this] { mRack.StoreRig(true); };
        MenuEntry c; c.label = "Take a snapshot"; c.action = [this] { mRack.StoreSnapshot(); };
        MenuEntry ab; ab.label = "Compare with the stored rig (A/B)"; ab.separatorBefore = true; ab.checked = mRack.Comparing();
        if (mRack.CanCompare()) ab.action = [this] { mRack.ToggleCompare(); };
        m = {a, b, c, ab};
      }
      else if (mRack.CanStoreSlot())
      {
        MenuEntry a; a.label = "Store into this performance slot"; a.action = [this] { mRack.StoreSlot(); };
        m = {a};
      }
      else { MenuEntry a; a.label = "Nothing to store"; m = {a}; }
      ShowActionMenu(m, x, y);
      break;
    }
    case R::Undo:
    {
      kernamp::PanelModel& pm = mRack.Model();
      MenuEntry u; u.label = "Undo"; if (pm.CanUndo()) u.action = [this] { mRack.HandleButton(B::Undo); };
      MenuEntry r; r.label = "Redo"; if (pm.CanRedo()) r.action = [this] { mRack.HandleButton(B::Redo); };
      // 2026-12-11 (owner, approved point 3): the history, most recent first; choosing a line undoes back to before it
      MenuEntry hist; hist.label = "Undo history";
      {
        const auto lines = mRack.UndoHistory(25);
        for (size_t i = 0; i < lines.size(); ++i)
        {
          MenuEntry h; h.label = lines[i];
          const int steps = (int)i + 1;
          h.action = [this, steps] { mRack.UndoSteps(steps); };
          hist.sub.push_back(h);
        }
        if (hist.sub.empty()) { MenuEntry none; none.label = "(nothing to undo)"; hist.sub.push_back(none); }
      }
      MenuEntry all; all.label = "Undo every change"; all.separatorBefore = true;
      if (pm.CanUndo()) all.action = [this] { for (int i = 0; i < 500 && mRack.Model().CanUndo(); ++i) mRack.Model().Undo(); };
      // approved point 6: A/B compare -- the stored rig against your edits
      MenuEntry ab; ab.label = "Compare with the stored rig (A/B)"; ab.separatorBefore = true; ab.checked = mRack.Comparing();
      if (mRack.CanCompare()) ab.action = [this] { mRack.ToggleCompare(); };
      std::vector<MenuEntry> um = {u, r, hist, all, ab};
      for (const auto& it : kernamp::BuildRigHistoryItems(mRack)) um.push_back(it);   // back / forward through the rigs
      ShowActionMenu(um, x, y);
      break;
    }
    case R::Knob:
    {
      const auto k = (kernamp::RackKnob)arg;
      MenuEntry reset; reset.label = "Reset to the rig's value"; reset.action = [this, k] { mRack.ResetKnob(k); };
      // approved point 2: type a value (the text entry opens over the knob with the value it shows now)
      MenuEntry type; type.label = "Enter value...";
      if (k != kernamp::RackKnob::Type && k != kernamp::RackKnob::Browse)
        type.action = [this, k] {
          std::string label, value;
          if (!mRack.KnobDisplay(k, label, value))
          {
            const char* path = k == kernamp::RackKnob::Gain ? "Stack/Amp/Gain" : k == kernamp::RackKnob::Volume ? "Patch/Volume" : nullptr;
            const int p = k == kernamp::RackKnob::Gain ? kGain : k == kernamp::RackKnob::Volume ? kRigVol : -1;
            if (path && p >= 0) value = mRack.FormatValue(path, (int)std::lround(GetParam(p)->GetNormalized() * 16383.0));
          }
          if (IGraphics* g = GetUI())
            if (auto* panel = dynamic_cast<kernamp::RackPanel*>(g->GetControlWithTag(kCtrlPanel))) panel->BeginKnobText(k, value);
        };
      ShowActionMenu({reset, type}, x, y);
      break;
    }
    case R::Pages:   // right-click on INPUT / OUTPUT / SYSTEM / QUICK
    {
      std::vector<MenuEntry> m = kernamp::BuildPagesMenu(mRack, (B)arg);
      ShowActionMenu(m, x, y);
      break;
    }
    case R::Tap:
    {
      std::vector<MenuEntry> m;
      MenuEntry tap; tap.label = "Tap tempo"; tap.action = [this] { mRack.HandleButton(B::Tap); };
      m.push_back(tap);
      MenuEntry sync; sync.label = "Follow host tempo"; sync.checked = GetParam(kTempoSync)->Bool();
      sync.action = [this] {
        const double v = GetParam(kTempoSync)->Bool() ? 0.0 : 1.0;
        GetParam(kTempoSync)->Set(v);
        SendParameterValueFromUI(kTempoSync, v);
        mRack.SetFollowHostTempo(v != 0.0);
      };
      m.push_back(sync);
      MenuEntry loop; loop.label = "Looper"; loop.separatorBefore = true;
      MenuEntry rec; rec.label = "Record / Play / Overdub"; rec.action = [this] { mRack.HandleMidiCC(81, 127); mRack.HandleMidiCC(81, 0); };   // a short press (held > 0.5 s = long press)
      MenuEntry stop; stop.label = "Stop"; stop.action = [this] { mRack.HandleMidiCC(82, 127); mRack.HandleMidiCC(82, 0); };
      loop.sub = {rec, stop};
      m.push_back(loop);
      ShowActionMenu(m, x, y);
      break;
    }
  }
}

// Round D (2026-12-11, owner): the effect buttons I-IIII (left click), the Morph key (right-click) and the status line.
void KernAmp::ShowEffectButtonMenu(int index, float x, float y)
{
  mTestMenuName = "effect" + std::to_string(index);
  ShowActionMenu(kernamp::BuildEffectButtonMenu(mRack, index), x, y);
}

void KernAmp::ShowMorphMenu(float x, float y)
{
  mTestMenuName = "morph";
  ShowActionMenu(kernamp::BuildMorphMenu(mRack), x, y);
}

// The version label's menu (2026-12-14). "Check for updates" asks GitHub for the latest release of KernAmp (panel/UpdateCheck.h:
// only now, never at start-up); a newer one is offered as a link to its release page, nothing is downloaded or installed here.
void KernAmp::CheckForUpdates()
{
  if (!mUpdate) mUpdate = std::make_unique<kernamp::UpdateChecker>(PLUG_VERSION_STR);
  mUpdateAnnounced = kernamp::UpdateState::Checking;
  mUpdate->Start();
  mRack.ShowKnobValue("Update", "Checking...");
}

void KernAmp::ShowVersionMenu(float x, float y)
{
  mTestMenuName = "version";
  std::vector<MenuEntry> m;
  MenuEntry head;
  head.label = std::string("KernAmp ") + PLUG_VERSION_STR;
  m.push_back(head);
  const kernamp::UpdateStatus s = mUpdate ? mUpdate->Status() : kernamp::UpdateStatus();
  if (s.state != kernamp::UpdateState::Idle)
  {
    MenuEntry st;
    st.label = s.text();
    m.push_back(st);
  }
  MenuEntry check;
  check.label = "Check for updates";
  check.separatorBefore = true;
  if (s.state != kernamp::UpdateState::Checking) check.action = [this] { CheckForUpdates(); };
  m.push_back(check);
  if (s.state == kernamp::UpdateState::Available && !s.url.empty())
  {
    MenuEntry dl;
    dl.label = "Get KernAmp " + s.latest + " (opens the release page)";
    const std::string url = s.url;
    dl.action = [this, url] { if (IGraphics* g = GetUI()) g->OpenURL(url.c_str()); };
    m.push_back(dl);
  }
  MenuEntry page;
  page.label = "Open the releases page";
  const std::string pageUrl = mUpdate ? mUpdate->ReleasesPage() : kernamp::UpdateChecker(PLUG_VERSION_STR).ReleasesPage();
  page.action = [this, pageUrl] { if (IGraphics* g = GetUI()) g->OpenURL(pageUrl.c_str()); };
  m.push_back(page);
  ShowActionMenu(m, x, y);
}

void KernAmp::ShowStatusMenu(float x, float y)
{
  mTestMenuName = "status";
  std::vector<MenuEntry> m;
  std::string line;
  if (IGraphics* g = GetUI())
    if (auto* t = dynamic_cast<ITextControl*>(g->GetControlWithTag(kCtrlStatus))) line = t->GetStr();
  MenuEntry head;
  head.label = line.empty() ? "(no status)" : line;
  m.push_back(head);
  MenuEntry copy;
  copy.label = "Copy this line";
  copy.separatorBefore = true;
  copy.action = [this, line] { if (IGraphics* g = GetUI()) g->SetTextInClipboard(line.c_str()); };
  m.push_back(copy);
  MenuEntry info;
  info.label = "DSP Info";
  info.action = [this] { ToggleDspInfo(); };
  m.push_back(info);
  MenuEntry mgr;
  mgr.label = "Rig Manager";
  mgr.action = [this] { ToggleRigManager(); };
  m.push_back(mgr);
  for (const char* lv : {"docked", "overlay", "hidden"})   // round D2: where the library shows
  {
    MenuEntry e;
    e.label = std::string("Library: ") + (lv[0] == 'd' ? "docked under the rack" : lv[0] == 'o' ? "over the rack (overlay)" : "hidden");
    e.checked = mConfig.libraryView == lv;
    e.separatorBefore = lv[0] == 'd';
    const std::string mode = lv;
    e.action = [this, mode] { SetLibraryView(mode); };
    m.push_back(e);
  }
  MenuEntry live;
  live.label = "Live mode (play 64 frames early)";
  live.checked = GetParam(kLiveMode)->Bool();
  live.action = [this] { ToggleLiveMode(); };
  m.push_back(live);
  MenuEntry thr;
  thr.label = "DSP on its own thread (+1 buffer latency)";
  thr.checked = GetParam(kDspThread)->Bool();
  thr.action = [this] { ToggleDspThread(); };
  m.push_back(thr);
  MenuEntry restart;
  restart.label = "Restart the engine";
  restart.separatorBefore = true;
  restart.action = [this] { RequestRewarm(); };
  m.push_back(restart);
  ShowActionMenu(m, x, y);
}

// BROWSE in PERFORM mode: the 125 performances (five-slot submenus, blocks of 25)
void KernAmp::ShowPerformMenu(float x, float y)
{
  const auto& lib = mRack.Performances();
  std::vector<MenuEntry> top;
  for (size_t block = 0; block < lib.size(); block += 25)
  {
    MenuEntry bm;
    bm.label = std::to_string(block + 1) + "-" + std::to_string(std::min(lib.size(), block + 25));
    for (size_t i = block; i < std::min(lib.size(), block + 25); ++i)
    {
      const auto& p = lib.at(i);
      MenuEntry pe;
      pe.label = std::to_string(i + 1) + "  " + (p.name.empty() ? "(unnamed)" : p.name);
      pe.checked = (int)i == mRack.PerformanceIndex();
      for (int s = 0; s < 5; ++s)
      {
        MenuEntry se;
        se.label = std::to_string(s + 1) + "  " + (p.slots[(size_t)s].name.empty() ? "(empty)" : p.slots[(size_t)s].name);
        se.checked = pe.checked && s == mRack.SlotIndex();
        const int pi = (int)i;
        se.action = [this, pi, s] { mRack.SelectPerformance(pi, s); };
        pe.sub.push_back(se);
      }
      bm.sub.push_back(pe);
    }
    top.push_back(bm);
  }
  ShowActionMenu(top, x, y);
}

void KernAmp::UpdateStatusText()
{
  IGraphics* g = GetUI();
  if (!g) return;
  IControl* c = g->GetControlWithTag(kCtrlStatus);
  if (!c) return;

  const char* msg = "not configured";
  switch (mRack.GetStatus())
  {
    case kernamp::RackEngine::kNotConfigured:
      msg = mConfig.fwDir.empty() ? "not configured -- Import kaos.bin... (your Profiler update file)"
          : mConfig.segDir.empty() ? "not configured -- Segments... (the folder with your DSP segment files)"
                                   : "not configured -- Rig... (choose a rig)";
      break;
    case kernamp::RackEngine::kWarming:
    {
      // The engine is built by the first audio block. No block for a while = no audio at all (2026-11-20, a MacBook:
      // the standalone app's stream had not opened on a mono input, and "loading engine..." stayed forever)
      using clk = std::chrono::steady_clock;
      if (mRack.AudioStarted()) mNoAudioSince = clk::time_point{};
      else if (mNoAudioSince == clk::time_point{}) mNoAudioSince = clk::now();
      const bool noAudio = !mRack.AudioStarted() && clk::now() - mNoAudioSince > std::chrono::seconds(3);
#if defined(APP_API)
      msg = noAudio ? "waiting for audio -- the audio device did not start: check Preferences > Audio" : "loading engine...";
#else
      msg = noAudio ? "waiting for audio from the host" : "loading engine...";
#endif
      break;
    }
    case kernamp::RackEngine::kReady:
      msg = (mHostSampleRate == kDspSampleRate) ? "ready" : mHostRateOn ? "ready (resampled to 44.1 kHz, +2.3 ms)" : "ready (best at 44.1 kHz)";
      break;
    case kernamp::RackEngine::kFailed: msg = "failed to load -- check the firmware/rig paths"; break;
    default: break;
  }
  std::string full = msg;
  // what is loaded: firmware version (the user's update, X/Versions.xml) and the Profiler generation
  const auto& ver = mRack.Firmware().versions();
  const auto vn = ver.find("Version.Number");
  if (vn != ver.end()) full += "   |   OS " + vn->second + " " + mRack.Settings().model;
  if (mRack.GetStatus() == kernamp::RackEngine::kReady)
  {
    // basic performance: share of real time the emulated DSP takes, its instruction rate
    const kernamp::DspInfo d = mRack.GetDspInfo();
    if (d.running)
    {
      char perf[64];
      snprintf(perf, sizeof perf, "   |   DSP %.0f%%  %.0f MIPS", d.load * 100.0, d.mips);
      full += perf;
      if (d.lookahead)   // Live mode: the DSP's own latency, and whether every early sample was final
        full += d.lookaheadMismatches ? "   |   LIVE (check DSP Info: mismatches)" : "   |   LIVE: DSP latency 2.9 ms";
    }
  }
  const std::string& pending = mRack.PendingRig();
  if (!pending.empty()) full += "   |   next rig: " + pending.substr(pending.find_last_of("\\/") + 1);
  if (!mRack.Error().empty()) full += "   |   " + mRack.Error();
  if (!mImportNote.empty()) full += "   |   " + mImportNote;
  if (mRack.HostTempoActive())
  {
    char t[48];
    snprintf(t, sizeof t, "   |   tempo: host %.1f bpm", mRack.TempoBpm());
    full += t;
  }
#ifdef KERNAMP_RIGMANAGER_NET
  if (mRmLink)
  {
    using S = kernamp::RmLink::State;
    switch (mRmLink->GetState())
    {
      case S::Starting: full += "   |   RM: starting (needs a loaded engine)"; break;
      case S::Waiting: full += "   |   RM: waiting for Rig Manager"; break;
      case S::Connected: full += "   |   RM: connected"; break;
      case S::Error: full += "   |   RM: " + mRmLink->LastError(); break;
      default: break;
    }
  }
#endif
  c->As<ITextControl>()->SetStr(full.c_str());
}

// Audio thread, engine ready. Prime once per engine (capture current values without sending, so the
// loaded profile is not overwritten), then push only CHANGED values as single-NRPN SysEx.
void KernAmp::SyncChangedParams(KemperCore& core)
{
  const uint32_t gen = mRack.EngineGeneration();
  if (mPrimedGen != gen) { mParamsPrimed = false; mPrimedGen = gen; }
  for (int p = 0; p < kNumNrpnParams; ++p)
  {
    const int val14 = (p == kCabinet)
      ? (GetParam(p)->Value() > 0.5 ? 1 : 0)
      : (int)std::lround(GetParam(p)->GetNormalized() * 16383.0);

    // A fresh engine has what its rig stream gave it: the rig's own values. A param that differs from those
    // (restored with the project, automated, moved while the engine warmed) is sent now. Before
    // 2026-11-19 priming took the params' current values as "sent", so a project reopened with GAIN at 70 %
    // on a rig stored at 50 % showed 70 % and played 50 %. A param the rig does not have keeps the old
    // rule: not sent until it moves (its default is not a value the rig asked for).
    if (!mParamsPrimed)
    {
      const int rigV = mRigValue[p].load(std::memory_order_relaxed);
      mLastSent[p] = rigV >= 0 ? rigV : val14;
    }
    if (val14 != mLastSent[p])
    {
      uint8_t msg[8];
      EncSingle(msg, kParamNRPN[p], val14);
      core.sendSysEx(msg, 8);
      mLastSent[p] = val14;
    }
  }
  mParamsPrimed = true;
}

// ---- latency reported to the host (2026-12-11, round A) ---------------------------------------------------
// The firmware delays the main output by 193 frames at 44.1 kHz (129 with Live mode), and another host rate adds the
// resampler (HostRate.h). Before this it was all unreported (PLUG_LATENCY 0), so a host could not line KernAmp up with
// other tracks. kernamp::PluginLatencyFrames has the arithmetic (tested in resampler_test, no firmware needed).
int KernAmp::ComputeLatency() const
{
  const int dsp = kernamp::RackEngine::kDspLatencyFrames
                - (GetParam(kLiveMode)->Bool() ? (int)kernamp::RackEngine::kLiveLookahead : 0);
  // the DSP thread (round C) adds one host buffer: the worker's output trails its input by DspPipeline::Latency()
  const int thread = GetParam(kDspThread)->Bool() ? mPipeLatency.load() : 0;
  return kernamp::PluginLatencyFrames(mLatHostRate.load(), kDspSampleRate, dsp, mLatBridgeOn.load(), mLatBridgeFrames.load()) + thread;
}

void KernAmp::UpdateLatency()
{
  const int want = ComputeLatency();
  if (want != GetLatency()) SetLatency(want);   // VST3: restartComponent(kLatencyChanged); the host re-reads it
}

#if IPLUG_DSP

void KernAmp::OnActivate(bool active)
{
  mPipe.Wait();   // the worker (DSP thread) uses the buffers below: nothing may be in flight while they change
  if (active)
  {
    mHostSampleRate = GetSampleRate();
    const double ratio = kDspSampleRate / mHostSampleRate;
    const size_t cap = (size_t)(GetBlockSize() * std::max(1.0, ratio)) + 8;
    mDspIn.assign(cap, 0);
    mDspOutL.assign(cap, 0);
    mDspOutR.assign(cap, 0);
    mDspRet.assign(cap, 0);
    mDspSend.assign(cap, 0);
    mTestBuf.assign((size_t)GetBlockSize() + 8, 0);
    mDspFramesAccum = 0.0;
    // another host rate: the streaming resampler (starts empty: its FIFO holds the head start, see HostRate.h)
    mHostRateOn = mHostRate.Setup(mHostSampleRate, kDspSampleRate, GetBlockSize());
    for (auto* v : {&mHrIn0, &mHrIn1, &mHrOut0, &mHrOut1, &mHrOut2}) v->assign((size_t)GetBlockSize() + 8, 0.0);
    // the latency for this rate, set before processing starts (hosts read it after activation; no restart needed here)
    mLatHostRate.store(mHostSampleRate);
    mLatBridgeOn.store(mHostRateOn);
    mLatBridgeFrames.store(mHostRateOn ? mHostRate.LatencyHostFrames() : 0);
    mPipeLatency.store(GetBlockSize() > 0 ? GetBlockSize() : 1);
    // the DSP thread follows the new block size (already running, or wanted)
    if (mPipeReady.load() || GetParam(kDspThread)->Bool()) StartDspThread();
    mPipeInUse = false;   // the next buffer starts the delay line afresh
    IPlugProcessor::SetLatency(ComputeLatency());
  }
  else
  {
    mRack.Release();                  // the next activation claims and warms again
  }
}

void KernAmp::OnIdle()
{
  if (GetParam(kDspThread)->Bool() && !mPipeReady.load()) StartDspThread();   // turned on by the host (project state)
  UpdateLatency();   // Live mode / DSP thread switched (button, host state, automation of the stored value) -> tell the host
  {   // recent rigs for the rig menu (real files only)
    const std::string& cur = mRack.Settings().rigPath;
    if (cur != mRecentSeen)
    {
      mRecentSeen = cur;
      if (kernamp::RackEngine::IsFilePath(cur))
      {
        mRecentRigs.erase(std::remove(mRecentRigs.begin(), mRecentRigs.end(), cur), mRecentRigs.end());
        mRecentRigs.insert(mRecentRigs.begin(), cur);
        if (mRecentRigs.size() > 8) mRecentRigs.resize(8);
      }
    }
  }
  if (mSpectrumActive.load(std::memory_order_relaxed)) mSender.TransmitData(*this);   // push analyzer data + run the FFT (main thread)
#if IPLUG_EDITOR
  EnforceIrCabinet();
  UpdateStatusText();
  if (mUpdate && mUpdateAnnounced == kernamp::UpdateState::Checking)   // the check finished: say so once on the LCD
  {
    const kernamp::UpdateStatus us = mUpdate->Status();
    if (us.state != kernamp::UpdateState::Checking)
    {
      mUpdateAnnounced = us.state;
      mRack.ShowKnobValue("Update", us.state == kernamp::UpdateState::Available ? us.latest + " available" :
                                    us.state == kernamp::UpdateState::UpToDate ? "Up to date" :
                                    us.state == kernamp::UpdateState::NoRelease ? "No release yet" : "Check failed");
      RedrawPanel();
    }
  }
  SyncPanelFromParams();
  // host tempo -> the panel model (and back over a tempo edited by hand); the DSP already has it
  if (mRack.FollowHostTempo()) FlushPanelWrites();
#ifdef KERNAMP_RIGMANAGER_NET
  // Rig Manager: its parameter writes go into the model (flushed here), its rig loads are applied by
  // mRack.Idle() below; the plugin's own changes are reported back (net/RmLink.h)
  if (mRmLink && mRmLink->Idle(mRack)) FlushPanelWrites();
  UpdateRmLinkButton();   // turned on in another instance: this one went off
#endif
  UpdateLiveButton();     // the host may have restored the parameter
  // MIDI Program Change (stored by ProcessMidiMsg): the rig its MIDI assignment names, or by default the
  // n-th rig in browse order (panel/MidiAssign.h). Loaded like a rig chosen in the browser -- SelectRig,
  // applied by mRack.Idle() just below. Not in PERFORM mode: there the device's program changes pick
  // performance slots, which this plugin does not do yet.
  // MIDI Control Changes (stored by ProcessMidiMsg), in order
  for (uint32_t t = mCcTail.load(std::memory_order_relaxed); t != mCcHead.load(std::memory_order_acquire); ++t)
  {
    const uint16_t m = mCcRing[t % kCcRing];
    mCcTail.store(t + 1, std::memory_order_release);
    HandleMidiCC(m >> 8, m & 0x7f);
  }
  const int program = mPendingProgram.exchange(-1);
  if (program >= 0 && mRack.Mode() != 3)
  {
    const std::string rig = kernamp::RigForProgram(mRack.BrowseFolder(), mRack.BrowseList(), program);
    if (!rig.empty() && rig != mRack.Settings().rigPath) mRack.SelectRig(rig, false);
  }
  // pushes writes the ring had no room for; applies a debounced rig step (BROWSE / RIG keys)
  if (mRack.Idle())
  {
    // a performance slot ("perf:...") is not a file: the config keeps the last rig file
    if (kernamp::RackEngine::IsFilePath(mRack.Settings().rigPath)) mConfig.rigStream = mRack.Settings().rigPath;
    kernamp::SaveConfig(mConfig);
    SeedParamsFromModel(true);
    FlushPanelWrites();   // edits written back by RigBack / RigForward go to the DSP
    RedrawPanel();
  }
  if (mIrAudition)   // an audition lasts as long as the library view is open
  {
    IGraphics* gr = GetUI();
    auto* rv = gr ? dynamic_cast<kernamp::RigManagerView*>(gr->GetControlWithTag(kCtrlRigMgr)) : nullptr;
    if (!rv || rv->IsHidden()) StopIrAudition();
  }
  if (mRack.TakePedalLinksChanged())   // a pedal link toggled on the SYSTEM page: kept like the device keeps it
  {
    mConfig.pedalLinks = mRack.PedalLinks();
    kernamp::SaveConfig(mConfig);
    RedrawPanel();   // the partner of the toggled link may have gone off
  }
  if (mRack.TakeRedraw()) RedrawPanel();   // e.g. a notice on the LCD timed out
  if (mRack.TakeProfileChanged()) { SeedParamsFromModel(true); RedrawPanel(); }   // a new profile's amp values
  if (!mUiTest.empty()) RunUiTestStep();
#endif
}

void KernAmp::ProcessMidiMsg(const IMidiMsg& msg)
{
  // audio thread: nothing but the hand-off (the last program wins if several arrive between idle ticks)
  if (msg.StatusMsg() == IMidiMsg::kProgramChange) mPendingProgram.store(msg.Program(), std::memory_order_relaxed);
  else if (msg.StatusMsg() == IMidiMsg::kControlChange)
  {
    const uint32_t h = mCcHead.load(std::memory_order_relaxed);
    if (h - mCcTail.load(std::memory_order_acquire) < kCcRing)
    {
      mCcRing[h % kCcRing] = (uint16_t)(((msg.mData1 & 0x7f) << 8) | (msg.mData2 & 0x7f));
      mCcHead.store(h + 1, std::memory_order_release);
    }
  }
}

// A Control Change from a floorboard / the host (UI thread, in order). The device's CC map (RackEngine::HandleMidiCC),
// its NRPN (CC 99/98 address, then 6 + 38, or 119 with a 7-bit value), and the two that are the plug-in's: 31 opens /
// closes the tuner (the mode knob), 72 is GAIN (a host parameter, so the host sees it move). All MIDI channels (the
// device's default, OMNI).
void KernAmp::HandleMidiCC(int cc, int v)
{
  switch (cc)
  {
    case 99: mNrpnMsb = v; return;
    case 98: mNrpnLsb = v; return;
    case 6: mNrpnValMsb = v; return;
    case 38: case 119:
      if (mNrpnMsb >= 0 && mNrpnLsb >= 0)
        mRack.HandleMidiNrpn(mNrpnMsb * 128 + mNrpnLsb, cc == 38 ? mNrpnValMsb * 128 + v : kernamp::RackEngine::Midi7To14(v));
      break;
    case 31:   // 1 opens the tuner, 0 closes it (back to the mode it came from)
      if (v != 0 && mPanelMode != 1) { mModeBeforeTuner = mPanelMode; SetMode(1); }
      else if (v == 0 && mPanelMode == 1) SetMode(mModeBeforeTuner > 0 ? mModeBeforeTuner : 2);
      return;
    case 72:
    {
      const double norm = kernamp::RackEngine::Midi7To14(v) / 16383.0;
      GetParam(kGain)->SetNormalized(norm);
      SendParameterValueFromUI(kGain, norm);
      SyncPanelFromParams();
      mRack.ShowKnobValue("Gain", mRack.FormatValue("Stack/Amp/Gain", (int)std::lround(norm * 16383.0)));
      break;
    }
    default:
      if (!mRack.HandleMidiCC(cc, v)) return;
      break;
  }
  FlushPanelWrites();
  RedrawPanel();
}

// Bypass (round D3): the block is processed as always (the DSP keeps running, its state stays warm), then the output is crossfaded
// to the dry input over about 5 ms. The dry input is copied first: a host may process in place.
void KernAmp::ProcessBlock(sample** inputs, sample** outputs, int nFrames)
{
  const bool by = GetParam(kBypass)->Bool();
  const bool fade = by || mBypassGain > 0.f;
  const int nIn0 = NInChansConnected();
  const int n = std::min(nFrames, (int)mBypassDry.size());
  if (fade)
    for (int s = 0; s < n; ++s) mBypassDry[(size_t)s] = nIn0 > 0 ? inputs[0][s] : (sample)0;
  ProcessBlockMain(inputs, outputs, nFrames);
  if (!fade) return;
  const int nOut0 = NOutChansConnected();
  const float step = (float)(1.0 / std::max(1.0, 0.005 * (mHostSampleRate > 1.0 ? mHostSampleRate : 48000.0)));
  for (int s = 0; s < n; ++s)
  {
    mBypassGain = by ? std::min(1.f, mBypassGain + step) : std::max(0.f, mBypassGain - step);
    for (int c = 0; c < nOut0; ++c) outputs[c][s] = outputs[c][s] * (sample)(1.f - mBypassGain) + mBypassDry[(size_t)s] * (sample)mBypassGain;
  }
}

void KernAmp::ProcessBlockMain(sample** inputs, sample** outputs, int nFrames)
{
  const int nOut = NOutChansConnected();
  const int nIn = NInChansConnected();

  // KERNAMP_TESTINPUT: a looped file replaces the input (test driver only; buffer from OnActivate)
  if (!mTestInput.empty() && (int)mTestBuf.size() >= nFrames)
  {
    for (int s = 0; s < nFrames; ++s)
    {
      mTestBuf[(size_t)s] = (sample)mTestInput[mTestInputPos];
      if (++mTestInputPos >= mTestInput.size()) mTestInputPos = 0;
    }
    mTestIn[0] = mTestBuf.data();
    mTestIn[1] = nIn > 1 ? inputs[1] : nullptr;   // the Return stays the host's
    inputs = mTestIn;
  }

  BlockCtx ctx;
  ctx.nIn = nIn;
  ctx.nOut = nOut;
#if !defined(APP_API)
  ctx.tempo = GetTempo();
  ctx.ppq = GetPPQPos();
  ctx.running = GetTransportIsRunning();
#endif
  ctx.offline = GetRenderingOffline();

  // DSP thread (round C, off by default): the buffer goes to this instance's worker, the result of the previous buffer
  // comes back (DspPipeline.h: exactly mPipe.Latency() frames late, reported to the host). Switching it on starts with
  // that many frames of silence, switching it off drops them (the output steps once, as with Live mode).
  const bool thread = mPipeReady.load(std::memory_order_acquire) && GetParam(kDspThread)->Bool() && nFrames <= mPipe.Latency();
  if (thread)
  {
    if (!mPipeInUse) { mPipe.ResetFifo(); mPipeInUse = true; }
    mPipe.Process(inputs, outputs, nFrames, ctx);
    return;
  }
  if (mPipeInUse) { mPipe.Wait(); mPipeInUse = false; }   // the worker's last buffer must be done before rendering here
  ProcessBlockDirect(inputs, outputs, nFrames, ctx);
}

void KernAmp::ProcessBlockDirect(sample** inputs, sample** outputs, int nFrames, const BlockCtx& ctx)
{
  const int nOut = ctx.nOut;
  const int nIn = ctx.nIn;

  // RackEngine: claims + warms the engine on the first block after a (re)configure; while it warms, or
  // when another instance owns the engine, there is no core and we output silence. EndBlock must run
  // on every path (the guard), since teardown waits for in-flight blocks.
  struct BlockGuard { kernamp::RackEngine& r; ~BlockGuard() { r.EndBlock(); } } blockGuard{mRack};
  mRack.FeedInput(nIn > 0 ? inputs[0] : nullptr, nFrames, mHostSampleRate);   // tuner (only while tuning)
  // mode knob at OFF: the device is off -- silence (runs before EndBlock: declared after blockGuard)
  struct OffGuard { kernamp::RackEngine& r; sample** o; int nc, nf; ~OffGuard() {
    if (r.Mode() == 0) for (int c = 0; c < nc; ++c) for (int s = 0; s < nf; ++s) o[c][s] = (sample)0; } }
    offGuard{mRack, outputs, nOut, nFrames};
  // Host tempo for the rig tempo and the TAP light. The standalone app has no host: its "tempo" is a fixed
  // default, so it keeps the rig's tempo.
#if defined(APP_API)
  mRack.SetFollowHostTempo(false);
#else
  mRack.SetFollowHostTempo(GetParam(kTempoSync)->Bool());
  mRack.SetHostTime(ctx.tempo, ctx.ppq, ctx.running);
#endif
  mRack.SetLiveMode(GetParam(kLiveMode)->Bool());   // the setting the next engine warms with
  KemperCore* core = mRack.BeginBlock(ctx.offline);
  if (!core)
  {
    for (int c = 0; c < nOut; ++c)
      for (int s = 0; s < nFrames; ++s)
        outputs[c][s] = (sample)0;
    FeedAnalyzer(inputs, outputs, nIn, nFrames);
    return;
  }

  // Live mode: the main output 64 frames early, switched at once (RackEngine::SetLiveMode)
  core->setOutputLookahead(GetParam(kLiveMode)->Bool() ? kernamp::RackEngine::kLiveLookahead : 0);

  // Push any changed knob/automation values + queued panel NRPNs into the engine (live).
  SyncChangedParams(*core);
  mRack.DrainWrites(*core);
  mRack.SendHostTempo(*core);   // after the panel's writes: the host tempo wins over a stale one in the ring

  const double outGain = DBToAmp(GetParam(kOutputGain)->Value());
  // PROFILER mode: input R is the Return from the reference amp, output R the Send to it (stereo I/O kept:
  // an extra bus would change the plug-in's layout in existing projects)
  const bool profIo = mRack.ProfilingIo();
  // KERNAMP_PROFLOOP (test driver): the Send of the previous block comes back as the Return -- a perfect
  // cable from output R to input R, through the host-rate path (resampling included)
  static const bool kProfLoop = getenv("KERNAMP_PROFLOOP") != nullptr;
  if ((int)mLoopBuf.size() < nFrames) mLoopBuf.assign((size_t)nFrames, (sample)0);
  const sample* retIn = !profIo ? nullptr : kProfLoop ? mLoopBuf.data() : (nIn > 1 ? inputs[1] : nullptr);
  const bool native = std::fabs(mHostSampleRate - kDspSampleRate) < 1.0;

  if (native)
  {
    // 1:1 fast path (the tested configuration).
    for (int s = 0; s < nFrames; ++s)
      mDspIn[s] = ToDsp24(nIn > 0 ? inputs[0][s] : (sample)0);
    if (profIo)
      for (int s = 0; s < nFrames; ++s)
        mDspRet[s] = ToDsp24(retIn ? retIn[s] : (sample)0);

    core->setProfilingIo(profIo ? mDspRet.data() : nullptr, profIo ? mDspSend.data() : nullptr);
    core->renderBlock(mDspIn.data(), mDspOutL.data(), mDspOutR.data(), (size_t)nFrames);
    mRack.AfterRender(*core);
    if (profIo) mRack.MeterProfilingIo(mDspSend.data(), mDspRet.data(), (size_t)nFrames);

    for (int s = 0; s < nFrames; ++s)
    {
      const sample l = FromDsp24(mDspOutL[s], outGain);
      const sample r = FromDsp24(mDspOutR[s], outGain);
      if (nOut > 0) outputs[0][s] = l;
      for (int c = 1; c < nOut; ++c) outputs[c][s] = r;
      // PROFILER: output R is the Send to the reference amp, at the DSP's own level (no output trim)
      if (profIo)
      {
        const sample snd = FromDsp24(mDspSend[s], 1.0);
        mLoopBuf[(size_t)s] = snd;
        if (nOut > 1) outputs[1][s] = snd;
      }
    }
    if (!profIo) ApplyIr(outputs, nOut, nFrames);   // PROFILER mode: output R is the Send, no cabinet to replace
    AccumulateOutput(outputs, nOut, nFrames);
    FeedAnalyzer(inputs, outputs, nIn, nFrames);
    return;
  }

  // Another host rate: the streaming polyphase resampler, in (guitar, Return) and out (L, R, Send) -- HostRate.h
  if (mHostRateOn)
  {
    if ((int)mHrIn0.size() < nFrames)   // a host block above GetBlockSize(): allowed by nothing, but cheap to survive
      for (auto* v : {&mHrIn0, &mHrIn1, &mHrOut0, &mHrOut1, &mHrOut2}) v->assign((size_t)nFrames, 0.0);
    for (int s = 0; s < nFrames; ++s)
    {
      mHrIn0[(size_t)s] = nIn > 0 ? (double)inputs[0][s] : 0.0;
      mHrIn1[(size_t)s] = (profIo && retIn) ? (double)retIn[s] : 0.0;
    }
    auto render = [&](const double* i0, const double* i1, int k, double* o0, double* o1, double* o2)
    {
      if ((size_t)k > mDspIn.size()) { mDspIn.resize((size_t)k); mDspOutL.resize((size_t)k); mDspOutR.resize((size_t)k); mDspRet.resize((size_t)k); mDspSend.resize((size_t)k); }
      for (int j = 0; j < k; ++j)
      {
        mDspIn[(size_t)j] = ToDsp24(i0[j]);
        if (profIo) mDspRet[(size_t)j] = ToDsp24(i1[j]);
      }
      core->setProfilingIo(profIo ? mDspRet.data() : nullptr, profIo ? mDspSend.data() : nullptr);
      if (k > 0) core->renderBlock(mDspIn.data(), mDspOutL.data(), mDspOutR.data(), (size_t)k);   // k can be 0 for a tiny host block
      mRack.AfterRender(*core);
      if (profIo && k > 0) mRack.MeterProfilingIo(mDspSend.data(), mDspRet.data(), (size_t)k);
      for (int j = 0; j < k; ++j)
      {
        o0[j] = (double)mDspOutL[(size_t)j];
        o1[j] = (double)mDspOutR[(size_t)j];
        o2[j] = profIo ? (double)mDspSend[(size_t)j] : 0.0;
      }
    };
    mHostRate.Process(mHrIn0.data(), mHrIn1.data(), nFrames, mHrOut0.data(), mHrOut1.data(), mHrOut2.data(), render);
    for (int s = 0; s < nFrames; ++s)
    {
      const sample l = (sample)(mHrOut0[(size_t)s] / k24BitScale * outGain);
      const sample r = (sample)(mHrOut1[(size_t)s] / k24BitScale * outGain);
      if (nOut > 0) outputs[0][s] = l;
      for (int c = 1; c < nOut; ++c) outputs[c][s] = r;
      if (profIo)
      {
        const sample snd = (sample)(mHrOut2[(size_t)s] / k24BitScale);   // the Send at the DSP's own level, as at 44.1 kHz
        mLoopBuf[(size_t)s] = snd;
        if (nOut > 1) outputs[1][s] = snd;
      }
    }
    if (!profIo) ApplyIr(outputs, nOut, nFrames);
    AccumulateOutput(outputs, nOut, nFrames);
    if (mSpectrumActive.load(std::memory_order_relaxed)) mSender.ProcessBlock(outputs, nFrames, kCtrlSpectrum, nOut);
    return;
  }

  // A host rate with no small integer ratio to 44.1 kHz: block-local linear resample (the old v0 path; aliases and
  // glitches at block boundaries, see HostRate.h -- kept only so such a host still gets sound).
  mDspFramesAccum += nFrames * (kDspSampleRate / mHostSampleRate);
  int k = (int)std::floor(mDspFramesAccum);
  mDspFramesAccum -= k;
  if (k < 1) k = 1;
  if ((size_t)k > mDspIn.size()) { mDspIn.resize(k); mDspOutL.resize(k); mDspOutR.resize(k); mDspRet.resize(k); mDspSend.resize(k); }

  // host input (nFrames) -> dsp input (k)
  for (int j = 0; j < k; ++j)
  {
    double sp = (j + 0.5) * (double)nFrames / (double)k - 0.5;
    int i0 = (int)std::floor(sp);
    double frac = sp - i0;
    int i1 = i0 + 1;
    i0 = std::clamp(i0, 0, nFrames - 1);
    i1 = std::clamp(i1, 0, nFrames - 1);
    const sample a = nIn > 0 ? inputs[0][i0] : (sample)0;
    const sample b = nIn > 0 ? inputs[0][i1] : (sample)0;
    mDspIn[j] = ToDsp24(a + (b - a) * frac);
    if (profIo)
    {
      const sample ra = retIn ? retIn[i0] : (sample)0;
      const sample rb = retIn ? retIn[i1] : (sample)0;
      mDspRet[j] = ToDsp24(ra + (rb - ra) * frac);
    }
  }

  core->setProfilingIo(profIo ? mDspRet.data() : nullptr, profIo ? mDspSend.data() : nullptr);
  core->renderBlock(mDspIn.data(), mDspOutL.data(), mDspOutR.data(), (size_t)k);
  mRack.AfterRender(*core);
  if (profIo) mRack.MeterProfilingIo(mDspSend.data(), mDspRet.data(), (size_t)k);

  // dsp output (k) -> host output (nFrames)
  for (int s = 0; s < nFrames; ++s)
  {
    double dp = (s + 0.5) * (double)k / (double)nFrames - 0.5;
    int i0 = (int)std::floor(dp);
    double frac = dp - i0;
    int i1 = i0 + 1;
    i0 = std::clamp(i0, 0, k - 1);
    i1 = std::clamp(i1, 0, k - 1);
    const sample l = FromDsp24((int32_t)(mDspOutL[i0] + (mDspOutL[i1] - mDspOutL[i0]) * frac), outGain);
    const sample r = FromDsp24((int32_t)(mDspOutR[i0] + (mDspOutR[i1] - mDspOutR[i0]) * frac), outGain);
    if (nOut > 0) outputs[0][s] = l;
    for (int c = 1; c < nOut; ++c) outputs[c][s] = r;
    if (profIo)
    {
      const sample snd = FromDsp24((int32_t)(mDspSend[i0] + (mDspSend[i1] - mDspSend[i0]) * frac), 1.0);
      mLoopBuf[(size_t)s] = snd;
      if (nOut > 1) outputs[1][s] = snd;
    }
  }
  if (!profIo) ApplyIr(outputs, nOut, nFrames);
  AccumulateOutput(outputs, nOut, nFrames);
  if (mSpectrumActive.load(std::memory_order_relaxed)) mSender.ProcessBlock(outputs, nFrames, kCtrlSpectrum, nOut);
}

// Feed the analyzer with dry input (ch0) overlaid against amp output (ch1) for comparison.
void KernAmp::FeedAnalyzer(sample** inputs, sample** outputs, int nIn, int nFrames)
{
  sample* viz[2] = { (nIn > 0 && inputs && inputs[0]) ? inputs[0] : outputs[0], outputs[0] };
  if (mSpectrumActive.load(std::memory_order_relaxed)) mSender.ProcessBlock(viz, nFrames, kCtrlSpectrum, 2);
}

// Spectrum analyzer plumbing (mirrors the iPlug2 IPlugVisualizer example).
void KernAmp::SyncSpectrumUI()
{
  auto sr = GetSampleRate();
  auto fftSize = mSender.GetFFTSize();
  auto overlap = mSender.GetOverlap();
  auto windowType = static_cast<int>(mSender.GetWindowType());
  SendControlMsgFromDelegate(kCtrlSpectrum, IVSpectrumAnalyzerControl<>::kMsgTagSampleRate, sizeof(double), &sr);
  SendControlMsgFromDelegate(kCtrlSpectrum, IVSpectrumAnalyzerControl<>::kMsgTagFFTSize, sizeof(int), &fftSize);
  SendControlMsgFromDelegate(kCtrlSpectrum, IVSpectrumAnalyzerControl<>::kMsgTagOverlap, sizeof(int), &overlap);
  SendControlMsgFromDelegate(kCtrlSpectrum, IVSpectrumAnalyzerControl<>::kMsgTagWindowType, sizeof(int), &windowType);
}

bool KernAmp::OnMessage(int msgTag, int ctrlTag, int dataSize, const void* pData)
{
  if (msgTag == IVSpectrumAnalyzerControl<>::kMsgTagFFTSize)
  {
    mSender.SetFFTSize(*reinterpret_cast<const int*>(pData));
    return true;
  }
  if (msgTag == IVSpectrumAnalyzerControl<>::kMsgTagOverlap)
  {
    mSender.SetFFTSizeAndOverlap(mSender.GetFFTSize(), *reinterpret_cast<const int*>(pData));
    return true;
  }
  if (msgTag == IVSpectrumAnalyzerControl<>::kMsgTagWindowType)
  {
    mSender.SetWindowType(static_cast<ISpectrumSender<2>::EWindowType>(*reinterpret_cast<const int*>(pData)));
    return true;
  }
  return false;
}

void KernAmp::OnUIOpen()
{
  SyncSpectrumUI();
}

// ---- test driver ---------------------------------------------------------------

void KernAmp::AccumulateOutput(sample** outputs, int nOut, int nFrames)
{
  if (mUiTest.empty() || nOut < 1) return;   // only the test driver reads these
  double e = 0.0;
  for (int s = 0; s < nFrames; ++s) e += (double)outputs[0][s] * outputs[0][s];
  mOutSumSq.store(mOutSumSq.load(std::memory_order_relaxed) + e, std::memory_order_relaxed);   // single writer
  mOutFrames.store(mOutFrames.load(std::memory_order_relaxed) + nFrames, std::memory_order_relaxed);
}

void KernAmp::DumpUiTestState(const std::string& name)
{
  static double lastE = 0.0;
  static long lastN = 0;
  const double e = mOutSumSq.load(), de = e - lastE;
  const long n = mOutFrames.load(), dn = n - lastN;
  lastE = e;
  lastN = n;
  std::ofstream o(mUiTestDir + name + ".txt");
  const kernamp::PanelState& st = mRack.Model().State();
  const kernamp::LcdState& L = st.lcd;
  o << "status " << mRack.GetStatus() << "\nerror " << mRack.Error() << "\nrig " << mRack.Settings().rigPath << "\n";
  {
    const kernamp::DspInfo di = mRack.GetDspInfo();
    o << "live " << di.lookahead << " mismatches " << di.lookaheadMismatches << " load " << di.load << "\n";
    o << "latency " << GetLatency() << " reported to the host (host rate " << mHostSampleRate << ")\n";
    o << "dspthread " << (GetParam(kDspThread)->Bool() ? 1 : 0) << " ready " << (mPipeReady.load() ? 1 : 0) << " in use " << (mPipeInUse ? 1 : 0)
      << " adds " << mPipeLatency.load() << " frames\n";   // round C
  }
  o << "lcd.home " << L.home << "\nlcd.message " << L.message << "\nlcd.title " << L.title << "\nlcd.subtitle " << L.subtitle
    << "\nlcd.info " << L.info1 << " | " << L.info2 << "\n";
  o << "lcd.popup " << (L.popup ? L.popupLabel + " = " + L.popupValue : std::string()) << "\n";
  o << "looper " << mRack.LooperState() << "\n";   // the DSP's looper state (RackEngine::LooperState)
  for (int i = 0; i < 4; ++i) {
    const auto led = mRack.EffectButtonLed(i);
    char c[16];
    snprintf(c, sizeof c, "%06X", (unsigned)led.rgb);
    o << "fx.led" << i << " " << led.on << " " << c << "\n";
  }
  o << "fx.page " << mRack.EffectButtonPage() << "\n";
  {
    IGraphics* gr = GetUI();
    auto* pn = gr ? dynamic_cast<kernamp::RackPanel*>(gr->GetControlWithTag(kCtrlPanel)) : nullptr;
    o << "tooltip " << (pn ? pn->TooltipShown() : std::string()) << "\n";
  }
  o << "cab.switch " << (GetParam(kCabinet)->Value() > 0.5 ? 1 : 0) << " comparing " << (mRack.Comparing() ? 1 : 0) << "\n";
  o << "ir.active " << ActiveIr() << "\nir.audition " << (mIrAudition ? "1 " + mIrAuditionBase : std::string("0")) << "\nir.state " << IrForState() << "\n";
  {
    IGraphics* gr = GetUI();
    auto* rv = gr ? dynamic_cast<kernamp::RigManagerView*>(gr->GetControlWithTag(kCtrlRigMgr)) : nullptr;
    if (rv) {
      o << "window " << gr->Width() << " " << gr->Height() << " scale " << gr->GetDrawScale() << " design " << DesignHeight() << "\n";
      o << "lib.view " << mConfig.libraryView << " shown " << (rv->IsHidden() ? 0 : 1) << "\n";
      o << "lib.part mode " << rv->PartMode() << " entries " << rv->PartCount() << " rows " << rv->PartRowCount() << "\n";
      for (int i = 0; i < rv->PartRowCount() && i < 40; ++i)
        if (const auto* e = rv->PartRow(i)) o << "lib.part.row " << e->name << " | " << e->manufacturer << " | " << e->model << " | used " << e->usedIn << "\n";
    }
    if (auto* cv = gr ? dynamic_cast<kernamp::SignalChainView*>(gr->GetControlWithTag(kCtrlChain)) : nullptr) {
      o << "dock.tab " << (mDockTab == 1 ? "chain" : "library") << " mode " << mConfig.libraryView << " overlayOpen " << (mOverlayOpen ? 1 : 0)
        << " chainShown " << (cv->IsHidden() ? 0 : 1) << " bypass " << (GetParam(kBypass)->Bool() ? 1 : 0) << " bypassGain " << mBypassGain
        << " zoom " << kernamp::ZoomStepFromScale(mConfig.uiScale) << " out " << GetParam(kOutputGain)->Value() << "\n";
      if (auto* bv = dynamic_cast<kernamp::DockBarView*>(gr->GetControlWithTag(kCtrlDockBar))) {
        const kernamp::BarState bs = bv->Current();
        o << "bar.rig " << bs.rigNumber << " | " << bs.rigName << (bs.edited ? " *" : "") << " fav " << bs.favourite << " undo " << bs.canUndo << "/" << bs.canRedo
          << " readout " << bs.readout << "\n";
        const kernamp::DockLayout dl = bv->Layout();
        for (int i = 0; i < (int)kernamp::BarItem::Count; ++i) o << "bar.item " << kernamp::BarItemName((kernamp::BarItem)i) << " " << (int)dl.item[(size_t)i].l << " " << (int)dl.item[(size_t)i].r << " " << (int)dl.item[(size_t)i].t << "\n";
        o << "bar.tabs " << (int)dl.tab[0].l << " " << (int)dl.tab[1].l << " modes " << (int)dl.mode[0].l << " " << (int)dl.mode[1].l << " " << (int)dl.mode[2].l << " row " << (int)dl.tabRow.t << "\n";
      }
      o << cv->Describe();
    }
    if (rv) { o << "rm.note " << rv->Note() << "\nrm.rows " << rv->RigRowCount() << "\n"; for (int i = 0; i < rv->RigRowCount() && i < 40; ++i) o << "rm.row " << rv->RigRowPath(i) << "\n"; }
  }
  o << "rig.back " << mRack.RigBackCount() << " rig.fwd " << mRack.RigForwardCount() << "\n";
  o << "morph " << (mRack.MorphHasTargets() ? 1 : 0) << " " << (mRack.MorphMomentary() ? "held" : "toggle") << "\n";
  for (int i = 0; i < 4; ++i) o << "lcd.soft" << i << " " << L.softButton[(size_t)i] << (L.softButtonOn[(size_t)i] ? " [on]" : "") << "\n";
  for (int i = 0; i < 9; ++i) o << "lcd.chain" << i << " " << L.chainTag[(size_t)i] << (L.chainOn[(size_t)i] ? " [on]" : "") << "\n";
  for (int i = 0; i < 4; ++i) o << "lcd.knob" << i << " " << L.knobLabel[(size_t)i] << " = " << L.knobValue[(size_t)i] << "\n";
  static const char* mods[] = {"input", "a", "b", "c", "d", "amp", "eq", "cab", "x", "mod", "delay", "reverb", "output", "rig", "system", "quick"};
  for (int m = 0; m < (int)kernamp::Module::Count; ++m)
    if (st.moduleLed[(size_t)m].on) { char c[16]; snprintf(c, sizeof c, "%06X", st.moduleLed[(size_t)m].rgb); o << "led " << mods[m] << " " << c << "\n"; }
  for (int k = 0; k < (int)kernamp::RackKnob::Count; ++k) o << "knob" << k << " " << KnobValue((kernamp::RackKnob)k) << "\n";
  o << "mode " << mPanelMode << "\n";
  o << "gain.model " << mRack.Model().Value(kParamNRPN[kGain], -1) << "\ngain.param " << std::lround(GetParam(kGain)->GetNormalized() * 16383.0)
    << "\ngain.led " << st.gain << "\n";
  o << "audio.frames " << dn << "\naudio.rms_db " << (dn > 0 ? 10.0 * std::log10(de / dn + 1e-30) : -999.0) << "\n";
  o << "nrpn.sent " << mNrpnSent.load() << "\nnrpn.last " << mLastNrpn.load() << " " << mLastNrpnValue.load() << "\n";
}

void KernAmp::RunUiTestStep()
{
  if (mUiTestPos >= mUiTest.size() || std::chrono::steady_clock::now() < mUiTestNext) return;
  IGraphics* g = GetUI();
  auto* panel = g ? dynamic_cast<kernamp::RackPanel*>(g->GetControlWithTag(kCtrlPanel)) : nullptr;
  if (!panel) return;
  std::istringstream in(mUiTest[mUiTestPos++]);
  std::string cmd;
  in >> cmd;
  float x = 0, y = 0, d = 0;
  int ms = 150;   // default pause between steps
  IMouseMod mod;
  // clicks go to the rig manager while it is open (it lies over the panel), else to the panel
  auto* rigMgr = dynamic_cast<kernamp::RigManagerView*>(g->GetControlWithTag(kCtrlRigMgr));
  IControl* dspInfo = g->GetControlWithTag(kCtrlDspInfo);
  // docked (round D2): the library lies below the rack, mouse steps go by their y (>= PLUG_HEIGHT = the library, in window units);
  // overlay: it lies over the panel while it is open
  // round D3: the dock's header (bar + tab row) is below the rack in every mode, the content (library or Signal Chain, by the tab)
  // below it while docked
  auto* chainView = dynamic_cast<kernamp::SignalChainView*>(g->GetControlWithTag(kCtrlChain));
  auto* barView = dynamic_cast<kernamp::DockBarView*>(g->GetControlWithTag(kCtrlDockBar));
  const bool docked = mConfig.libraryView == "docked";
  IControl* dockContent = mDockTab == 1 ? static_cast<IControl*>(chainView) : static_cast<IControl*>(rigMgr);
  IControl* target = docked ? static_cast<IControl*>(panel)
                     : rigMgr && !rigMgr->IsHidden() ? static_cast<IControl*>(rigMgr)
                     : chainView && !chainView->IsHidden() ? static_cast<IControl*>(chainView)
                     : dspInfo && !dspInfo->IsHidden() ? dspInfo : static_cast<IControl*>(panel);
  auto mouseTarget = [&](float yy) -> IControl* {
    if (yy >= (float)PLUG_HEIGHT && barView) {
      if (yy < (float)PLUG_HEIGHT + kDockHeaderH) return barView;
      if (docked && dockContent) return dockContent;
    }
    return target;
  };
  if (cmd == "click") { in >> x >> y; IControl* t = mouseTarget(y); t->OnMouseDown(x, y, mod); t->OnMouseUp(x, y, mod); }
  else if (cmd == "rclick") { in >> x >> y; mod.R = true; IControl* t = mouseTarget(y); t->OnMouseDown(x, y, mod); t->OnMouseUp(x, y, mod); }   // right click (menus)
  else if (cmd == "hover") { in >> x >> y; panel->ForceTooltip(x, y); }                // the tooltip bubble as it shows after the delay
  else if (cmd == "morphmenu") { ShowMorphMenu(0, 0); }                 // the bottom bar's menus (no mouse hit-test: they are IControls outside the panel)
  else if (cmd == "statusmenu") { ShowStatusMenu(0, 0); }
  else if (cmd == "fxmenu") { int i = 0; in >> i; ShowEffectButtonMenu(i, 0, 0); }
  else if (cmd == "menu")   // menu [name]: writes the last native menu's entries (mTestMenu) to <name>.txt (default menu.txt): one line each
  {
    std::string n; in >> n;
    std::ofstream o(mUiTestDir + (n.empty() ? "menu" : n) + ".txt");
    o << "menu " << mTestMenuName << "\n" << kernamp::MenuToText(mTestMenu);
  }
  else if (cmd == "pick")   // runs the entry with this label (exact, else prefix), as a click in the native menu would
  {
    std::string label;
    std::getline(in >> std::ws, label);
    const kernamp::MenuItem* it = kernamp::FindMenuItem(mTestMenu, label);
    std::ofstream(mUiTestDir + "pick.txt") << (it ? "ok " + it->label : "none " + label) << "\n";
    if (it && it->action) { auto act = it->action; mTestMenu.clear(); act(); FlushPanelWrites(); RedrawPanel(); }
  }
  else if (cmd == "rigback") { mRack.RigBack(1); }     // the UNDO key / menu with nothing left to undo on the panel
  else if (cmd == "rigfwd") { mRack.RigForward(1); }
  else if (cmd == "irfolder") { std::string p; std::getline(in >> std::ws, p); if (rigMgr) rigMgr->TestSelectIrFolder(p); }
  else if (cmd == "audition") { int r = 0; in >> r; if (rigMgr) rigMgr->TestAuditionRow(r); }   // the Audition button / Space on an IR row
  else if (cmd == "irload") { int r = 0; in >> r; if (rigMgr) rigMgr->TestLoadIrRow(r); }       // a click on an IR row
  else if (cmd == "irstop") { StopIrAudition(); }
  else if (cmd == "rmaddfolder") { std::string p; std::getline(in >> std::ws, p); if (rigMgr) rigMgr->TestAddFolder(p); }   // "Add Folder..." with a path
  else if (cmd == "rmfolder") { std::string p; std::getline(in >> std::ws, p); if (rigMgr) rigMgr->TestSelectFolder(p); }    // a click on a folder
  else if (cmd == "treeclick") { std::string l; std::getline(in >> std::ws, l); if (rigMgr && !rigMgr->TestClickTree(l)) mRack.ShowKnobValue("treeclick", "no row " + l); }
  else if (cmd == "irclear") { SetIr(""); }   // the "Kemper Cabinet" button
  else if (cmd == "rmdrag")   // rmdrag <row> [alt] <folder>: drag a list row onto a folder in the tree (Alt = copy)
  {
    int row = 0; std::string w, p;
    in >> row >> w;
    bool alt = w == "alt";
    if (alt) in >> w;
    std::getline(in, p);
    p = w + p;
    const bool ok = rigMgr && rigMgr->TestDrag(row, p, alt);
    std::ofstream(mUiTestDir + "rmdrag.txt") << (ok ? "ok" : "not on screen") << "\n";
  }
  else if (cmd == "dock")   // dock tab library|chain, dock mode docked|overlay|hidden, dock bar <item> (a click on the bar's item), dock fold
  {
    std::string what, arg;
    in >> what >> arg;
    if (what == "tab") SetDockTab(arg == "chain" ? 1 : 0);
    else if (what == "mode") SetLibraryView(arg);
    else if (what == "fold") ToggleFold();
    else if (what == "bar" && barView)
    {
      for (int i = 0; i < (int)kernamp::BarItem::Count; ++i)
        if (arg == kernamp::BarItemName((kernamp::BarItem)i))
        {
          const kernamp::CRect r = barView->Layout().item[(size_t)i];
          barView->OnMouseDown(r.cx(), r.cy(), mod); barView->OnMouseUp(r.cx(), r.cy(), mod);
        }
    }
    else if (what == "zoom") SetZoomStep(atoi(arg.c_str()));
    else if (what == "bypass") { const double v = arg == "1" ? 1.0 : 0.0; GetParam(kBypass)->Set(v); SendParameterValueFromUI(kBypass, v); }
    ms = 500;
  }
  else if (cmd == "chain" && chainView)   // the Signal Chain tab, through its own handlers (see tests/uitest/README.md)
  {
    std::string what;
    in >> what;
    auto slotOf = [](const std::string& t) {
      for (int i = 0; i < kernamp::kChainSlotCount; ++i) if (t == kernamp::ChainSlotAt(i).tag) return i;
      return -1;
    };
    auto rowOf = [&](const std::string& t) {   // a row number or a name
      if (!t.empty() && std::isdigit((unsigned char)t[0])) return atoi(t.c_str());
      return chainView->RowByName(t);
    };
    IMouseMod mm;
    if (what == "select") { std::string t; in >> t; chainView->Select(slotOf(t)); }
    else if (what == "click" || what == "switch")
    {
      std::string t; in >> t;
      const int i = slotOf(t);
      if (i >= 0) {
        const auto& L = chainView->StripLayout();
        const kernamp::CRect r = what == "click" ? L.chip[i] : L.sw[i];
        const float cx = r.cx(), cy = what == "click" ? r.t + r.h() * 0.7f : r.cy();
        chainView->OnMouseDown(cx, cy, mm); chainView->OnMouseUp(cx, cy, mm);
      }
    }
    else if (what == "search") { std::string t; std::getline(in >> std::ws, t); chainView->SetSearch(t); }
    else if (what == "cat") { std::string t; std::getline(in >> std::ws, t); chainView->SetCategory(t); }
    else if (what == "try") { std::string t; std::getline(in >> std::ws, t); chainView->TryRow(rowOf(t)); }
    else if (what == "click_row")
    {
      std::string t; std::getline(in >> std::ws, t);
      float rx, ry;
      if (chainView->RowPoint(rowOf(t), rx, ry)) { chainView->OnMouseDown(rx, ry, mm); chainView->OnMouseUp(rx, ry, mm); }
    }
    else if (what == "key")
    {
      std::string k; in >> k;
      IKeyPress kp("", k == "down" ? kVK_DOWN : k == "up" ? kVK_UP : k == "enter" ? kVK_RETURN : kVK_ESCAPE);
      chainView->OnKeyDown(0, 0, kp);
    }
    else if (what == "dragrow")   // dragrow <row|name> <TAG> : press on the row, move, release on the chip
    {
      std::string t, tag; in >> t >> tag;
      float rx, ry;
      const int i = slotOf(tag);
      if (i >= 0 && chainView->RowPoint(rowOf(t), rx, ry)) {
        const auto& c = chainView->StripLayout().chip[i];
        chainView->OnMouseDown(rx, ry, mm);
        chainView->OnMouseDrag(rx + 20.f, ry - 20.f, 20.f, -20.f, mm);
        chainView->OnMouseDrag(c.cx(), c.cy(), 0.f, 0.f, mm);
        chainView->OnMouseUp(c.cx(), c.cy(), mm);
      }
    }
    else if (what == "dragchip")   // dragchip <TAG> <TAG|out>
    {
      std::string a, b; in >> a >> b;
      const int i = slotOf(a), j = slotOf(b);
      if (i >= 0) {
        const auto& L = chainView->StripLayout();
        const float ex = j >= 0 ? L.chip[j].cx() : L.strip.cx(), ey = j >= 0 ? L.chip[j].cy() : L.strip.b + 60.f;
        chainView->OnMouseDown(L.chip[i].cx(), L.chip[i].cy(), mm);
        chainView->OnMouseDrag(L.chip[i].cx() + 12.f, L.chip[i].cy() + 12.f, 12.f, 12.f, mm);
        chainView->OnMouseDrag(ex, ey, 0.f, 0.f, mm);
        chainView->OnMouseUp(ex, ey, mm);
      }
    }
    else if (what == "ctl") { int i = 0, v = 0; in >> i >> v; chainView->SetControlRaw(i, v); }
    else if (what == "ctldrag")   // ctldrag <index> <points up>: a drag on the knob
    {
      int i = 0; float dy = 0; in >> i >> dy;
      float kx, ky;
      if (chainView->ControlPoint(i, kx, ky)) { chainView->OnMouseDown(kx, ky, mm); chainView->OnMouseDrag(kx, ky - dy, 0.f, -dy, mm); chainView->OnMouseUp(kx, ky - dy, mm); }
    }
    else if (what == "ctlreset") { int i = 0; in >> i; chainView->ResetControl(i); }
    else if (what == "act") { std::string t; std::getline(in >> std::ws, t); chainView->EditorAction(t); }
    else if (what == "wav") { std::string t; std::getline(in >> std::ws, t); const auto& L = chainView->StripLayout(); chainView->OnMouseOver(L.strip.cx(), L.strip.b + 80.f, mm); chainView->OnDrop(t.c_str()); }
    ms = 400;
  }
  else if (cmd == "rackkey" || cmd == "chainedit")   // rackkey <slot>: a click on that module key (selects it in the Signal Chain tab);
  {                                                  // chainedit <slot>: the key menu's "Edit..."
    std::string t; in >> t;
    using B = kernamp::RackButton;
    using M = kernamp::Module;
    static const struct { const char* tag; B b; M m; } kKeys[] = {{"A", B::StompA, M::StompA}, {"B", B::StompB, M::StompB}, {"C", B::StompC, M::StompC},
      {"D", B::StompD, M::StompD}, {"AMP", B::Amp, M::Amp}, {"EQ", B::Eq, M::Eq}, {"CAB", B::Cab, M::Cab}, {"X", B::X, M::X}, {"MOD", B::Mod, M::Mod},
      {"DLY", B::Delay, M::Delay}, {"REV", B::Reverb, M::Reverb}};
    for (const auto& k : kKeys) if (t == k.tag) { if (cmd == "rackkey") ButtonPressed(k.b); else OpenChainSlot(k.m); }
    ms = 400;
  }
  else if (cmd == "libview") { std::string m; in >> m; SetLibraryView(m); ms = 800; }   // docked / overlay / hidden (round D2)
  else if (cmd == "section")   // section <0 rigs | 1 amplifiers | 2 cabinets> [group]: a click on the tree's section rows
  {
    int sec = 0; std::string grp;
    in >> sec;
    std::getline(in >> std::ws, grp);
    if (rigMgr) rigMgr->TestSelectSection(sec, grp);
  }
  else if (cmd == "usepart") { int r = 0; in >> r; if (rigMgr) rigMgr->TestUsePartRow(r); }   // double-click on an amp / cabinet row
  else if (cmd == "dropdrag")   // dropdrag <row> <target>: drag a library row onto a rack target through the real mouse handlers
  {                             // targets: rigname browse amp cab chainamp perf1..perf5 | nowhere (a point that is no target)
    int row = 0; std::string tn;
    in >> row >> tn;
    float tx = 700.f, ty = 20.f;   // "nowhere": the top edge of the panel, where nothing takes a drop
    bool have = tn == "nowhere";
    if (!have) {
      kernamp::DropTarget t = tn == "rigname" ? kernamp::DropTarget::RigName : tn == "browse" ? kernamp::DropTarget::BrowseKnob
                            : tn == "amp" ? kernamp::DropTarget::AmpKey : tn == "cab" ? kernamp::DropTarget::CabKey
                            : tn == "chainamp" ? kernamp::DropTarget::ChainAmp : tn.rfind("perf", 0) == 0 ? kernamp::DropTarget::PerfSlot : kernamp::DropTarget::None;
      const int slot = tn.rfind("perf", 0) == 0 && tn.size() > 4 ? tn[4] - '1' : -1;
      have = panel->DropTargetCenter(t, slot, tx, ty);
    }
    const bool ok = have && rigMgr && rigMgr->TestDragTo(row, tx, ty);
    std::ofstream(mUiTestDir + "dropdrag.txt") << (ok ? "ok " : "not possible ") << tn << "\n";
  }
  else if (cmd == "dropwav")   // dropwav <target> <path>: a .wav dragged in from the Finder onto a rack target (the pointer rests there first)
  {
    std::string tn, p;
    in >> tn;
    std::getline(in >> std::ws, p);
    float tx = 0, ty = 0;
    kernamp::DropTarget t = tn == "amp" ? kernamp::DropTarget::AmpKey : tn == "chainamp" ? kernamp::DropTarget::ChainAmp : kernamp::DropTarget::CabKey;
    if (tn == "nowhere") { tx = 700.f; ty = 20.f; }
    else if (!panel->DropTargetCenter(t, -1, tx, ty)) { std::ofstream(mUiTestDir + "dropwav.txt") << "no target\n"; return; }
    panel->OnMouseOver(tx, ty, mod);
    panel->OnDrop(p.c_str());
    std::ofstream(mUiTestDir + "dropwav.txt") << "dropped " << tn << "\n";
  }
  else if (cmd == "rigmgr") { ToggleRigManager(); }   // the "Rig Manager" button
  else if (cmd == "update") { CheckForUpdates(); }    // the version label's "Check for updates"
  else if (cmd == "dspinfo") { ToggleDspInfo(); }     // the "DSP Info" button
  else if (cmd == "rmlink") { ToggleRmLink(); }       // the "RM Link" button
  else if (cmd == "live") { ToggleLiveMode(); }       // the "Live" button
  else if (cmd == "fx") { int i = 0, v = 0; in >> i >> v; mRack.EffectButton(i, v != 0); FlushPanelWrites(); RedrawPanel(); }   // effect key press 1 / release 0
  else if (cmd == "fxpage") { int i = 0; in >> i; mRack.OpenEffectButtonPage(i); RedrawPanel(); }   // its assignment page (right-click)
  else if (cmd == "mode") { int m = 2; in >> m; SetMode(m); }   // the mode knob: 0 off .. 4 profiler
  else if (cmd == "cc")   // a MIDI Control Change: cc <number> <value>, through the audio thread's hand-off
  {
    int c = 0, v = 0;
    in >> c >> v;
    IMidiMsg m;   // raw bytes: MakeControlChangeMsg goes through value / 127 and back, and truncates
    m.mStatus = (uint8_t)(IMidiMsg::kControlChange << 4);
    m.mData1 = (uint8_t)(c & 0x7f);
    m.mData2 = (uint8_t)(v & 0x7f);
    ProcessMidiMsg(m);
  }
  else if (cmd == "pc")   // a MIDI Program Change (data byte 0..127), through the audio thread's hand-off
  {
    int p = 0;
    in >> p;
    IMidiMsg m;
    m.MakeProgramChange(p, 0);
    ProcessMidiMsg(m);
  }
  else if (cmd == "import") { std::string p; std::getline(in >> std::ws, p); ImportKaos(p); }   // "Import kaos.bin..."
  else if (cmd == "segments") { std::string p; std::getline(in >> std::ws, p); SetSegmentFolder(p); }   // "Segments..."
  else if (cmd == "key")
  {
    std::string k;
    in >> k;
    IKeyPress kp("", k == "up" ? kVK_UP : k == "down" ? kVK_DOWN : k == "enter" ? kVK_RETURN : kVK_ESCAPE);
    (docked && dockContent ? dockContent : target)->OnKeyDown(0, 0, kp);
  }
  else if (cmd == "drag")
  {
    std::string fine;
    in >> x >> y >> d >> fine;
    mod.S = fine == "shift";
    panel->OnMouseDown(x, y, mod);
    const int steps = 10;
    for (int i = 1; i <= steps; ++i) panel->OnMouseDrag(x, y + d * i / steps, 0.f, d / steps, mod);
    panel->OnMouseUp(x, y + d, mod);
  }
  else if (cmd == "wheel") { in >> x >> y >> d; mouseTarget(y)->OnMouseWheel(x, y, mod, d); }
  else if (cmd == "wait") { in >> ms; }
  else if (cmd == "scale") { float f = 1.f; in >> f; g->Resize(PLUG_WIDTH, (int)DesignHeight(), f); }   // window size (not saved)
  else if (cmd == "waitready")
  {
    // stay on this step until the engine is ready (or 60 s pass)
    static auto since = std::chrono::steady_clock::now();
    if (mRack.GetStatus() != kernamp::RackEngine::kReady && std::chrono::steady_clock::now() - since < std::chrono::seconds(60))
    { --mUiTestPos; ms = 100; }
    else since = std::chrono::steady_clock::now();
  }
  else if (cmd == "dump") { std::string name; in >> name; DumpUiTestState(name); }
  else if (cmd == "snap")
  {
    // ask the outside harness for a screenshot: write the name, hold still for a while
    std::string name; in >> name;
    std::ofstream(mUiTestDir + "snap") << name << "\n";
    ms = 1500;
  }
  std::ofstream(mUiTestDir + "progress") << mUiTestPos << " / " << mUiTest.size() << "\n";
  mUiTestNext = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
}

#endif // IPLUG_DSP

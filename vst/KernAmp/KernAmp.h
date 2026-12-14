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

#pragma once
#include <functional>
#include <vector>
#include <string>

#include "HostRate.h"
#include "DspPipeline.h"
#include "IPlug_include_in_plug_hdr.h"
#include "ISender.h"
#include "IGraphicsPopupMenu.h"

#include "KemperCore.h"
#include "KernAmpConfig.h"
#include "panel/RackEngine.h"
#include "panel/RackPanel.h"
#include "panel/RigManagerView.h"
#include "IrConvolver.h"
#include "Dsp24.h"
#include <memory>
#include <mutex>
#include "panel/DspInfoView.h"
#include "panel/EffectButtonsView.h"
#include "panel/ClickMenus.h"
#include "panel/MorphView.h"
#include "panel/StatusBarView.h"
#include "panel/UpdateCheck.h"
#include "panel/VersionLabel.h"
#include "panel/DockBarView.h"
#include "panel/SignalChainView.h"

#include <array>
#include <atomic>
#include <chrono>
#include <map>
#include <string>
#include <memory>
#include <thread>
#include <vector>

namespace kernamp { class RmLink; }   // Rig Manager over the network (net/RmLink.h)

const int kNumPresets = 1;

// v1a: the parameters we measured actually moving the processed amp path. Each is a real
// iPlug2 IParam (so the host gets automation lanes + MIDI mapping for free) and maps to a live
// NRPN sent via KemperCore::sendSysEx. NRPN ids are in kParamNRPN (KernAmp.cpp).
enum EParams
{
  kGain = 0,   // NRPN 1284
  kAmpVol,     // 1283
  kDefinition, // 1286
  kTube,       // 1291 (tube shape)
  kTreble,     // 1413 (tonestack treble)
  kDirectMix,  // 1295 (dry/amp blend)
  kRigVol,     // 513  (rig master volume)
  kCabinet,    // 1538 Stack/Cabinet/[EnableParam] (cabinet on/off; mirrors the panel's CABINET ON/OFF)
  // ---- above are the NRPN params (sent to the DSP); below is frontend-only ----
  kOutputGain, // output makeup gain (dB) applied AFTER the DSP; not an NRPN
  kTempoSync,  // the rig tempo (Patch/Tempo) follows the host's tempo (RackEngine host tempo)
  kLiveMode,   // Live mode: the DSP's output latency 4.4 -> 2.9 ms (RackEngine::SetLiveMode); not automatable
  kDspThread,  // round C: this instance's DSP on its own thread, one buffer behind (DspPipeline.h); not automatable
  kBypass,     // round D3: the bar's Bypass -- the dry input plays (crossfaded), the DSP keeps running; automatable
  kNumParams
};
static constexpr int kNumNrpnParams = kOutputGain;  // the NRPN params are [0, kOutputGain)

enum EControlTags
{
  kCtrlStatus = 0,
  kCtrlSpectrum,  // hero spectrum analyzer (fed the amp output)
  kCtrlLoadRig,   // "Rig..." button
  kCtrlLoadUi,    // "Import kaos.bin..." button (unpacked update: panel pages, parameters, colours, factory rigs)
  kCtrlPanel,     // the rack front panel
  kCtrlRigMgr,    // rig manager list (over the panel)
  kCtrlRigMgrBtn, // "Rig Manager" button
  kCtrlDspInfo,   // DSP info page (over the panel)
  kCtrlLiveBtn,   // "Live" button (Live mode)
  kCtrlDspInfoBtn, // "DSP Info" button
  kCtrlSizeBtn,   // "Size" button: window scale menu
  kCtrlRmLinkBtn, // "RM Link" button: Rig Manager network device on / off (this instance)
  kCtrlFxButtons, // effect buttons I-IIII (the Remote's), with LEDs; click: menu; right-click: assignment page
  kCtrlMorph,     // the Morph key (CC 80 / CC 11) with the position bar; right-click: Morph menu
  kCtrlSegmentsBtn, // "Segments..." button: the folder with the user's DSP segment files
  kCtrlDockBar,   // round D3: the dock's header: the shared DCI bar and the tab row
  kCtrlChain,     // round D3: the dock's Signal Chain tab
  kCtrlVersion    // the version label in the panel's top left corner (click: version menu, check for updates)
};

using namespace iplug;
using namespace igraphics;

class KernAmp final : public Plugin, public kernamp::RackHost
{
public:
  KernAmp(const InstanceInfo& info);
  ~KernAmp();

  // ---- kernamp::RackHost (front panel, UI thread) ----
  const kernamp::PanelState& Panel() const override { return mRack.Model().State(); }
  double KnobValue(kernamp::RackKnob k) const override;
  void KnobMoved(kernamp::RackKnob k, double delta) override;
  void KnobReset(kernamp::RackKnob k) override;
  void ButtonPressed(kernamp::RackButton b) override;
  void RigNameClicked(float x, float y) override;
  void MenuRequested(kernamp::RackMenu what, int arg, float x, float y) override;   // the rig menu on the LCD's rig name
  void ChainDropped(int from, int to) override;                         // drag between LCD chain boxes: move / swap the effects
  void KnobTextEntered(kernamp::RackKnob k, const char* text) override;    // right-click a knob > Enter value...
  std::string DropOnRack(const kernamp::DropHit& hit, kernamp::DropKind kind, const std::string& path) override;   // round D2: library drops
  // Round D2: the library's place in the window ("docked" / "overlay" / "hidden"); the window grows by kLibraryDockH design units
  // while it is docked. Saved in config.json for new instances.
  void SetLibraryView(const std::string& mode);
  float DesignHeight() const;   // the layout's height in design units: PLUG_HEIGHT, plus the dock when docked
  static constexpr float kLibraryDockH = 400.f;   // the dock's content (the library / the Signal Chain tab) when docked
  static constexpr float kDockHeaderH = 66.f;     // round D3: the bar (38) and the tab row (28), always shown below the rack
  // Round D3: the dock. Tabs Library | Signal Chain (mDockTab), modes docked / overlay / hidden (SetLibraryView).
  void SetDockTab(int tab);                       // 0 Library, 1 Signal Chain
  int DockTab() const { return mDockTab; }
  void OpenChainSlot(kernamp::Module m);          // a rack stomp key / "Edit...": select the slot in the Signal Chain tab, showing it
  void ShowZoomMenu(float x, float y);
  kernamp::BarState MakeBarState();
  void BarClicked(kernamp::BarItem it, float x, float y);
  void ToggleFold();
  void SetZoomStep(int percent);                  // 0 = auto
  void ToggleRigManager();
  void ToggleDspInfo();
  void ImportKaos(const std::string& kaosPath);   // the "Import kaos.bin..." step without the file dialog
  // Uses dir as the DSP segment folder if it holds segment files (saved, engine re-warmed); false = none there.
  bool SetSegmentFolder(const std::string& dir);
  float ButtonLight(kernamp::RackButton b) const override { return mRack.ButtonLight(b); }
  int Mode() const override { return mPanelMode; }
  void SetMode(int mode) override { mPanelMode = mode; mRack.SetMode(mode); FlushPanelWrites(); RedrawPanel(); }

  // Project state: the parameters plus this instance's rig, so every instance in a project comes back with
  // its own rig (config.json only holds the rig the last instance loaded). Reads the older params-only
  // state too.
  bool SerializeState(IByteChunk& chunk) const override;
  int UnserializeState(const IByteChunk& chunk, int startPos) override;
  // The host's copy of the parameters is made after the constructor seeded them from the rig: brought in
  // line with the rig here (see the .cpp).
  void OnHostIdentified() override;

#if IPLUG_DSP
  void ProcessBlock(sample** inputs, sample** outputs, int nFrames) override;
  // MIDI in (2026-11-19): a Program Change selects a rig (panel/MidiAssign.h). Audio thread: it only
  // stores the program number; OnIdle loads the rig through RackEngine::SelectRig on the UI thread.
  void ProcessMidiMsg(const IMidiMsg& msg) override;
  void OnActivate(bool active) override;
  void OnIdle() override;
  bool OnMessage(int msgTag, int ctrlTag, int dataSize, const void* pData) override;
  void OnUIOpen() override;
#endif

private:
  // BYOF/BYOR: prompts the user for the update file (kaos.bin) / a rig file, saves the
  // choice to KernAmpConfig, and re-configures the engine so the change takes effect. UI thread only.
  void OnLoadRigClicked();
  void OnLoadUiDataClicked();    // "Import kaos.bin...": unpack, DSP segments, factory rigs (update/); asks if no segments
  void OnChooseSegmentsClicked(); // "Segments...": the folder with the user's own DSP segment files
  void UpdateLiveButton();
  void ToggleLiveMode();
  void RequestRewarm();          // mRack.Configure(current config) + seed the mirrored host params
  // Window scale: "auto" = 1.3x shrunk to fit the screen, else the factor stored in the config (Size menu)
  float UiScale();
  void ShowSizeMenu(IControl* caller);
#if IPLUG_EDITOR
  void OnParentWindowResize(int width, int height) override;   // host size -> scale of the fixed layout
  bool ConstrainEditorResize(int& w, int& h) const override;   // keep 1400:440
#endif
  IPopupMenu mSizeMenu;
  int mDockTab = 0;                  // 0 Library, 1 Signal Chain
  bool mOverlayOpen = false;         // overlay mode: the active tab's content is shown over the rack
  std::string mReadout;              // the bar's readout: the control touched last
  std::string mBarRigPath;           // the bar's rig number is looked up when the rig changes
  int mBarRigNum = 0;
  std::vector<sample> mBypassDry;    // the dry input of the block, for the Bypass crossfade
  float mBypassGain = 0.f;           // 0 = processed, 1 = dry
  int mAppliedDesignH = 0;           // the window height last applied (ApplyLibraryView resizes only when it changes)
  int mChainSel = 0;                 // the Signal Chain tab's selected slot (the state dump)
  IPopupMenu mRigMenu;
  IPopupMenu mModuleMenu;
  // A generic action menu (MenuRequested, the soft-key menus): entries carry their action; the item tag indexes mMenuActions.
  using MenuEntry = kernamp::MenuItem;   // label, action (empty = a disabled heading), checked, separatorBefore, sub (ClickMenus.h)
  // UI test driver (KERNAMP_UITEST): a menu is not opened natively but kept here, so a script can list it (`menu`) and
  // choose an entry by its label (`pick`) -- native pop-up menus cannot be driven on the build machines.
  std::vector<MenuEntry> mTestMenu;
  std::string mTestMenuName;
  void ShowStatusMenu(float x, float y);
  // the version label's menu and the update check (panel/UpdateCheck.h): only on a click, nothing at start-up
  void ShowVersionMenu(float x, float y);
  void CheckForUpdates();
  std::unique_ptr<kernamp::UpdateChecker> mUpdate;
  kernamp::UpdateState mUpdateAnnounced = kernamp::UpdateState::Idle;
  void ShowEffectButtonMenu(int index, float x, float y);
  void ShowMorphMenu(float x, float y);
  IPopupMenu mActionMenu;
  std::vector<std::function<void()>> mMenuActions;
  void ShowActionMenu(const std::vector<MenuEntry>& entries, float x, float y);
  void AddMenuEntries(IPopupMenu& menu, const std::vector<MenuEntry>& entries, std::vector<IPopupMenu*>& subs);
  void ShowFilterSortMenu(bool sort);
  void ShowPerformMenu(float x, float y);
  std::vector<std::string> mRecentRigs;   // most recent first, up to 8 (rig menu)
  std::string mRecentSeen;
  std::string mLibPrev = "docked";   // the mode the Rig Manager button brings back from "hidden"
  void ApplyLibraryView();
  void ShowLibrary();
  void ShowModuleMenu(kernamp::RackButton b);
  std::vector<std::string> mRigMenuPaths;   // tag = index into this
  void UpdateStatusText();
  void ToggleRmLink();
  void UpdateRmLinkButton();
  void RedrawPanel();

  // ---- front panel <-> engine (UI thread); the engine side lives in kernamp::RackEngine ----
  void SeedParamsFromModel(bool fromUi);   // mirrored host params start at the loaded rig's values
  bool MirrorWrite(int nrpn, int value);   // a model write to an NRPN a host parameter mirrors
  void FlushPanelWrites();
  void SyncPanelFromParams();              // host automation of the mirrored params -> panel model
  kernamp::RackEngine mRack;
  // Rig Manager network device (created on the first idle tick; serves once the engine is warm). Declared
  // after mRack, so it is destroyed first.
  std::unique_ptr<kernamp::RmLink> mRmLink;
  int mPanelMode = 2;                      // browser
  std::string mImportNote;                 // result of the last kaos.bin import (status line)

  kernamp::Config mConfig;
  bool mConfigLoadedOnce = false;

  // Host SR <-> the fixed 44.1 kHz. A host at another rate goes through mHostRate (HostRate.h: polyphase windowed sinc,
  // streaming across blocks, ~2.3 ms); only a rate with no small integer ratio to 44.1 kHz falls back to the old
  // block-local linear interpolation.
  double mHostSampleRate = 44100.0;
  kernamp::HostRateBridge mHostRate;
  bool mHostRateOn = false;                // mHostRate is set up for the current host rate
  // Reported latency (UpdateLatency): the rate-dependent part is fixed in OnActivate (host thread), Live mode is read on
  // the idle timer; the host is told on the idle timer (VST3 restartComponent belongs on the UI thread)
  std::atomic<double> mLatHostRate{44100.0};
  std::atomic<bool> mLatBridgeOn{false};
  std::atomic<int> mLatBridgeFrames{0};
  int ComputeLatency() const;
  void UpdateLatency();
  std::vector<double> mHrIn0, mHrIn1, mHrOut0, mHrOut1, mHrOut2;   // host-rate scratch for it
  std::chrono::steady_clock::time_point mNoAudioSince{};   // UI: kWarming without an audio block since then
  double mDspFramesAccum = 0.0;          // fractional 44.1k frames carried across blocks

  std::vector<int32_t> mDspIn;           // mono 24-bit input @ 44.1k
  std::vector<int32_t> mDspOutL, mDspOutR; // stereo 24-bit output @ 44.1k
  // PROFILER mode: the Return (input R -> RX slot 2) and the Send (TX slot 0 -> output R), 24-bit @ 44.1k
  std::vector<int32_t> mDspRet, mDspSend;
  std::vector<sample> mLoopBuf;          // KERNAMP_PROFLOOP: last block's Send, at the host rate

  // Parameter -> live NRPN. Sent from the audio thread only (no cross-thread race). We send a
  // param's value only when it CHANGES (coalesced, once per block), and never before the first
  // block after warm-up (so the loaded profile's values are not overwritten until the user acts).
  int mLastSent[kNumParams];             // last 14-bit value pushed per param (-1 = unsent)
  bool mParamsPrimed = false;            // mLastSent holds what the engine has, for the current engine
  uint32_t mPrimedGen = ~0u;             // engine generation the priming pass belongs to (re-prime after a rewarm)
  // What the loaded rig itself has for each mirrored param (14-bit, -1 = not in the rig), recorded when
  // the params are seeded from the rig (UI thread) and read when an engine is primed (audio thread).
  std::atomic<int> mRigValue[kNumNrpnParams];
  void SyncChangedParams(KemperCore& core);   // encode + sendSysEx changed params (audio thread)


  // ---- test driver (only when KERNAMP_UITEST / KERNAMP_TESTINPUT are set) ----
  // KERNAMP_UITEST=<script>: OnIdle replays the script's mouse events into the panel control's own
  // handlers and dumps panel state + output levels next to the script (see tests/uitest/README.md).
  // KERNAMP_TESTINPUT=<wav>: the audio input is that (mono 16/24-bit) file, looped.
  void RunUiTestStep();
  void DumpUiTestState(const std::string& name);
  std::vector<std::string> mUiTest;
  size_t mUiTestPos = 0;
  std::chrono::steady_clock::time_point mUiTestNext;
  std::string mUiTestDir;
  std::vector<float> mTestInput;
  size_t mTestInputPos = 0;
  std::vector<sample> mTestBuf;                     // audio thread, sized in OnActivate
  sample* mTestIn[2] = {nullptr, nullptr};
  void AccumulateOutput(sample** outputs, int nOut, int nFrames);
  // Impulse-response cabinet (2026-12-11, IrConvolver.h): a convolution on the main output, with the Kemper cabinet off.
  // UI thread: SetIr builds the filter and posts it; audio thread: ApplyIr adopts it and convolves. The old filter goes
  // back through mIrRetired and is freed on the UI thread (OnIdle / SetIr), never on the audio thread.
  struct IrSlot { std::unique_ptr<kernamp::IrConvolver> conv; std::string path; };
  std::string SetIr(const std::string& path, bool remember = true);              // "" = back to the Kemper cabinet; returns an error text ("" = fine)
  std::string ActiveIr() const { std::lock_guard<std::mutex> g(mIrMutex); return mIrPath; }
  // IR audition (Round D, 2026-12-11, owner): play an IR from the library list without choosing it. The cabinet in use
  // before (an IR or the Kemper cabinet) is kept; stopping the audition goes back to it (a crossfade, like any switch),
  // choosing an IR (SetIr with remember) makes the auditioned one the cabinet. The project state and config.json keep
  // the cabinet that was in use, not the auditioned one.
  std::string AuditionIr(const std::string& path);   // "" stops
  void StopIrAudition();
  bool IrAuditioning() const { return mIrAudition; }
  std::string IrForState() const { return mIrAudition ? mIrAuditionBase : ActiveIr(); }
  bool mIrAudition = false;
  std::string mIrAuditionBase;
  void ApplyIr(sample** outputs, int nOut, int nFrames);
  void CollectIr();
  void EnforceIrCabinet();                                 // UI thread, OnIdle: a rig loaded while an IR is active keeps its cabinet off
  std::atomic<IrSlot*> mIrPending{nullptr}, mIrRetired{nullptr};
  IrSlot* mIrOld = nullptr;                                // audio thread: the filter being faded out
  bool mIrFading = false;
  int mIrFadePos = 0;
  IrSlot* mIrActive = nullptr;                             // audio thread (freed in the destructor, after the engine is released)
  mutable std::mutex mIrMutex;
  std::string mIrPath;                                     // the IR in use ("" none), guarded by mIrMutex
  double mIrRate = 0;                                      // the host rate the filter was made for
  bool mIrRestored = false;                                // a project state or the config default has been looked at
  std::string mIrRestorePath = "\x01";                      // UI thread: an IR to load from a project state ("\x01" = none pending)
  int mIrPrevCabinet = 1;                                  // the Kemper cabinet's state before the IR switched it off
  std::string mIrEnforcedRig;
  std::vector<double> mIrBuf2;                             // audio thread: the old path during a fade
  std::vector<double> mIrBuf;                              // audio thread: one channel as doubles
  std::atomic<double> mOutSumSq{0.0};               // audio thread: output energy since the last dump
  std::atomic<long> mOutFrames{0};
  std::atomic<long> mNrpnSent{0};                   // NRPNs the ring delivered (all time)
  std::atomic<int> mLastNrpn{-1}, mLastNrpnValue{-1};
  std::atomic<int> mPendingProgram{-1};             // audio -> UI: the last Program Change (0..127), -1 none
  // audio -> UI: Control Changes in order (cc << 8 | value), SPSC; dropped when full (a floorboard sends a few per press)
  static constexpr uint32_t kCcRing = 512;
  std::array<uint16_t, kCcRing> mCcRing{};
  std::atomic<uint32_t> mCcHead{0}, mCcTail{0};
  // UI thread: NRPN address / value MSB being assembled (CC 99/98, 6), -1 = none; mode before CC 31 opened the tuner
  int mNrpnMsb = -1, mNrpnLsb = -1, mNrpnValMsb = 0, mModeBeforeTuner = -1;
  void HandleMidiCC(int cc, int value);   // UI thread

  // Hero spectrum analyzer: the amp output is pushed from the audio thread; the FFT runs on the
  // main thread (OnIdle). Cheap -- it never touches the DSP.
  ISpectrumSender<2> mSender;
  // The spectrum analyzer control is not part of the panel any more: while it is not attached the sender is not fed
  // (it copied every audio block into a queue and ran an FFT on each UI idle for nothing; 2026-12-11).
  std::atomic<bool> mSpectrumActive{false};
  void SyncSpectrumUI();

  // ---- DSP thread (round C, host parameter kDspThread, off by default; DspPipeline.h) ----
  // What ProcessBlockDirect needs from the host, taken on the audio thread for each buffer: with the DSP thread the
  // buffer is rendered on the worker while the host already prepares the next one (its time info included).
  struct BlockCtx { int nIn = 0, nOut = 0; double tempo = 120.0, ppq = 0.0; bool running = false, offline = false; };
  void ProcessBlockDirect(sample** inputs, sample** outputs, int nFrames, const BlockCtx& ctx);
  void ProcessBlockMain(sample** inputs, sample** outputs, int nFrames);   // round D3: ProcessBlock without the Bypass crossfade
  void StartDspThread();                       // not real time: OnActivate, OnIdle (when the parameter is turned on)
  void ToggleDspThread();
  std::atomic<bool> mPipeReady{false};         // the worker exists and is set up for the current block size
  bool mPipeInUse = false;                     // audio thread: the last buffer went through the worker
  std::atomic<int> mPipeLatency{0};            // frames the worker adds (the block size), for ComputeLatency
  // last member: destroyed first, so the worker has stopped before anything it uses goes
  kernamp::DspPipeline<sample, BlockCtx> mPipe;
  // Feed the analyzer: channel 0 = dry input, channel 1 = amp output (overlaid for comparison).
  void FeedAnalyzer(sample** inputs, sample** outputs, int nIn, int nFrames);
};

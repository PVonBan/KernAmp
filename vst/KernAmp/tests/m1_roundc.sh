#!/bin/bash
# Round C (speed) M1 jobs (Command Line Tools build, arm64), own work dir (~/kernamp-roundC) so other rounds' dirs are not touched.
#   bash m1_roundc.sh <branch> <job> [args]
#   jobs: build | gate | stats | prof | switch | multi | e2e | <any command run in the work dir>
# Nothing leaves the Mac but verdicts, timings, MD5s and dB figures; firmware, rigs and audio stay in the owner's folders.
set -u
BR=${1:-roundC/speed}; JOB=${2:-build}; shift 2 || true
W=$HOME/kernamp-roundC/ws
FW="$HOME/Library/Application Support/KernAmp/Firmware/14.2.2"
export DEVELOPER_DIR=/Library/Developer/CommandLineTools
mkdir -p "$W"; cd "$W" || exit 1
al() { local t=$1; shift; perl -e 'alarm shift @ARGV; exec @ARGV' "$t" "$@"; }   # time limit per program (macOS has no timeout)
ts() { echo "-- $1 $(TZ=America/New_York date '+%-I:%M:%S %p')"; }
if [ ! -d src/.git ]; then git clone -q https://github.com/PVonBan/KernAmp.git src || exit 1; fi
git -C src fetch -q origin "$BR" && git -C src checkout -q -B work FETCH_HEAD || exit 1
echo "branch $BR tip $(git -C src log --oneline -1) $(TZ=America/New_York date '+%-I:%M %p ET')"
if [ ! -d src/vst/iPlug2/IPlug ]; then ( cd src && ./vst/bootstrap.sh > "$W/bootstrap.log" 2>&1 ) || { tail -5 bootstrap.log; echo BOOTSTRAP FAILED; exit 1; }; fi
cfg() {   # cfg <build dir> [extra cmake args]
  local B=$1; shift
  [ -f "$B/Makefile" ] || cmake -S src/vst/KernAmp -B "$B" -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 "$@" > "cfg_$B.log" 2>&1 \
    || { tail -15 "cfg_$B.log"; echo CONFIGURE FAILED; exit 1; }
}
mk() {    # mk <build dir> <targets...>
  local B=$1; shift
  make -C "$B" -j8 "$@" > "build_$B.log" 2>&1 || { grep -E "error" "build_$B.log" | head -30; echo BUILD FAILED; exit 1; }
}
cfg b
T="dsp_bench multi_e2e series_bench dsp_pipeline_test"
case "$JOB" in e2e) T="$T rack_e2e rack_ui_test rig_library_test rig_files_test ir_convolver_test resampler_test kipr_compose_test profile_e2e dsp56kTestRunner";; esac
mk b $T; ts built
RIGS=("Pea V 6505 #2" "Value Crunch #1" "Sold S+L+O crunch" "High Watt crunchy")
rigof() { ls "$FW"/Rigs/*"$1"*.kipr 2>/dev/null | head -1; }
R1=$(rigof "Pea V 6505 #2"); R2=$(rigof "Value Crunch #1")
mkwav() {   # 1 s plucked-string loop, 24-bit mono, made here (no recordings)
python3 - "$1" <<'PY'
import math, struct, wave, sys
r = 44100; d = []
for i in range(r * 4):
    t = (i % r) / r
    v = sum(math.sin(2 * math.pi * f * t) / (k + 1) for k, f in enumerate((110, 220, 330, 440, 550))) * math.exp(-2 * t)
    d.append(int(max(-1, min(1, v * 0.25)) * 8388607))
w = wave.open(sys.argv[1], "wb"); w.setnchannels(1); w.setsampwidth(3); w.setframerate(r)
w.writeframes(b"".join(struct.pack("<i", x)[:3] for x in d)); w.close()
PY
}
case "$JOB" in
build) ;;
gate)   # identity gate + speed: dsp_bench 10 s, block 512, best of 3, 4 rigs
  for n in "${RIGS[@]}"; do r=$(rigof "$n")
    for k in 1 2 3; do al 120 ./b/dsp_bench "$FW/Segments" "$FW" "$r" 10 512 "g$k.raw" 2>&1 | grep -E "x real|passes" ; done
    echo "$n  $(md5 -q g1.raw) $(md5 -q g2.raw) $(md5 -q g3.raw)"; done ;;
ab)     # speed A/B: default vs the environment in $AB (e.g. AB=KERNAMP_NATIVESPIN=0), best of 3, interleaved, MD5s
  for n in "${RIGS[@]}"; do r=$(rigof "$n"); a=""; b=""
    for k in 1 2 3; do
      a="$a $(al 120 ./b/dsp_bench "$FW/Segments" "$FW" "$r" 10 512 ab0.raw 2>&1 | grep -oE '[0-9.]+x real' | cut -dx -f1)"
      b="$b $(export $AB; al 120 ./b/dsp_bench "$FW/Segments" "$FW" "$r" 10 512 ab1.raw 2>&1 | grep -oE '[0-9.]+x real' | cut -dx -f1)"
    done
    echo "$n: default$a | $AB$b | md5 $(md5 -q ab0.raw) $(md5 -q ab1.raw)"; done ;;
stats)  # where the passes and peripheral events come from (measurement build)
  cfg bs -DCMAKE_CXX_FLAGS=-DKERNAMP_PERIPH_STATS; mk bs dsp_bench; ts "stats built"
  KERNAMP_PCHIST=1 KERNAMP_DISASM=${DISASM:-885-89a} al 300 ./bs/dsp_bench "$FW/Segments" "$FW" "$R1" 10 512 s.raw 2>&1 | grep -vE "^param|^dsp report" | head -80 ;;
prof)   # macOS sample profile of a 40 s render, top of stack
  al 300 ./b/dsp_bench "$FW/Segments" "$FW" "${1:-$R1}" 240 ${2:-512} > p.txt 2>&1 & pid=$!
  sleep 6; bp=$(pgrep -n dsp_bench); sample "$bp" 12 -file "$W/prof.txt" 2>&1 | tail -1; wait $pid; grep -E "x real" p.txt
  awk '/Sort by top of stack/{f=1} f' prof.txt | head -50 ;;
switchab) # rig changes with $AB vs without (32 frames), and the output of both runs compared
  for v in "X=1" "$AB"; do echo "== $v"; (export $v; KERNAMP_BENCHSWITCH="$R2" al 300 ./b/dsp_bench "$FW/Segments" "$FW" "$R1" 20 32 sw.raw 2>&1 | grep -E "x real|change [0-9]" | sed 's/, JIT blocks made/ jit/' | cut -c1-110); md5 -q sw.raw; done ;;
profswitch) # where the time goes while rigs change every 0.25 s (32-frame blocks): callers of the JIT compiler
  KERNAMP_BENCHSWITCH="$R2" KERNAMP_SWITCHEVERY=11025 al 300 ./b/dsp_bench "$FW/Segments" "$FW" "$R1" 120 32 > p.txt 2>&1 & pid=$!
  sleep 6; bp=$(pgrep -n dsp_bench); sample "$bp" 15 -file "$W/prof.txt" 2>&1 | tail -1; wait $pid; grep -E "x real|rig changes" p.txt
  awk '/Sort by top of stack/{f=1} f' prof.txt | head -40
  echo "--- compile share"; grep -E "JitBlockChain::emit|JitBlockChain::create|JitOptimizer|asmjit::.*JitRuntime::_add|destroy" prof.txt | head -12 | cut -c1-150 ;;
switch) # rig changes into the running engine at small buffers (6505 #2 <-> Value Crunch #1 every 2 s)
  for bl in ${*:-32 64 128}; do
    for k in 1 2; do echo "== block $bl run $k"; KERNAMP_BENCHSWITCH="$R2" al 300 ./b/dsp_bench "$FW/Segments" "$FW" "$R1" 20 "$bl" 2>&1 | grep -E "rig changes|x real|above 100|change [0-9]" | tr '\n' ';' | sed 's/;  change/ |/g'; echo; done
  done ;;
series) # N instances in series without / with the DSP thread (C4)
  ./b/dsp_pipeline_test | tail -1
  for nb in ${SERIES:-2x512 4x512 6x512 8x512 4x128 6x128}; do al 600 ./b/series_bench "$FW/Segments" "$FW" "$R1" ${nb%x*} ${nb#*x} 10 2>&1 | tail -4; done ;;
plug)   # the App and the VST3 compile (no install; m1_ui.sh installs)
  NIB=b/KernAmp-macOS-MainMenu.nib; INST="$HOME/Applications/KernAmp.app"
  [ -e "$NIB" ] || { cp -R "$INST/Contents/Resources/KernAmp-macOS-MainMenu.nib" "$NIB" && touch "$NIB"; }
  P=$(make -C b help | grep -oE "KernAmp-(app|vst3)" | sort -u | tr '\n' ' ')
  make -C b -j8 $P > build_plug.log 2>&1 && echo "plug-in built: $P" || { grep -E "error" build_plug.log | head -20; echo PLUG BUILD FAILED; } ;;
multi)  # series / parallel instances (multi_e2e)
  mkwav in4.wav; ts multi; al 600 ./b/multi_e2e "$FW/Segments" "$FW" "$R1" "$(rigof "Sold S+L+O crunch")" in4.wav 4 2>&1 | tail -15 ;;
e2e)
  mkwav in.wav
  for t in rack_ui_test rig_library_test ir_convolver_test resampler_test kipr_compose_test dsp_pipeline_test; do echo "--- $t"; al 300 ./b/$t 2>&1 | tail -2; done
  echo "--- dsp56kTestRunner (arm64)"; al 600 ./b/dsp56300/source/dsp56kTestRunner/dsp56kTestRunner > ut.log 2>&1; echo "rc $?"; tail -1 ut.log
  echo "--- rig_files_test"; al 300 ./b/rig_files_test "$FW/Segments" "$FW" 2>&1 | tail -2
  RIG=$(ls "$FW"/Rigs/*.kipr | head -1)
  ts rack_e2e; al 1500 ./b/rack_e2e "$FW/Segments" "$FW" "$RIG" in.wav > e2e.txt 2>&1; echo "rc $?"
  grep -E "FAIL|passed" e2e.txt | tail -30
  ts profile_e2e; al 900 ./b/profile_e2e "$FW/Segments" "$FW" "$RIG" 2>&1 | tail -4 ;;
*) "$JOB" "$@" ;;
esac
echo "done $(TZ=America/New_York date '+%-I:%M %p ET')"

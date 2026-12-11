#!/bin/bash
# Round B M1 jobs (Command Line Tools build, arm64), own work dir so round D's ~/kernamp-check is not touched.
#   bash m1_roundb.sh <branch> <job> [args]   jobs: build | clock | gate | e2e | <any command run in the work dir>
# Nothing leaves the Mac but verdicts, timings, MD5s and dB figures.
set -u
BR=${1:-roundB/fidelity}; JOB=${2:-build}; shift 2 || true
W=$HOME/kernamp-roundB/ws
FW="$HOME/Library/Application Support/KernAmp/Firmware/14.2.2"
export DEVELOPER_DIR=/Library/Developer/CommandLineTools
mkdir -p "$W"; cd "$W" || exit 1
if [ ! -d src/.git ]; then git clone -q https://github.com/PVonBan/KernAmp.git src || exit 1; fi
git -C src fetch -q origin "$BR" && git -C src checkout -q -B work FETCH_HEAD || exit 1
echo "branch $BR tip $(git -C src log --oneline -1) $(TZ=America/New_York date '+%-I:%M %p ET')"
if [ ! -d src/vst/iPlug2/IPlug ]; then ( cd src && ./vst/bootstrap.sh > "$W/bootstrap.log" 2>&1 ) || { tail -5 bootstrap.log; echo BOOTSTRAP FAILED; exit 1; }; fi
[ -f b/Makefile ] || cmake -S src/vst/KernAmp -B b -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 > cfg.log 2>&1 || { tail -15 cfg.log; echo CONFIGURE FAILED; exit 1; }
T="dsp_bench rack_e2e rack_ui_test rig_library_test rig_files_test ir_convolver_test resampler_test kipr_compose_test panel_probe"
make -C b -j8 $T > build.log 2>&1 || { grep -E "error" build.log | head -30; echo BUILD FAILED; exit 1; }
echo "built $(TZ=America/New_York date '+%-I:%M %p ET')"
RIGS=("Pea V 6505 #2" "Value Crunch #1" "Sold S+L+O crunch" "High Watt crunchy")
rigof() { ls "$FW"/Rigs/*"$1"*.kipr 2>/dev/null | head -1; }
cat > cmp.py <<'PY'
import sys, struct, math
a = open(sys.argv[1], 'rb').read(); b = open(sys.argv[2], 'rb').read(); n = min(len(a), len(b)) // 4
skip = int(sys.argv[3]) * 2 if len(sys.argv) > 3 else 0   # frames to skip (stereo int32)
x = struct.unpack_from('<%di' % n, a); y = struct.unpack_from('<%di' % n, b)
s = sum(float(v) * v for v in x[skip:]) or 1; e = sum(float(p - q) ** 2 for p, q in zip(x[skip:], y[skip:]))
lvl = lambda z: 10 * math.log10(max(1e-30, sum(float(v) * v for v in z[skip:]) / max(1, len(z) - skip)) / (2 ** 31) ** 2)
print('null %.1f dB (level %.1f / %.1f dBFS)' % (10 * math.log10(e / s) if e else -999, lvl(x), lvl(y)))
PY
case "$JOB" in
build) ;;
gate)
  for n in "${RIGS[@]}"; do r=$(rigof "$n")
    for k in 1 2 3; do ./b/dsp_bench "$FW/Segments" "$FW" "$r" 10 512 "g$k.raw" 2>&1 | grep -E "x real" ; done
    echo "$n  $(md5 -q g1.raw) $(md5 -q g2.raw)"; done ;;
clock)
  for n in "${RIGS[@]}"; do r=$(rigof "$n")
    ./b/dsp_bench "$FW/Segments" "$FW" "$r" 10 512 c0.raw > c0.txt 2>&1
    KERNAMP_REALCLOCK=1 ./b/dsp_bench "$FW/Segments" "$FW" "$r" 10 512 c1.raw > c1.txt 2>&1
    echo "== $n"; grep -E "x real|DSP clock|passes" c0.txt; echo "  real clock:"; grep -E "x real|DSP clock|passes|above 100" c1.txt
    echo "  md5 $(md5 -q c0.raw) / $(md5 -q c1.raw)"; python3 cmp.py c0.raw c1.raw; python3 cmp.py c0.raw c1.raw 44100
  done ;;
*) eval "$JOB" "$@" ;;
esac
echo "done $(TZ=America/New_York date '+%-I:%M %p ET')"

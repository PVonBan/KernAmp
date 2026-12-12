#!/bin/bash
# One M1 job (Command Line Tools build, arm64): clone a KernAmp branch, build the test tools and the plug-in, run the
# tests that need no firmware, rack_e2e with the owner's firmware, and the identity gate (dsp_bench out.raw MD5s).
# Run it through dci-recorder8 tools/mac-run.sh:  bash vst/KernAmp/tests/m1_check.sh <branch> [work-dir]
# Nothing leaves the Mac but verdicts, timings and MD5s; firmware, rigs and audio stay in the owner's folders.
set -u
BR=${1:-release/2026-12-11}; W=${2:-$HOME/kernamp-check}
FW="$HOME/Library/Application Support/KernAmp/Firmware/14.2.2"
export DEVELOPER_DIR=/Library/Developer/CommandLineTools
rm -rf "$W"; mkdir -p "$W"; cd "$W" || exit 1
git clone -q --branch "$BR" https://github.com/PVonBan/KernAmp.git src || exit 1
echo "branch $BR tip $(git -C src rev-parse --short HEAD) $(TZ=America/New_York date '+%-I:%M %p ET')"
( cd src && ./vst/bootstrap.sh > "$W/bootstrap.log" 2>&1 ) || { tail -5 "$W/bootstrap.log"; echo BOOTSTRAP FAILED; exit 1; }
cmake -S src/vst/KernAmp -B b -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 > cfg.log 2>&1 || { tail -15 cfg.log; echo CONFIGURE FAILED; exit 1; }
T="rack_ui_test rig_library_test part_library_test signal_chain_test rig_files_test ir_convolver_test resampler_test kipr_compose_test rack_e2e dsp_bench"
make -C b -j8 $T > build.log 2>&1 || { grep -E "error|Error" build.log | head -30; echo BUILD FAILED; exit 1; }
echo "tools built $(TZ=America/New_York date '+%-I:%M %p ET')"
for t in rack_ui_test rig_library_test part_library_test signal_chain_test ir_convolver_test resampler_test kipr_compose_test; do
  echo "--- $t"; ./b/$t 2>&1 | tail -4
done
RIG=$(ls "$FW"/Rigs/*.kipr 2>/dev/null | head -1)
python3 - <<'PY'
import math, struct, wave, random
r = 44100; random.seed(1); d = []
for i in range(r):   # a 1 s plucked-string loop, 24-bit mono, made here: no recordings are used
    t = i / r
    v = sum(math.sin(2 * math.pi * f * t) / (k + 1) for k, f in enumerate((110, 220, 330, 440, 550))) * math.exp(-2 * t)
    d.append(int(max(-1, min(1, v * 0.25)) * 8388607))
w = wave.open("in.wav", "wb"); w.setnchannels(1); w.setsampwidth(3); w.setframerate(r)
w.writeframes(b"".join(struct.pack("<i", x)[:3] for x in d)); w.close()
PY
echo "--- rig_files_test"; ./b/rig_files_test "$FW/Segments" "$FW" 2>&1 | tail -6
echo "--- rack_e2e ($RIG)"; ./b/rack_e2e "$FW/Segments" "$FW" "$RIG" in.wav 2>&1 | grep -E "FAIL|Round|rig history|menu|effect button|pages menu|passed" | tail -40
echo "--- identity gate (dsp_bench 10 s, block 512, best of 3)"
for n in "Pea V 6505 #2" "Value Crunch #1" "Sold S+L+O crunch" "High Watt crunchy"; do
  r=$(ls "$FW"/Rigs/*"$n"*.kipr 2>/dev/null | head -1); [ -n "$r" ] || { echo "rig '$n' not found"; continue; }
  for k in 1 2 3; do ./b/dsp_bench "$FW/Segments" "$FW" "$r" 10 512 "out$k.raw" 2>&1 | grep -iE "x real|realtime" | tail -1; done
  echo "$n  $(md5 -q out1.raw)"
done
echo "done $(TZ=America/New_York date '+%-I:%M %p ET')"

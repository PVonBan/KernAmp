#!/bin/bash
# Second M1 job after m1_check.sh (same work dir): build the standalone App and the VST3 with the Command Line Tools, install
# them as NEW bundles, and run the UI test driver (tests/uitest/<script>) against the owner's firmware.
#   bash m1_ui.sh <script.txt> [work-dir] [install=yes|no]
# Scratch material (rigs copied from the firmware's own Rigs, one generated IR) is made under <work-dir>/scratch only.
set -u
SCR=${1:-round_d.txt}; W=${2:-$HOME/kernamp-check}; INSTALL=${3:-no}
FW="$HOME/Library/Application Support/KernAmp/Firmware/14.2.2"
export DEVELOPER_DIR=/Library/Developer/CommandLineTools
cd "$W" || exit 1
echo "ui job $(TZ=America/New_York date '+%-I:%M %p ET')  tip $(git -C src rev-parse --short HEAD)"
T=$(make -C b help | grep -oE "KernAmp-(app|vst3)" | sort -u | tr '\n' ' ')
echo "targets: $T"
# the App's main menu is a .xib (ibtool is Xcode only): use the installed App's compiled .nib when the .xib is unchanged
INST="$HOME/Applications/KernAmp.app"
# (git diff <installed build> HEAD -- '*.xib' is empty for this branch: the .xib has not changed since the first commit)
NIB=b/KernAmp-macOS-MainMenu.nib
if [ ! -e "$NIB" ] && [ -e "$INST/Contents/Resources/KernAmp-macOS-MainMenu.nib" ] && [ -z "$(git -C src diff --stat origin/master HEAD -- '*.xib' 2>/dev/null)" ]; then
  cp -R "$INST/Contents/Resources/KernAmp-macOS-MainMenu.nib" "$NIB"; touch "$NIB"; echo "nib copied from the installed App"
fi
make -C b -j8 $T > build_ui.log 2>&1 || { grep -iE "error" build_ui.log | head -10; echo UI BUILD FAILED; exit 1; }
APP=$(find b -name "KernAmp.app" -maxdepth 4 | head -1); V3=$(find b -name "KernAmp.vst3" -maxdepth 4 | head -1)
echo "app: $APP  vst3: $V3"
[ -n "$APP" ] && [ -n "$V3" ] || { tail -20 build_ui.log; tail -10 build_ui2.log 2>/dev/null; echo UI BUILD FAILED; exit 1; }
codesign --force --deep -s - "$APP" && codesign --force --deep -s - "$V3" || exit 1
# scratch library for the drag test and the IR audition
S="$W/scratch"; rm -rf "$S"; mkdir -p "$S/A" "$S/B" "$S/IR"
i=0; for f in "$FW"/Rigs/*.kipr; do cp "$f" "$S/A/"; i=$((i+1)); [ $i -ge 3 ] && break; done
python3 - "$S/IR" <<'PY'
import sys, math, struct, wave
d = sys.argv[1]
for name, f in (("ir_a.wav", 800.0), ("ir_b.wav", 2500.0)):   # two short generated IRs (decaying tones)
    r = 44100; n = 4096
    w = wave.open(d + "/" + name, "wb"); w.setnchannels(1); w.setsampwidth(2); w.setframerate(r)
    w.writeframes(b"".join(struct.pack("<h", int(32000 * math.exp(-i / 500.0) * math.sin(2 * math.pi * f * i / r))) for i in range(n))); w.close()
PY
python3 - <<'PY'
import math, struct, wave
r = 44100; d = []
for i in range(r):
    t = i / r
    v = sum(math.sin(2 * math.pi * f * t) / (k + 1) for k, f in enumerate((110, 220, 330, 440, 550))) * math.exp(-2 * t)
    d.append(int(max(-1, min(1, v * 0.25)) * 8388607))
w = wave.open("in.wav", "wb"); w.setnchannels(1); w.setsampwidth(3); w.setframerate(r)
w.writeframes(b"".join(struct.pack("<i", x)[:3] for x in d)); w.close()
PY
CFG="$HOME/Library/Application Support/KernAmp/config.json"; cp "$CFG" "$W/config.before.json"   # the driver writes the rig / IR / library choices into the owner config: put it back after
mkdir -p ui; sed "s#@SCRATCH@#$S#g" src/vst/KernAmp/tests/uitest/$SCR > ui/script.txt
bash src/vst/KernAmp/tests/uitest/run.sh "$APP/Contents/MacOS/KernAmp" "$W/ui/script.txt" "$W/in.wav"
cp "$W/config.before.json" "$CFG" && echo "owner config.json restored"
echo "--- app.log"; head -20 ui/app.log
echo "--- dumps"
ls ui | head -60
for f in ui/f*.txt; do awk -v n="$(basename $f .txt)" '
/^window/{w=$2"x"$3} /^dock\.tab/{d=$2"/"$4" ov"$6" bp"$10" gain"$12" z"$14} /^bar\.rig/{r=$0; sub(/^bar\.rig [0-9]+ \| /,"",r)} /^chain:/{c=$0; sub(/ presetDir.*/,"",c)}
/^chip /{split($0,a,"\""); ch=ch" "$2 a[2] ($0 ~ /on=1/ ? "+" : "-")} /^control /{k++} /^lcd\.popup/{p=$0} /^error/{e=$0}
END{printf "%s w=%s %s | %s | %s |%s | ctl=%d %s %s\n", n,w,d,r,c,ch,k,p,e}' "$f"; done 2>/dev/null
for f in ui/rmdrag.txt ui/pick.txt ui/dropdrag.txt ui/dropwav.txt; do [ -f $f ] && { echo "## $f"; cat $f; }; done
if [ "$INSTALL" = yes ]; then
  for p in "$APP:$HOME/Applications/KernAmp.app" "$V3:$HOME/Library/Audio/Plug-Ins/VST3/KernAmp.vst3"; do
    s=${p%%:*}; d=${p#*:}
    rm -rf "$d.new"; cp -R "$s" "$d.new" && rm -rf "$d" && mv "$d.new" "$d" && echo "installed $d"
  done
fi
if [ "$INSTALL" = yes ]; then   # an installer zip: App + VST3 (ad-hoc signed, arm64), copied to the owner's Desktop/Installers when the runner may write there
  SHA=$(git -C "$W/src" rev-parse --short HEAD 2>/dev/null || echo build)
  Z="$W/dist/KernAmp-D3-$SHA-macOS-arm64.zip"; rm -rf "$W/dist"; mkdir -p "$W/dist/pkg"
  cp -R "$APP" "$V3" "$W/dist/pkg/" && printf 'KernAmp (round D3, %s), arm64, ad-hoc signed.\nCopy KernAmp.vst3 to ~/Library/Audio/Plug-Ins/VST3/ and KernAmp.app to Applications.\nIf macOS blocks them: xattr -dr com.apple.quarantine <the file>.\nThe firmware (kaos.bin) is not included: use Import kaos.bin... in the plug-in.\n' "$SHA" > "$W/dist/pkg/README.txt" \
    && (cd "$W/dist/pkg" && ditto -c -k . "$Z" 2>/dev/null || zip -qry "$Z" .) && echo "installer $Z $(du -h "$Z" | cut -f1)"
  mkdir -p "$HOME/Desktop/Installers" 2>/dev/null; cp "$Z" "$HOME/Desktop/Installers/" 2>/dev/null && echo "copied to Desktop/Installers" || echo "NOT copied to Desktop/Installers (no permission for the runner)"
fi
echo "done $(TZ=America/New_York date '+%-I:%M %p ET')"

#!/bin/bash
# Runs one authoring script headless in Unreal Engine 5.9 (no window):
#   world/unreal/run.sh <script.py> [args...]          python commandlet (mesh work)
#   SV_TICK=1 world/unreal/run.sh <script.py> [args]   editor with a ticking loop (PCG generation);
#                                                      the script quits the editor itself
# The workspace lives outside the repository (and outside OneDrive); only scripts are tracked.
UE="${UE_ROOT:-$HOME/Epic Games/UE_5.9}"
WS="${SV_UE_WORKSPACE:-$HOME/SmartVillaAuthoring_UE59}"
HERE="$(cd "$(dirname "$0")" && pwd)"
mkdir -p "$WS/Config"
cp "$HERE/SmartVillaAuthoring.uproject" "$WS/"
cat > "$WS/Config/DefaultEngine.ini" <<'I'
[/Script/Engine.RendererSettings]
r.DynamicGlobalIlluminationMethod=0
r.ReflectionMethod=0
r.Shadow.Virtual.Enable=False
I
SCRIPT="$(cygpath -m "$HERE/$1")"; shift
export SV_ROOT="$(cygpath -m "$HERE/../..")" SV_ARGS="$*"
# PCG reads mask textures, which are only built with a real device: offscreen GPU there, no GPU for commandlets
if [ -n "$SV_TICK" ]; then MODE=(-ExecutePythonScript="$SCRIPT" -RenderOffscreen); else MODE=(-run=pythonscript -script="$SCRIPT" -nullrhi); fi
"$UE/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" "$(cygpath -w "$WS/SmartVillaAuthoring.uproject")" "${MODE[@]}" \
  -unattended -nopause -nosplash -NoLiveCoding -stdout -FullStdOutLogOutput 2>&1 \
  | grep -E "SVUE|LogPCG|Error: |Fatal|Success - |Failure - |Traceback|File \"" | sed -E 's/^\[[^]]*\]\[ *[0-9]+\]//'
exit 0

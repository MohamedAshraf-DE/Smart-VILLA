#!/bin/bash
# Renders the fixed Phase 6 comparison cameras with a given build, so Phase 5 and Phase 6 are
# compared from identical cameras and lighting. Output: screenshots/phase4/<prefix>_<view>.png
#   tools/render_compare_views.sh checkpoints/phase5/SmartVilla.exe b5 [high|ultra] [view ...]
#   tools/render_compare_views.sh bin/Release/SmartVilla.exe p6
set -e
EXE=$1; PRE=$2; Q=${3:-high}; shift 3 2>/dev/null || shift $#
declare -A V=(
  [garden_day]="-2,1.7,30;-1,1.5,8;62;day"
  [fireplace]="-6.9,1.45,4.6;-6.9,1.7,-5.7;60;day"
  [bedroom]="1.75,5.2,5.3;4.6,4.3,1.0;66;day"
  [car_day]="18.5,1.5,-16.5;13.25,0.6,-10.6;50;day"
  [car_night]="18.5,1.5,-16.5;13.25,0.6,-10.6;50;night"
  [bath]="5.3,5.2,-1.9;2.4,4.3,-5.2;68;day"
  [pool_night]="8.5,1.7,21.5;-3,-0.4,14.5;60;night"
  [pool_day]="8.5,1.7,21.5;-3,-0.4,14.5;60;day"
  [kitchen]="8.8,1.6,4.6;4.5,0.9,-3.5;64;day"
  [grass_close]="-3,0.45,25;-3,0.05,21;60;day"
  [grass_mid]="-6,1.7,29;-2,0.0,20;60;sunset"
  [floor_close]="-6,0.9,1.5;-6.5,0,-0.5;60;day"
  [driveway_close]="15.5,1.3,-19;13.5,0,-23;60;day"
  [roof_close]="5.0,9.6,11.0;0,8.2,2.5;56;day"
  [living_sunset]="-1.4,1.65,-2.5;-8.0,1.5,0.0;66;sunset"
  [exterior_bluehour]="30,17,34;0,0,6;48;bluehour"
)
NAMES=("$@"); [ ${#NAMES[@]} -eq 0 ] && NAMES=("${!V[@]}")
ARGS=()
for n in "${NAMES[@]}"; do ARGS+=(--look "${V[$n]};${PRE}_$n"); done
"$EXE" --quality "$Q" "${ARGS[@]}" > /dev/null 2>&1
echo "rendered ${#NAMES[@]} views with prefix ${PRE}"

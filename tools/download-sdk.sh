#!/bin/bash
# Downloads the parts of the VST3 SDK that are needed
cd "$(dirname "$0")" || exit 1
[ -d vst3sdk/public.sdk/source ] && { echo "OK SDK"; exit 0; }
get(){ for try in $(seq 1 60); do rm -rf "$2.new"; git -c core.longpaths=true -c http.lowSpeedLimit=500 -c http.lowSpeedTime=60 clone -q --depth 1 "https://github.com/steinbergmedia/$1.git" "$2.new" 2>/dev/null && { mkdir -p "$(dirname "$2")"; rm -rf "$2"; mv "$2.new" "$2"; echo "OK $1 $(git -C "$2" log -1 --format='%h %cs')"; return; }; sleep 3; done; echo "ERROR $1"; }
mkdir -p parts
get vst3sdk parts/vst3sdk & get vst3_base parts/base & get vst3_cmake parts/cmake & get vst3_pluginterfaces parts/pluginterfaces & get vst3_public_sdk parts/public.sdk &
wait
[ -d parts/public.sdk ] && mv parts/vst3sdk vst3sdk && for i in base cmake pluginterfaces public.sdk; do rmdir vst3sdk/$i 2>/dev/null; mv parts/$i vst3sdk/$i; done
rmdir parts; ls vst3sdk/public.sdk/source

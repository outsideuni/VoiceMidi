#!/bin/bash
# Downloads the build tools, resumes after interruptions and verifies the checksums
cd "$(dirname "$0")/zip" || exit 1
bash ../download-sdk.sh &
while read -r url size sum; do ( f=$(basename "$url"); dir=${f%.zip}
  for try in $(seq 1 400); do
    [ "$(stat -c %s "$f" 2>/dev/null || echo 0)" -ge "$size" ] && break
    curl -sSL -C - --connect-timeout 20 --speed-limit 1000 --speed-time 30 -o "$f" "$url" 2>/dev/null; sleep 2; done
  h=$(sha256sum "$f" | cut -d' ' -f1); [ "sha256:$h" = "$sum" ] || { echo "ERROR checksum $f"; exit 1; }
  mkdir -p "../$dir" && /c/Windows/System32/tar.exe -xf "$f" -C "../$dir" && echo "OK $f" ) & done < sources.txt
wait; echo done

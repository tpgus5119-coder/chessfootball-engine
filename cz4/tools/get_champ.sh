#!/bin/bash
# 챔피언 망 받기: release <REL> 에서 다 올라간(state=uploaded) champion4.bin · champion4_<시각>.bin 중 가장 늦게 만든 것을 받아 champion4.bin 으로 둔다.
#   맥은 새 이름으로 먼저 올리고 다 올라간 뒤 옛 것을 지운다 (12-29) — 올리다 끊겨도 새 것만·둘 다·옛 것만 어느 때든 완전한 파일 하나가 늘 있다. 크기도 맞춰 본다.
REL=${1:-champion4}; R=${2:-}
for i in $(seq 1 20); do
  L=$(gh release view "$REL" ${R:+-R "$R"} --json assets -q '[.assets[] | select(.state=="uploaded") | select(.name|test("^champion4(_[0-9]+)?\\.bin$"))] | sort_by(.createdAt) | last | "\(.name) \(.size)"' 2>/dev/null)
  N=${L% *}; S=${L#* }
  if [ -n "$N" ] && [ "$L" != "null" ]; then
    rm -rf dl_champ; mkdir dl_champ
    if gh release download "$REL" ${R:+-R "$R"} -p "$N" -D dl_champ --clobber && [ "$(wc -c < "dl_champ/$N" | tr -d ' ')" = "$S" ]; then
      mv -f "dl_champ/$N" champion4.bin; rm -rf dl_champ; echo "챔피언 $N ($S 바이트)"; exit 0
    fi
  fi
  sleep 20
done
echo "챔피언을 못 받음"; exit 1

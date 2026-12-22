#!/system/bin/sh
# Douyin LYB FrameGen verification script
# Usage on device (root): sh /data/local/tmp/verify_douyin.sh [count=10]
N=${1:-10}
P=$(pidof com.ss.android.ugc.aweme)
if [ -z "$P" ]; then
  echo "Douyin is not running. Launch com.ss.android.ugc.aweme first."
  exit 1
fi

echo "=== PID=$P ==="
grep -E "lybfg_douyin_fix|lybfghook" /proc/$P/maps

i=0
while [ $i -lt "$N" ]; do
  i=$((i+1))
  if [ "$i" -gt 1 ]; then
    input swipe 600 1850 600 500 220
    sleep 3
  fi
  SF=/data/local/tmp/_sf_verify.txt
  dumpsys SurfaceFlinger > "$SF" 2>/dev/null
  HZ=$(grep -m1 -o 'vsyncRate=[0-9.]*' "$SF" | cut -d= -f2)
  TRAMP=$(grep -c "bytehook-plt-trampolines" /proc/$P/maps 2>/dev/null)
  VIS_ID=$(grep -A1 'Layer \[[0-9]*\] \[BBQ\] ttPlayer#' "$SF" \
    | grep -B1 'visible reason=' \
    | sed -n 's/.*Layer \[\([0-9]*\)\].*/\1/p' | head -1)
  VIS_NAME=$(dumpsys SurfaceFlinger --list 2>/dev/null \
    | grep '\[BBQ\] ttPlayer#' \
    | sed 's/RequestedLayerState{//; s/ parentId.*//' \
    | grep -E "#${VIS_ID}$" | head -1)
  SZ=$(grep -A12 "Layer \[${VIS_ID}\] " "$SF" | grep -oE 'geomBufferSize=\[[0-9 ]+\]' | head -1)
  STAT=$(dumpsys SurfaceFlinger --latency "$VIS_NAME" 2>/dev/null | awk '
    NR==1 { next }
    $1+0>0 && $2+0<1e18 && $3+0>0 {
      if (n==0 || $1!=ld) { u++; ld=$1 }
      n++; d[n]=$1; r[n]=$3
      if (n>1) { g=(r[n]-r[n-1])/1e6; if (g>maxg) maxg=g; if (g>30) big++ }
    }
    END {
      if (n<5) { printf "n=%d", n; exit }
      dt=(r[n]-r[1])/1e9; dd=(d[n]-d[1])/1e9
      printf "n=%d u=%d out=%.1f src=%.1f maxgap=%.1fms big(>30ms)=%d", n, u, (n-1)/dt, (u-1)/dd, maxg, big
    }')
  echo "[v$i] hz=$HZ tramp=$TRAMP id=$VIS_ID $SZ | $STAT"
done
rm -f /data/local/tmp/_sf_verify.txt

echo "=== Recent LybFgFix logcat ==="
logcat -d -b all 2>/dev/null | grep "LybFgFix" | tail -n 30

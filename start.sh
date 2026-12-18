#!/bin/sh
# Start the Squish playground (Vite UI on :1673, which also starts the Python API on :1674).
cd "$(dirname "$0")/web" || exit 1
if lsof -tiTCP:1673 -sTCP:LISTEN >/dev/null 2>&1; then
  echo "already running: http://localhost:1673"; exit 0
fi
[ -d node_modules ] || npm install || exit 1
nohup ./node_modules/.bin/vite > ../squish-web.log 2>&1 &
echo $! > ../.squish-web.pid
for _ in $(seq 1 40); do
  if lsof -tiTCP:1673 -sTCP:LISTEN >/dev/null 2>&1 && lsof -tiTCP:1674 -sTCP:LISTEN >/dev/null 2>&1; then
    echo "running: http://localhost:1673  (log: squish-web.log, stop: ./stop.sh)"; exit 0
  fi
  sleep 0.5
done
echo "failed to start, see squish-web.log:"; tail -20 ../squish-web.log; exit 1

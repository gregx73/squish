#!/bin/sh
# Stop the Squish playground started by start.sh.
cd "$(dirname "$0")" || exit 1
if [ -f .squish-web.pid ]; then
  kill "$(cat .squish-web.pid)" 2>/dev/null
  rm -f .squish-web.pid
fi
sleep 1
# anything still holding the app's ports (e.g. orphaned API process) goes too
for port in 1673 1674; do
  pids=$(lsof -tiTCP:$port -sTCP:LISTEN 2>/dev/null)
  [ -n "$pids" ] && kill $pids 2>/dev/null
done
echo "stopped"

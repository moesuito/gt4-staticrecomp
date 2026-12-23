#!/bin/bash
# Runs one timing run on a quiet PC: waits until no compiler runs and the processor is free, watches while the command runs, and
# repeats a run that something else disturbed (quiet_watch.ps1). The verdict goes to <log> and to the output.
# usage: with-quiet.sh <log> <command...>   (env QUIET_TRIES=3 QUIET_TIMEOUT=600 QUIET_OTHERS=12: percent of the processor others may use)
# exit: the command's own code after a clean run; 75 when no try was clean.
here=$(cd "$(dirname "$0")" && pwd)
watch() { pwsh -NoProfile -File "$(cygpath -w "$here/quiet_watch.ps1")" -OthersLimit "${QUIET_OTHERS:-12}" "$@"; }
log=$1; shift
stop=$log.stop
for try in $(seq 1 "${QUIET_TRIES:-3}"); do
  watch -Wait -TimeoutSeconds "${QUIET_TIMEOUT:-600}" || exit 75
  rm -f "$stop"
  watch -Log "$(cygpath -w "$log")" -StopFile "$(cygpath -w "$stop")" &
  watcher=$!
  "$@"
  code=$?
  touch "$stop"
  if wait "$watcher"; then rm -f "$stop"; exit $code; fi
  rm -f "$stop"
  echo "try $try was disturbed: repeating"
done
exit 75

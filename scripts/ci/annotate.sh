#!/usr/bin/env bash
# Runs a command with its output captured, and on failure posts the lines that name the error as
# GitHub error annotations. Annotations are readable through the API without the raw job log,
# which keeps the feedback loop short when the log itself is out of reach.
#
# Up to 10 annotations (the per-step cap): compiler and CMake errors first, each one joined with
# the line after it.
set -uo pipefail

log="${WOS_CI_LOG:-/tmp/wos-step.log}"
"$@" 2>&1 | tee "$log"
status=${PIPESTATUS[0]}
if [ "$status" -eq 0 ]; then
  exit 0
fi

echo "--- exited with $status; error lines follow as annotations ---"

all=/tmp/wos-errors-all.txt
priority='error:|CMake Error|fatal error|What went wrong|Execution failed'
# Configure probes ("Looking for x - not found") are not errors; keep the lines that are.
grep -n -E "CMake Error|error:|FAILED:|fatal error|undefined reference|No such file|Could NOT|What went wrong|Execution failed|Exception|Error: " "$log" \
  | grep -v -E "Werror|-Wno-error|warning:|Looking for|- not found|Check if compiler|Checks for working|Detecting" > "$all" || true
{
  grep -E "$priority" "$all" || true
  grep -v -E "$priority" "$all" || true
} | awk '!seen[$0]++' | head -n 10 > /tmp/wos-errors.txt || true

n=0
while IFS= read -r entry; do
  n=$((n + 1))
  line_number="${entry%%:*}"
  rest="${entry#*:}"
  following="$(sed -n "$((line_number + 1))p" "$log" | sed 's/^[[:space:]]*//' | cut -c1-200)"
  text="$(printf '%s' "$rest" | sed 's/^[[:space:]]*//' | cut -c1-300)"
  if [ -n "$following" ]; then
    printf '::error title=%s,file=%s,line=%s::%s ⏎ %s\n' "build error $n" "step log" "$line_number" "$text" "$following"
  else
    printf '::error title=%s,file=%s,line=%s::%s\n' "build error $n" "step log" "$line_number" "$text"
  fi
done < /tmp/wos-errors.txt
if [ "$status" -eq 124 ]; then
  # Killed by timeout(1): the tail of the log says where it stopped.
  tail -n 8 "$log" | cut -c1-300 | while IFS= read -r line; do
    printf '::error title=timed out::%s\n' "$line"
  done
elif [ "$n" -eq 0 ]; then
  echo "::error::The step failed with exit code $status and no line named the error; see the job log."
  tail -n 5 "$log" | cut -c1-300 | while IFS= read -r line; do
    printf '::error title=log tail::%s\n' "$line"
  done
fi
exit "$status"

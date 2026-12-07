#!/usr/bin/env bash
# Runs a changed-file check against $BASE (the pull request's base commit, or
# the commit before a push). Skips when there is no base to compare against:
# a new branch's first push reports an all-zero "before".
set -euo pipefail
if [ -z "${BASE:-}" ] || [ "$BASE" = "0000000000000000000000000000000000000000" ]; then
  echo "No base commit to compare against; skipping."
  exit 0
fi
exec "$@" --base "$BASE"

#!/bin/bash
# Compatibility check: run each line of the case files in `zsh -f -c` and
# `bark -f -c` (in a scratch directory) and compare their output.
#
#   tests/compat.sh [CASEFILE...]      (default: tests/*.txt)
#
# Lines are passed through printf %b, so "\n" in a case is a newline.
# The leading "zsh:"/"bark:" of error messages is normalised.
set -u
here=$(cd "$(dirname "$0")" && pwd)
bark=${BARK:-$here/../bark}
command -v zsh >/dev/null || { echo "compat.sh: zsh not found" >&2; exit 2; }
[ -x "$bark" ] || { echo "compat.sh: build bark first (blood build -o bark)" >&2; exit 2; }
work=$(mktemp -d "${TMPDIR:-/tmp}/bark-compat.XXXXXX")
trap 'rm -rf -- "$work"' EXIT
[ $# -eq 0 ] && set -- "$here"/*.txt
pass=0; fail=0
for file in "$@"; do
  while IFS= read -r line; do
    [ -z "$line" ] && continue
    case "$line" in \#*) continue;; esac
    cmd=$(printf '%b' "$line")
    z=$(cd "$work" && zsh -f -c "$cmd" 2>&1 | sed 's/^zsh:/SH:/')
    b=$(cd "$work" && "$bark" -f -c "$cmd" 2>&1 | sed 's/^bark:/SH:/')
    if [ "$z" = "$b" ]; then
      pass=$((pass + 1))
    else
      fail=$((fail + 1))
      echo "DIFF $line"
      echo "  zsh:  $(printf '%s' "$z" | head -4 | tr '\n' '|')"
      echo "  bark: $(printf '%s' "$b" | head -4 | tr '\n' '|')"
    fi
  done < "$file"
done
echo "pass=$pass fail=$fail"
[ "$fail" -eq 0 ]

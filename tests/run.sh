#!/usr/bin/env bash
# Builds and runs all native tests. Nothing is written inside the project.
set -euo pipefail
cd "$(dirname "$0")"
export PYTHONDONTWRITEBYTECODE=1

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

echo "== session rules"
g++ -std=c++98 -Wall test_spar.cpp -o "$tmp/test_spar"
"$tmp/test_spar"

echo "== log checker"
g++ -std=c++98 -Wall sample_log.cpp -o "$tmp/sample_log"
"$tmp/sample_log" > "$tmp/sample.log"
python3 test_check_log.py "$tmp/sample.log"

echo "== sample log"
python3 check_log.py "$tmp/sample.log"

echo "all tests passed"

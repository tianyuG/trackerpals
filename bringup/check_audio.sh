#!/usr/bin/env bash
# Phase 0 audio test: lists outputs, then plays one test file per engine for 5 s each.
# Run from the repository folder: ./bringup/check_audio.sh
set -uo pipefail
cd "$(dirname "$0")/.."
PY=.venv/bin/python

echo "== PipeWire outputs (the one marked * is the default)"
wpctl status 2>/dev/null | sed -n '/Sinks:/,/Sources:/p' || echo "wpctl not found: is PipeWire installed?"
echo
echo "== Outputs PortAudio can see"
$PY -m sounddevice || true
echo
echo "== Engines"
$PY -m trackerpals formats
echo
TMP="$(mktemp -d)"
$PY bringup/make_test_files.py "$TMP" >/dev/null
for f in "$TMP"/test.mod "$TMP"/test.sid "$TMP"/test.nsf; do
    echo "== Playing $(basename "$f") for 5 seconds"
    $PY -m trackerpals play --seconds 5 "$f"
done
rm -rf "$TMP"
echo
echo "To switch output: wpctl set-default <id>   (ids from the list above)"

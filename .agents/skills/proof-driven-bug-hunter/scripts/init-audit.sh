#!/bin/sh
set -eu

repo_root=${1:-.}
temp_dir="$repo_root/.temp_files"

mkdir -p "$temp_dir"

if [ ! -f "$temp_dir/README.md" ]; then
cat > "$temp_dir/README.md" <<'TXT'
# Temporary audit artifacts

Proof harnesses, stubs, run scripts, logs, generated assembly, map files, and verification artifacts for the current Proof-Driven Bug Hunter cycle belong here.

Do not treat this directory as part of the production source tree. Do not delete it before the final report.
TXT
fi

printf '%s\n' "Initialized: $temp_dir"

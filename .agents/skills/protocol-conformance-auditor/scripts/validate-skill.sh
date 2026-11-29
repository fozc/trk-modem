#!/bin/sh
# Dogrulamayi .agents/skills/_shared/ altindaki ortak dogrulayiciya devreder.
set -eu
script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
skill_dir=$(CDPATH= cd -- "${1:-$script_dir/..}" && pwd)
sh "$script_dir/../../_shared/validate-skill.sh" "$skill_dir"

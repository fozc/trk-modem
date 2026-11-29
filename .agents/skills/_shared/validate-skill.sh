#!/bin/sh
# Tek bir skill paketini dogrular: frontmatter, name ile dizin adinin
# eslesmesi, description alani ve Markdown dosyalarindaki tum goreli
# dosya baglantilari.
# Kullanim: validate-skill.sh <skill_dir>
set -eu

[ $# -eq 1 ] || { echo "usage: $0 <skill_dir>" >&2; exit 2; }
skill_dir=$(CDPATH= cd -- "$1" && pwd)
skills_root=$(dirname -- "$skill_dir")
repo_root=$(CDPATH= cd -- "$skills_root/../.." && pwd)
file="$skill_dir/SKILL.md"
expected=$(basename -- "$skill_dir")
failed=0

fail() {
    printf '%s\n' "ERROR: $*" >&2
    failed=1
}

if [ ! -f "$file" ]; then
    fail "missing SKILL.md"
else
    [ "$(sed -n '1p' "$file")" = "---" ] || fail "SKILL.md must start with YAML frontmatter"
    frontmatter=$(awk 'NR == 1 { next } /^---$/ { exit } { print }' "$file")
    name=$(printf '%s\n' "$frontmatter" | sed -n 's/^name:[[:space:]]*//p' | head -n 1)
    [ "$name" = "$expected" ] || fail "frontmatter name '$name' must equal directory '$expected'"
    case "$name" in
        *[!a-z0-9-]*|-*|*-) fail "name must use lowercase letters, digits and hyphens only" ;;
        *) ;;
    esac
    description=$(printf '%s\n' "$frontmatter" | awk '/^description:/ { sub(/^description:[[:space:]]*/, ""); print; getline; print; exit }' | tr -d '>|-' | tr -d '[:space:]')
    [ -n "$description" ] || fail "frontmatter description is required"
fi

# Markdown baglantilari baglantiyi iceren dosyanin dizinine gore, ters tirnakli
# skill yollari skill dizinine gore, `.agents/...` yollari depo kokune gore cozulur.
check_ref() {
    case "$2" in
        http://*|https://*|mailto:*) return 0 ;;
        .agents/*) target="$repo_root/$2" ;;
        *) target="$1/$2" ;;
    esac
    [ -e "$target" ] || fail "broken reference in $3: $2"
}

for md in $(find "$skill_dir" -name '*.md' -type f); do
    md_dir=$(dirname -- "$md")
    for ref in $(grep -oE '\]\([^)#[:space:]]+\)' "$md" | sed -E 's/^\]\(//; s/\)$//' | sort -u); do
        check_ref "$md_dir" "$ref" "$md"
    done
    for ref in $(grep -oE '`(references|assets|scripts)/[^`[:space:]]+`|`\.agents/[^`[:space:]]+\.(md|sh)`' "$md" | tr -d '`' | sort -u); do
        check_ref "$skill_dir" "$ref" "$md"
    done
done

[ "$failed" -eq 0 ] || exit 1
printf '%s\n' "Skill package validation passed: $skill_dir"

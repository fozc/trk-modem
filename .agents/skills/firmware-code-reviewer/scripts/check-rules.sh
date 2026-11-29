#!/bin/sh
#
# check-rules.sh
#
# Repo kurallarinin mekanik olarak denetlenebilen kismini C/C++ dosyalarinda
# tarar. ERROR satirlari kesin kural ihlalidir; WARN satirlari inceleyicinin
# karar vermesi gereken adaylardir; INFO satirlari uzman denetim icin
# yonlendirme bilgisidir.
#
# Kullanim: check-rules.sh <dosya>...
# Cikis kodu: 0 ERROR yok, 1 en az bir ERROR, 2 kullanim hatasi.
#
set -eu

if [ "$#" -eq 0 ]; then
    echo "usage: $0 <file.c|file.h|file.cpp|file.hpp>..." >&2
    exit 2
fi

LC_ALL=C
export LC_ALL

MAX_LINE_LEN=120
TRAILER='/*** end of file ***/'
HEADER_SEARCH_LINES=15

cr=$(printf '\r')
tab=$(printf '\t')

report() {
    # $1 seviye, $2 dosya, $3 satir, $4 kural, $5 mesaj
    printf '%s:%s: %s [%s] %s\n' "$2" "$3" "$1" "$4" "$5"
}

for file in "$@"; do
    if [ ! -f "$file" ]; then
        report ERROR "$file" 0 R00 "dosya bulunamadi"
        continue
    fi

    # Satir duzeyindeki kontroller grep ile yapilir.
    grep -n "$tab" "$file" | cut -d: -f1 | while read -r line; do
        printf '%s:%s: ERROR [R01] tab karakteri\n' "$file" "$line"
    done
    # Bazi Windows awk/grep surumleri CR karakterini gizler; byte duzeyinde sayilir.
    cr_count=$(tr -cd "$cr" < "$file" | wc -c | tr -d ' ')
    if [ "$cr_count" -gt 0 ]; then
        report ERROR "$file" 1 R02 "$cr_count CR karakteri; satir sonlari LF olmali"
    fi
    grep -n '[^[:print:][:space:]]' "$file" | cut -d: -f1 | while read -r line; do
        printf '%s:%s: ERROR [R03] ASCII disi karakter (kod ve yorumlar ASCII olmali)\n' "$file" "$line"
    done

    # Dosya basligi ve dosya sonu satiri.
    if ! head -n "$HEADER_SEARCH_LINES" "$file" | grep -q 'Author:'; then
        report ERROR "$file" 1 R09 "CS-9.15 dosya basligi (Author:) bulunamadi"
    fi

    last_line=$(grep -v '^[[:space:]]*$' "$file" | tail -n 1 | tr -d "$cr")
    if [ "$last_line" != "$TRAILER" ]; then
        report ERROR "$file" "$(wc -l < "$file" | tr -d ' ')" R08 "dosya '$TRAILER' satiriyla bitmiyor"
    fi

    # Kod duzeyindeki kontroller yorumlar ve string'ler soyulduktan sonra
    # awk ile yapilir.
    # C dosyalarinda yalnizca /* */ yorumu kullanilir (CS-2.1).
    case "$file" in
        *.c|*.h) is_c_file=1 ;;
        *) is_c_file=0 ;;
    esac

    awk -v file="$file" -v max_len="$MAX_LINE_LEN" -v is_c_file="$is_c_file" '
        function out(level, rule, msg) {
            printf "%s:%d: %s [%s] %s\n", file, NR, level, rule, msg
        }
        function has_word(text, word) {
            return match(" " text " ", "[^A-Za-z0-9_]" word "[^A-Za-z0-9_]")
        }
        function has_call(text, name) {
            return match(" " text, "[^A-Za-z0-9_.>]" name "[ \t]*\\(")
        }
        BEGIN { in_comment = 0; switch_count = 0; default_count = 0 }
        {
            raw = $0
            sub(/\r$/, "", raw)
            if (length(raw) > max_len) {
                out("WARN", "W04", "satir " length(raw) " karakter, 120 sinirini asiyor")
            }

            # Yorumlari ve string/karakter sabitlerini soy.
            code = ""
            i = 1
            n = length(raw)
            while (i <= n) {
                c = substr(raw, i, 1)
                two = substr(raw, i, 2)
                if (in_comment) {
                    if (two == "*/") { in_comment = 0; i += 2 } else { i++ }
                } else if (two == "/*") {
                    in_comment = 1; i += 2
                } else if (two == "//") {
                    if (is_c_file == 1) {
                        out("ERROR", "R13", "C dosyasinda // yorumu; /* */ kullanilmali (CS-2.1)")
                    }
                    break
                } else if (c == "\"" || c == "\047") {
                    quote = c; i++
                    while (i <= n && substr(raw, i, 1) != quote) {
                        if (substr(raw, i, 1) == "\\") { i++ }
                        i++
                    }
                    i++
                    code = code " "
                } else {
                    code = code c; i++
                }
            }

            if (code ~ /^[ \t]*#[ \t]*pragma[ \t]+once/) {
                out("ERROR", "R07", "#pragma once yerine include guard kullanilmali")
            }
            if (code ~ /^[ \t]*#[ \t]*include[ \t]*<assert\.h>/) {
                out("ERROR", "R10", "<assert.h> yasak; proje assert makrosu kullanilmali")
            }
            if (code ~ /^[ \t]*#/) { next }

            split("malloc calloc realloc free alloca", heap, " ")
            for (k in heap) {
                if (has_call(code, heap[k])) {
                    out("ERROR", "R04", heap[k] "() yasak (sistem heap / alloca)")
                }
            }
            split("printf sprintf vsprintf puts putchar", prt, " ")
            for (k in prt) {
                if (has_call(code, prt[k])) {
                    out("ERROR", "R05", prt[k] "() yasak; proje log modulu kullanilmali")
                }
            }
            split("abort exit setjmp longjmp", term, " ")
            for (k in term) {
                if (has_call(code, term[k])) {
                    out("ERROR", "R10", term[k] "() yasak")
                }
            }
            if (has_word(code, "errno")) {
                out("ERROR", "R06", "errno yasak; status_t kullanilmali")
            }
            if (code ~ /while[ \t]*\([ \t]*(1|true|1U)[ \t]*\)/) {
                out("ERROR", "R11", "sonsuz dongu for (;;) ile yazilmali")
            }

            if (has_word(code, "int") || has_word(code, "long") || has_word(code, "short") || has_word(code, "unsigned") || has_word(code, "signed")) {
                out("WARN", "W01", "plain int/long/short/unsigned: yalnizca korunmus API sinirinda ve kanitlanmis aralikla kabul edilir")
            }
            if (has_word(code, "goto")) {
                out("ERROR", "R12", "goto yasak (CS-1.7)")
            }
            if (has_word(code, "continue")) {
                out("WARN", "W08", "continue: dongu yeniden yapilandirilabilir mi")
            }
            if (match(" " code, /[^A-Za-z0-9_][gsp]_[a-z][A-Za-z0-9_]*/)) {
                out("WARN", "W05", "g_/s_/p_ oneki repo kararina aykiri olabilir")
            }
            if (code ~ /(NULL|true|false|[^A-Za-z0-9_][0-9][0-9A-Fa-fxXuUlL]*)[ \t]*[=!]=[ \t]*[A-Za-z_(]/) {
                out("WARN", "W06", "Yoda kosulu olabilir; degisken solda olmali")
            }
            if (has_word(code, "switch")) { switch_count++ }
            if (code ~ /(^|[^A-Za-z0-9_])default[ \t]*:/) { default_count++ }
            if (has_word(code, "volatile")) {
                out("INFO", "I01", "volatile: concurrency-isr-auditor kapsaminda incelenmeli")
            }
        }
        END {
            if (switch_count > default_count) {
                printf "%s:%d: WARN [W02] %d switch, %d default; her switch default icermeli\n", file, NR, switch_count, default_count
            }
        }
    ' "$file"
done > "${TMPDIR:-/tmp}/check-rules.$$" || true

cat "${TMPDIR:-/tmp}/check-rules.$$"
error_count=$(grep -c ': ERROR \[' "${TMPDIR:-/tmp}/check-rules.$$" || true)
warn_count=$(grep -c ': WARN \[' "${TMPDIR:-/tmp}/check-rules.$$" || true)
rm -f "${TMPDIR:-/tmp}/check-rules.$$"

printf 'Summary: %s ERROR, %s WARN\n' "$error_count" "$warn_count"

if [ "$error_count" -gt 0 ]; then
    exit 1
fi

exit 0

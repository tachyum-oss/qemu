#!/bin/sh
#
# Completeness check for the hand-typed INSN() translation table.
#
# tachyum_insn_init_translation_table() in translate.c binds a translator to
# every opcode with ~1800 hand-typed INSN(NAME) lines.  Nothing used to check
# that list against the INSN_* enum in the (binutils-generated) opcode header,
# so a forgotten line for a newly synced opcode was invisible at build time --
# it only surfaced at run time as an untranslatable-instruction fault.
#
# This is the mirror of the guard mk_qemu already applies in the other
# direction (tcg-target.c.inc must not reference an undefined INSN_*).
#
# Opcodes that deliberately have no translator are listed in the allowlist,
# which is kept exact: an entry that becomes registered, or that disappears
# from the enum, is reported too, so the file cannot rot.
#
# Usage:
#   check-translate-table.sh <translate.c> <opc-generated.h> <allowlist> [stamp]
#
# $CPP overrides the preprocessor used to expand the table (default "cc -E").

set -eu

if [ $# -lt 3 ] || [ $# -gt 4 ]; then
    echo "usage: $0 <translate.c> <opc-generated.h> <allowlist> [stamp]" >&2
    exit 2
fi

translate_c=$1
opc_h=$2
allowlist=$3
stamp=${4:-}
cpp=${CPP:-cc -E}

for f in "$translate_c" "$opc_h" "$allowlist"; do
    [ -r "$f" ] || { echo "$0: cannot read $f" >&2; exit 2; }
done

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

# --- the opcode enum ------------------------------------------------------
#
# INSN_NONE is the first enumerator and "} TACHYUM_OP_type;" closes the block.
# Each line is either "INSN_FOO," or "INSN_FOO, insn_foo = INSN_FOO,"; only the
# leading enumerator is the canonical name.  INSN_NONE/INSN_LAST are sentinels
# rather than opcodes.
sed -n '/^[[:space:]]*INSN_NONE,/,/^}[[:space:]]*TACHYUM_OP_type;/p' "$opc_h" |
    grep -oE '^[[:space:]]*INSN_[A-Za-z0-9_]+' |
    sed 's/[[:space:]]*//g; s/^INSN_//' |
    grep -vxE 'NONE|LAST' |
    sort -u > "$tmp/enum"

# --- the registration table -----------------------------------------------
#
# A plain grep for "INSN(NAME)" is not enough: some registrations come from
# token-pasting wrapper macros (INSN_AF_ALL expands to 8 INSN() each), so the
# names never appear literally.  Cut the function out and run it through the
# preprocessor instead -- the region carries its own #define of INSN() and of
# every wrapper, so this needs no include path and stays correct however the
# table is later factored.
#
# #if/#else conditionals are stripped rather than evaluated: an opcode
# registered under any build configuration counts as handled, and taking the
# union avoids having to reproduce the build's macro environment here.
sed -n '/^static void tachyum_insn_init_translation_table(void)$/,/^}$/p' \
    "$translate_c" |
    sed -E '/^[[:space:]]*#[[:space:]]*(if|ifdef|ifndef|elif|else|endif)([[:space:]]|$)/d' \
    > "$tmp/table.c"

$cpp -P "$tmp/table.c" 2>/dev/null |
    grep -oE 'tachyum_translate_func\[INSN_[A-Za-z0-9_]+\]' |
    sed 's/.*\[INSN_//; s/\]//' |
    sort -u > "$tmp/registered"

# --- the allowlist --------------------------------------------------------
sed 's/#.*//; s/[[:space:]]//g' "$allowlist" |
    grep -xE '[A-Za-z0-9_]+' |
    sort -u > "$tmp/allowed"

# --- sanity ---------------------------------------------------------------
#
# Every comparison below is a set difference, so a botched extraction would
# read as "nothing to report" rather than as a failure.  Refuse to pass on an
# implausibly small list instead.
enum_n=$(wc -l < "$tmp/enum")
reg_n=$(wc -l < "$tmp/registered")
if [ "$enum_n" -lt 1000 ]; then
    echo "$0: only $enum_n opcodes found in $opc_h -- extraction is broken" >&2
    exit 2
fi
if [ "$reg_n" -lt 1000 ]; then
    echo "$0: only $reg_n registrations found in $translate_c -- extraction" \
         "is broken (is '$cpp' a working preprocessor?)" >&2
    exit 2
fi

# --- report ---------------------------------------------------------------
comm -23 "$tmp/enum" "$tmp/registered" | comm -23 - "$tmp/allowed" > "$tmp/missing"
comm -13 "$tmp/enum" "$tmp/registered" > "$tmp/bogus"
comm -12 "$tmp/allowed" "$tmp/registered" > "$tmp/now_done"
comm -23 "$tmp/allowed" "$tmp/enum" > "$tmp/gone"

rc=0
report() # <file> <message>
{
    [ -s "$1" ] || return 0
    rc=1
    echo "" >&2
    echo "$2" >&2
    sed 's/^/    /' "$1" >&2
}

report "$tmp/missing" \
"error: opcodes with no translator and no allowlist entry.
Give each one a tachyum_insn_translate_<NAME>() plus an INSN(<NAME>) line in
tachyum_insn_init_translation_table(), or list it in $allowlist:"

report "$tmp/bogus" \
"error: registrations for opcodes the enum does not define.
$translate_c is out of sync with $opc_h:"

report "$tmp/now_done" \
"error: allowlisted opcodes that are now registered.
Drop these from $allowlist:"

report "$tmp/gone" \
"error: allowlisted opcodes the enum no longer defines.
Drop these from $allowlist:"

if [ $rc -ne 0 ]; then
    echo "" >&2
    echo "translation-table completeness check failed" >&2
    exit 1
fi

[ -z "$stamp" ] || : > "$stamp"
exit 0

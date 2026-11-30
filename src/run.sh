#!/bin/bash
#
# run_experiments.sh -- run the design-space sweeps for the report and record
#                       the results as CSV files for plotting in MATLAB.
#
#   Experiment 1 (A.1, graphs "gcc, ROB=512" and "perl, ROB=512"):
#       ROB_SIZE fixed at 512, IQ_SIZE = 8..256, WIDTH = 1,2,4,8
#
#   Section A.2 table:
#       for each benchmark and WIDTH, the minimum IQ_SIZE that still achieves
#       within 6% of the IPC at the largest IQ_SIZE (256)
#
#   Experiment 2 (B.4, graphs "gcc/perl, optimized IQ_SIZE per WIDTH"):
#       ROB_SIZE = 32..512, WIDTH = 1,2,4,8, each benchmark/WIDTH using its
#       own optimized IQ_SIZE from the A.2 table
#
# Usage:
#   ./run_experiments.sh              # everything (experiment 1, A.2, then 2)
#   ./run_experiments.sh part1        # experiment 1 only
#   ./run_experiments.sh part2        # A.2 table + experiment 2 only
#   ./run_experiments.sh table        # just recompute/print the A.2 table
#
# Overridable from the environment, e.g.:
#   GCC_TRACE=traces/gcc_trace.txt PERL_TRACE=traces/perl_trace.txt ./run_experiments.sh
#   OPT_IQ_FILE=my_a2_table.csv ./run_experiments.sh part2
#

set -eu
set -o pipefail

# ------------------------------------------------------------------ #
# Configuration                                                      #
# ------------------------------------------------------------------ #

SIM=${SIM:-./sim}
GCC_TRACE=/Users/macuser/Desktop/Fall_26_Classes/ECE563_Microarch/Project03/Res_draft/proj3-traces/val_trace_gcc1
PERL_TRACE=/Users/macuser/Desktop/Fall_26_Classes/ECE563_Microarch/Project03/Res_draft/proj3-traces/val_trace_perl1
OUTDIR=${OUTDIR:-results}

# Experiment 1: IPC vs IQ_SIZE, ROB_SIZE held at 512 so it is not a bottleneck
ROB_FIXED=512
IQ_LIST="8 16 32 64 128 256"
WIDTH_LIST="1 2 4 8"

# Experiment 2: IPC vs ROB_SIZE
ROB_LIST="32 64 128 256 512"

# Section A.2 criterion: the minimum IQ_SIZE whose IPC is within this
# percentage of the IPC at the largest IQ_SIZE in IQ_LIST.
A2_PCT=${A2_PCT:-6}

# Optionally supply your own A.2 table instead of deriving it.
# Format: a CSV whose first three columns are benchmark,width,opt_iq
# (a header line is skipped).
OPT_IQ_FILE=${OPT_IQ_FILE:-}

CSV1=$OUTDIR/exp1_ipc_vs_iq.csv
CSV2=$OUTDIR/exp2_ipc_vs_rob.csv
OPTCSV=$OUTDIR/opt_iq.csv

CSV_HEADER="benchmark,rob,iq,width,instructions,cycles,ipc"
BENCH_LIST="gcc perl"

# ------------------------------------------------------------------ #
# Helpers                                                            #
# ------------------------------------------------------------------ #

die() { printf 'ERROR: %s\n' "$*" >&2; exit 1; }

trace_for() {
    case "$1" in
        gcc)  printf '%s' "$GCC_TRACE" ;;
        perl) printf '%s' "$PERL_TRACE" ;;
        *)    die "unknown benchmark '$1'" ;;
    esac
}

check_inputs() {
    [ -x "$SIM" ] || die "simulator '$SIM' not found or not executable (run make)"
    [ -r "$GCC_TRACE" ]  || die "gcc trace '$GCC_TRACE' not readable (set GCC_TRACE=...)"
    [ -r "$PERL_TRACE" ] || die "perl trace '$PERL_TRACE' not readable (set PERL_TRACE=...)"
    mkdir -p "$OUTDIR"
}

# run_one <bench> <trace> <rob> <iq> <width> <csvfile>
#
# IPC is recomputed here from the exact instruction and cycle counts, because
# the simulator prints IPC rounded to two decimals -- too coarse for plotting
# and too coarse for the 6% comparison in A.2.
run_one() {
    local bench=$1 trace=$2 rob=$3 iq=$4 width=$5 csv=$6
    local summary instrs cycles ipc

    summary=$("$SIM" "$rob" "$iq" "$width" "$trace" \
              | grep -E '^# (Dynamic Instruction Count|Cycles)') \
        || die "simulator run failed: $bench ROB=$rob IQ=$iq WIDTH=$width"

    instrs=$(awk -F= '/Dynamic Instruction Count/ {gsub(/[^0-9]/, "", $2); print $2}' <<<"$summary")
    cycles=$(awk -F= '/^# Cycles/ {gsub(/[^0-9]/, "", $2); print $2}' <<<"$summary")

    [ -n "$instrs" ] || die "could not parse instruction count: $bench ROB=$rob IQ=$iq WIDTH=$width"
    [ -n "$cycles" ] && [ "$cycles" -gt 0 ] \
        || die "could not parse cycle count: $bench ROB=$rob IQ=$iq WIDTH=$width"

    ipc=$(awk -v a="$instrs" -v b="$cycles" 'BEGIN { printf "%.6f", a / b }')

    printf '%s,%d,%d,%d,%s,%s,%s\n' \
           "$bench" "$rob" "$iq" "$width" "$instrs" "$cycles" "$ipc" >> "$csv"
    printf '  %-4s ROB=%-4d IQ=%-4d WIDTH=%-2d  IPC = %s\n' \
           "$bench" "$rob" "$iq" "$width" "$ipc" >&2
}

# ------------------------------------------------------------------ #
# Experiment 1: IPC vs IQ_SIZE at ROB_SIZE = 512                      #
# ------------------------------------------------------------------ #

do_part1() {
    printf '\n=== Experiment 1: IPC vs IQ_SIZE, ROB_SIZE = %d ===\n' "$ROB_FIXED" >&2
    printf '%s\n' "$CSV_HEADER" > "$CSV1"

    local bench trace w iq
    for bench in $BENCH_LIST; do
        trace=$(trace_for "$bench")
        for w in $WIDTH_LIST; do
            for iq in $IQ_LIST; do
                run_one "$bench" "$trace" "$ROB_FIXED" "$iq" "$w" "$CSV1"
            done
        done
    done
    printf 'wrote %s\n' "$CSV1" >&2
}

# ------------------------------------------------------------------ #
# Section A.2: optimized IQ_SIZE per benchmark per WIDTH              #
#                                                                     #
# "the minimum IQ_SIZE that still achieves within 6% of the IPC of    #
#  the largest IQ_SIZE (256)", tabulated separately for each benchmark #
# ------------------------------------------------------------------ #

derive_opt_iq() {
    awk -F, -v iqs="$IQ_LIST" -v ws="$WIDTH_LIST" -v benches="$BENCH_LIST" \
            -v pct="$A2_PCT" '
        NR > 1 { ipc[$1 "," $4 "," $3] = $7 + 0 }
        END {
            ni = split(iqs,    IQ, " ")
            nw = split(ws,     W,  " ")
            nb = split(benches, B, " ")
            iqmax = IQ[ni]
            frac  = 1 - pct / 100

            print "benchmark,width,opt_iq,ipc_at_opt_iq,ipc_at_iq" iqmax ",pct_of_max"
            for (bi = 1; bi <= nb; bi++) {
                b = B[bi]
                for (j = 1; j <= nw; j++) {
                    w   = W[j]
                    ref = ipc[b "," w "," iqmax]
                    if (ref <= 0) {
                        print "ERROR: no experiment-1 data for " b \
                              " WIDTH=" w " IQ_SIZE=" iqmax > "/dev/stderr"
                        exit 1
                    }
                    chosen = iqmax
                    for (i = 1; i <= ni; i++) {
                        if (ipc[b "," w "," IQ[i]] >= frac * ref) {
                            chosen = IQ[i]
                            break
                        }
                    }
                    printf "%s,%d,%d,%.6f,%.6f,%.2f\n", b, w, chosen, \
                           ipc[b "," w "," chosen], ref, \
                           100 * ipc[b "," w "," chosen] / ref
                }
            }
        }' "$CSV1"
}

print_a2_table() {
    printf '\n--- Section A.2 table: minimum IQ_SIZE within %s%% of the IPC at IQ_SIZE=256 ---\n' \
           "$A2_PCT" >&2
    awk -F, -v ws="$WIDTH_LIST" '
        NR > 1 { iq[$1 "," $2] = $3; pc[$1 "," $2] = $6 }
        END {
            nw = split(ws, W, " ")
            printf "%-10s %-16s %-16s\n", "", "gcc", "perl"
            for (j = 1; j <= nw; j++) {
                w = W[j]
                printf "WIDTH = %-2s %-4s (%5s%%)   %-4s (%5s%%)\n", w, \
                       iq["gcc,"  w], pc["gcc,"  w], \
                       iq["perl," w], pc["perl," w]
            }
        }' "$OPTCSV" >&2
    printf -- '---------------------------------------------------------------\n\n' >&2
}

resolve_opt_iq() {
    if [ -n "$OPT_IQ_FILE" ]; then
        [ -r "$OPT_IQ_FILE" ] || die "OPT_IQ_FILE '$OPT_IQ_FILE' not readable"
        OPTCSV=$OPT_IQ_FILE
        printf 'using the A.2 table supplied in %s\n' "$OPTCSV" >&2
    else
        [ -f "$CSV1" ] || die "need $CSV1 to derive the A.2 table: run part1 first, or set OPT_IQ_FILE"
        derive_opt_iq > "$OPTCSV"
        printf 'wrote %s\n' "$OPTCSV" >&2
        print_a2_table
    fi
}

opt_iq_for() {   # <bench> <width>
    local v
    v=$(awk -F, -v b="$1" -v w="$2" 'NR > 1 && $1 == b && $2 == w { print $3 }' "$OPTCSV")
    [ -n "$v" ] || die "no optimized IQ_SIZE for $1 WIDTH=$2 in $OPTCSV"
    printf '%s' "$v"
}

# ------------------------------------------------------------------ #
# Experiment 2: IPC vs ROB_SIZE at the optimized IQ_SIZE per WIDTH    #
# ------------------------------------------------------------------ #

do_part2() {
    resolve_opt_iq

    printf '=== Experiment 2: IPC vs ROB_SIZE, optimized IQ_SIZE per WIDTH ===\n' >&2
    printf '%s\n' "$CSV_HEADER" > "$CSV2"

    local bench trace w iq rob
    for bench in $BENCH_LIST; do
        trace=$(trace_for "$bench")
        for w in $WIDTH_LIST; do
            iq=$(opt_iq_for "$bench" "$w")
            for rob in $ROB_LIST; do
                run_one "$bench" "$trace" "$rob" "$iq" "$w" "$CSV2"
            done
        done
    done
    printf 'wrote %s\n' "$CSV2" >&2
}

# ------------------------------------------------------------------ #
# Entry point                                                        #
# ------------------------------------------------------------------ #

case "${1:-all}" in
    all)   check_inputs; do_part1; do_part2 ;;
    part1) check_inputs; do_part1 ;;
    part2) check_inputs; do_part2 ;;
    table) mkdir -p "$OUTDIR"; resolve_opt_iq ;;
    -h|--help|help)
        sed -n '2,30p' "$0"
        exit 0 ;;
    *)
        die "unknown argument '$1' (expected: all, part1, part2, table)" ;;
esac

printf '\nDone. CSV files are in %s/\n' "$OUTDIR" >&2
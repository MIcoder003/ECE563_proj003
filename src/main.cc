/*
 * main.cc
 *
 * Command-line front end for the out-of-order superscalar simulator:
 *
 *   sim <ROB_SIZE> <IQ_SIZE> <WIDTH> <tracefile>
 */

#include "sim.h"

#include <cstdio>
#include <cstdlib>

static void print_results(int argc, char *argv[], const Processor &cpu)
{
    printf("# === Simulator Command =========\n");
    printf("# ");
    for (int k = 0; k < argc; k++)
        printf("%s ", argv[k]);
    printf("\n");

    printf("# === Processor Configuration ===\n");
    printf("# ROB_SIZE = %s\n", argv[1]);
    printf("# IQ_SIZE  = %s\n", argv[2]);
    printf("# WIDTH    = %s\n", argv[3]);

    printf("# === Simulation Results ========\n");
    printf("# Dynamic Instruction Count    = %llu\n", cpu.retired_count());
    printf("# Cycles                       = %lld\n", cpu.cycle_count());
    printf("# Instructions Per Cycle (IPC) = %.2f\n", cpu.ipc());
}

int main(int argc, char *argv[])
{
    if (argc != 5) {
        fprintf(stderr,
                "Usage: %s <ROB_SIZE> <IQ_SIZE> <WIDTH> <tracefile>\n",
                argv[0]);
        return EXIT_FAILURE;
    }

    int rob_size = atoi(argv[1]);
    int iq_size  = atoi(argv[2]);
    int width    = atoi(argv[3]);
    const char *tracename = argv[4];

    if (rob_size <= 0 || iq_size <= 0 || width <= 0) {
        fprintf(stderr, "Error: ROB_SIZE, IQ_SIZE and WIDTH must be > 0\n");
        return EXIT_FAILURE;
    }

    /* A dispatch bundle moves into the IQ all-or-nothing, and a rename
     * bundle needs ROB entries for every one of its instructions, so a
     * machine with fewer IQ or ROB entries than WIDTH would deadlock. */
    if (iq_size < width || rob_size < width) {
        fprintf(stderr, "Error: IQ_SIZE and ROB_SIZE must be >= WIDTH\n");
        return EXIT_FAILURE;
    }

    FILE *trace = fopen(tracename, "r");
    if (!trace) {
        fprintf(stderr, "Error: could not open trace file %s\n", tracename);
        return EXIT_FAILURE;
    }

    Processor cpu(rob_size, iq_size, width, trace);
    cpu.run();

    fclose(trace);

    print_results(argc, argv, cpu);

    return EXIT_SUCCESS;
}
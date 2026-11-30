/*
 * sim.h
 *
 * Class interfaces for an out-of-order superscalar processor simulator.
 *
 * Pipeline: FE -> DE -> RN -> RR -> DI -> IS -> EX -> WB -> RT
 *
 * Only the dynamic scheduling mechanism is modeled in detail; caches and
 * branch prediction are assumed perfect.
 */

#ifndef SIM_H
#define SIM_H

#include <cstdio>
#include <vector>

/* Number of architectural registers in the ISA (r0 - r66). */
#define NUM_ARCH_REGS 67

/* Pipeline-stage indices, used to index the per-instruction timing array. */
enum stage_t {
    S_FE = 0,   /* Fetch         */
    S_DE,       /* Decode        */
    S_RN,       /* Rename        */
    S_RR,       /* Register Read */
    S_DI,       /* Dispatch      */
    S_IS,       /* Issue         */
    S_EX,       /* Execute       */
    S_WB,       /* Writeback     */
    S_RT,       /* Retire        */
    NUM_STAGES
};

/* ================================================================== */
/* Instruction                                                        */
/* ================================================================== */

class Instruction {
public:
    Instruction();
    Instruction(unsigned long long seq, unsigned long pc,
                int op, int dst, int src1, int src2);

    /* Execution latency of an operation type: 0 -> 1, 1 -> 2, 2 -> 5. */
    static int latency_of(int op);

    /* Record the first cycle spent in a stage. */
    void set_begin(stage_t s, long long c) { begin_[s] = c; }
    long long begin(stage_t s) const       { return begin_[s]; }

    /* The cycle in which the instruction actually commits.  An instruction
     * enters the Retire stage (i.e. waits ready in the ROB) the cycle after
     * writeback, but commits only once it reaches the ROB head, so the two
     * cycles differ whenever an older instruction is still in flight. */
    void set_retire_cycle(long long c) { retire_cycle_ = c; }
    long long retire_cycle() const     { return retire_cycle_; }

    /* True once both renamed source operands are available. */
    bool ready() const { return src1_rdy_ && src2_rdy_; }

    /* Mark any source produced by ROB entry "tag" as available.
     * Returns true if this instruction was waiting on that tag. */
    bool wakeup(int tag);

    /* Re-check readiness against the ROB ready flags (Register Read). */
    void refresh_ready(const class ReorderBuffer &rob);

    /* Rename the sources against the RMT, then redefine the destination. */
    void rename_sources(const class RenameMapTable &rmt,
                        const class ReorderBuffer &rob);

    /* Print the per-instruction timing line in the required format. */
    void print() const;

    /* --- accessors --- */
    unsigned long long seq() const { return seq_; }
    unsigned long pc() const       { return pc_; }
    int op() const                 { return op_; }
    int dst() const                { return dst_; }
    int src1() const               { return src1_; }
    int src2() const               { return src2_; }
    int latency() const            { return lat_; }

    int  rob_index() const         { return rob_idx_; }
    void set_rob_index(int idx)    { rob_idx_ = idx; }

    /* Cycle on which this instruction leaves the Execute stage. */
    long long last_execute_cycle() const { return begin_[S_EX] + lat_ - 1; }

private:
    unsigned long long seq_;      /* dynamic instruction number = age    */
    unsigned long      pc_;
    int op_;
    int dst_, src1_, src2_;       /* architectural register numbers      */
    int lat_;                     /* execution latency                   */

    int  rob_idx_;                /* ROB entry allocated at rename       */
    int  src1_tag_, src2_tag_;    /* producing ROB entry, -1 => from ARF */
    bool src1_rdy_, src2_rdy_;

    long long begin_[NUM_STAGES]; /* first cycle in each pipeline stage  */
    long long retire_cycle_;      /* cycle in which it commits           */
};

/* ================================================================== */
/* Rename Map Table                                                   */
/* ================================================================== */

class RenameMapTable {
public:
    RenameMapTable();

    bool valid(int areg) const { return table_[areg].valid; }
    int  tag(int areg) const   { return table_[areg].tag; }

    /* Point an architectural register at the ROB entry producing it. */
    void rename(int areg, int rob_idx);

    /* Drop the mapping when ROB entry "rob_idx" commits to the ARF, but
     * only if a younger instruction has not since redefined the register. */
    void commit(int areg, int rob_idx);

private:
    struct entry_t {
        bool valid;
        int  tag;
    };
    entry_t table_[NUM_ARCH_REGS];
};

/* ================================================================== */
/* Reorder Buffer (circular FIFO)                                     */
/* ================================================================== */

class ReorderBuffer {
public:
    explicit ReorderBuffer(int size);

    int  size() const          { return size_; }
    int  count() const         { return count_; }
    int  free_entries() const  { return size_ - count_; }
    bool empty() const         { return count_ == 0; }

    /* Allocate the tail entry for an instruction; returns its index. */
    int allocate(const Instruction &inst);

    /* Writeback: the result is available, so the entry becomes ready.
     * The instruction is stored again to keep its timing info current. */
    void mark_ready(int idx, const Instruction &inst);

    bool is_ready(int idx) const { return entry_[idx].ready; }
    int  dst_of(int idx) const   { return entry_[idx].dst; }

    /* --- head of the buffer, i.e. the oldest in-flight instruction --- */
    bool head_ready() const { return count_ > 0 && entry_[head_].ready; }
    int  head_index() const { return head_; }
    Instruction &head_instruction() { return entry_[head_].inst; }
    void pop_head();

private:
    struct entry_t {
        bool        ready;  /* result written back?            */
        int         dst;    /* architectural dest, -1 if none  */
        Instruction inst;   /* carries timing info for output  */
    };

    int size_, head_, tail_, count_;
    std::vector<entry_t> entry_;
};

/* ================================================================== */
/* Pipeline register: a bundle of instructions (DE, RN, RR, DI, WB)   */
/* ================================================================== */

class PipelineRegister {
public:
    explicit PipelineRegister(int capacity = 0);

    bool     empty() const { return bundle_.empty(); }
    unsigned size() const  { return (unsigned)bundle_.size(); }
    void     clear()       { bundle_.clear(); }

    Instruction       &operator[](unsigned k)       { return bundle_[k]; }
    const Instruction &operator[](unsigned k) const { return bundle_[k]; }

    void push(const Instruction &i) { bundle_.push_back(i); }

    /* Move the whole bundle into "dst", stamping the begin cycle of the
     * stage that "dst" feeds.  This register is left empty. */
    void transfer_to(PipelineRegister &dst, stage_t s, long long cycle);

    /* Wake up any instruction in this bundle waiting on ROB entry "tag". */
    void wakeup(int tag);

private:
    std::vector<Instruction> bundle_;
};

/* ================================================================== */
/* Issue Queue                                                        */
/* ================================================================== */

class IssueQueue {
public:
    explicit IssueQueue(int size);

    int  free_entries() const { return size_ - (int)queue_.size(); }
    bool empty() const        { return queue_.empty(); }

    void insert(const Instruction &i) { queue_.push_back(i); }

    /* Remove up to "width" oldest ready instructions, appending them to
     * "issued".  The queue is kept in program order, so one pass suffices. */
    void select_ready(int width, std::vector<Instruction> &issued);

    void wakeup(int tag);

private:
    int size_;
    std::vector<Instruction> queue_;
};

/* ================================================================== */
/* Execute stage: the function-unit pipelines                         */
/* ================================================================== */

class ExecuteList {
public:
    explicit ExecuteList(int capacity = 0);

    bool empty() const { return list_.empty(); }

    void add(const Instruction &i) { list_.push_back(i); }

    /* Remove the instructions whose last execution cycle is "cycle" and
     * append them to "finished". */
    void collect_finished(long long cycle, std::vector<Instruction> &finished);

private:
    std::vector<Instruction> list_;
};

/* ================================================================== */
/* The processor itself                                               */
/* ================================================================== */

class Processor {
public:
    Processor(int rob_size, int iq_size, int width, FILE *trace);

    /* Run to completion; per-instruction timing is printed as instructions
     * retire, i.e. in program order. */
    void run();

    unsigned long long retired_count() const { return retired_; }
    long long          cycle_count() const   { return cycle_; }
    double             ipc() const;

private:
    /* Pipeline stages, called in reverse order each cycle. */
    void Retire();
    void Writeback();
    void Execute();
    void Issue();
    void Dispatch();
    void RegRead();
    void Rename();
    void Decode();
    void Fetch();
    bool Advance_Cycle();

    /* A producer in its last execution cycle wakes its dependents in the
     * IQ, in the dispatch bundle and in the register-read bundle.  All
     * three are required to avoid deadlock. */
    void wakeup_dependents(int tag);

    bool pipeline_empty() const;

    /* --- configuration --- */
    int   rob_size_, iq_size_, width_;
    FILE *trace_;

    /* --- state --- */
    long long          cycle_;
    bool               trace_done_;
    unsigned long long seq_counter_;
    unsigned long long retired_;

    PipelineRegister DE_, RN_, RR_, DI_, WB_;
    IssueQueue       IQ_;
    ExecuteList      execute_list_;
    ReorderBuffer    ROB_;
    RenameMapTable   RMT_;
};

#endif /* SIM_H */
/*
 * sim.cc
 *
 * Implementation of the out-of-order superscalar processor simulator.
 */

#include "sim.h"

#include <cstdlib>

/* ================================================================== */
/* Instruction                                                        */
/* ================================================================== */

Instruction::Instruction()
    : seq_(0), pc_(0), op_(0), dst_(-1), src1_(-1), src2_(-1), lat_(1),
      rob_idx_(-1), src1_tag_(-1), src2_tag_(-1),
      src1_rdy_(false), src2_rdy_(false), retire_cycle_(0)
{
    for (int s = 0; s < NUM_STAGES; s++)
        begin_[s] = 0;
}

Instruction::Instruction(unsigned long long seq, unsigned long pc,
                         int op, int dst, int src1, int src2)
    : seq_(seq), pc_(pc), op_(op), dst_(dst), src1_(src1), src2_(src2),
      lat_(latency_of(op)),
      rob_idx_(-1), src1_tag_(-1), src2_tag_(-1),
      src1_rdy_(false), src2_rdy_(false), retire_cycle_(0)
{
    for (int s = 0; s < NUM_STAGES; s++)
        begin_[s] = 0;
}

int Instruction::latency_of(int op)
{
    switch (op) {
        case 0:  return 1;
        case 1:  return 2;
        case 2:  return 5;
        default: return 1;
    }
}

bool Instruction::wakeup(int tag)
{
    bool hit = false;

    if (!src1_rdy_ && src1_tag_ == tag) { src1_rdy_ = true; hit = true; }
    if (!src2_rdy_ && src2_tag_ == tag) { src2_rdy_ = true; hit = true; }

    return hit;
}

void Instruction::refresh_ready(const ReorderBuffer &rob)
{
    /* A producer that wrote back before this instruction reached Register
     * Read never sent it a wakeup, so consult the ROB ready flags. */
    if (!src1_rdy_ && src1_tag_ != -1 && rob.is_ready(src1_tag_))
        src1_rdy_ = true;
    if (!src2_rdy_ && src2_tag_ != -1 && rob.is_ready(src2_tag_))
        src2_rdy_ = true;
}

void Instruction::rename_sources(const RenameMapTable &rmt,
                                 const ReorderBuffer &rob)
{
    /* An architectural register with no valid mapping is read from the ARF
     * and is therefore available immediately. */
    if (src1_ != -1 && rmt.valid(src1_)) {
        src1_tag_ = rmt.tag(src1_);
        src1_rdy_ = rob.is_ready(src1_tag_);
    } else {
        src1_tag_ = -1;
        src1_rdy_ = true;
    }

    if (src2_ != -1 && rmt.valid(src2_)) {
        src2_tag_ = rmt.tag(src2_);
        src2_rdy_ = rob.is_ready(src2_tag_);
    } else {
        src2_tag_ = -1;
        src2_rdy_ = true;
    }
}

void Instruction::print() const
{
    long long dur[NUM_STAGES];

    /* Time spent in a stage = begin cycle of the next stage - begin cycle
     * of this stage.  Writeback is therefore always 1 cycle: the ROB is the
     * pipeline register feeding Retire, so an instruction waiting there for
     * in-order commit is already in the Retire stage. */
    for (int s = S_FE; s < S_RT; s++)
        dur[s] = begin_[s + 1] - begin_[s];
    dur[S_RT] = retire_cycle_ - begin_[S_RT] + 1;

    printf("%llu fu{%d} src{%d,%d} dst{%d} "
           "FE{%lld,%lld} DE{%lld,%lld} RN{%lld,%lld} RR{%lld,%lld} "
           "DI{%lld,%lld} IS{%lld,%lld} EX{%lld,%lld} WB{%lld,%lld} "
           "RT{%lld,%lld}\n",
           seq_, op_, src1_, src2_, dst_,
           begin_[S_FE], dur[S_FE],
           begin_[S_DE], dur[S_DE],
           begin_[S_RN], dur[S_RN],
           begin_[S_RR], dur[S_RR],
           begin_[S_DI], dur[S_DI],
           begin_[S_IS], dur[S_IS],
           begin_[S_EX], dur[S_EX],
           begin_[S_WB], dur[S_WB],
           begin_[S_RT], dur[S_RT]);
}

/* ================================================================== */
/* Rename Map Table                                                   */
/* ================================================================== */

RenameMapTable::RenameMapTable()
{
    for (int r = 0; r < NUM_ARCH_REGS; r++) {
        table_[r].valid = false;
        table_[r].tag   = -1;
    }
}

void RenameMapTable::rename(int areg, int rob_idx)
{
    table_[areg].valid = true;
    table_[areg].tag   = rob_idx;
}

void RenameMapTable::commit(int areg, int rob_idx)
{
    if (table_[areg].valid && table_[areg].tag == rob_idx)
        table_[areg].valid = false;
}

/* ================================================================== */
/* Reorder Buffer                                                     */
/* ================================================================== */

ReorderBuffer::ReorderBuffer(int size)
    : size_(size), head_(0), tail_(0), count_(0)
{
    entry_.resize(size_);
    for (int k = 0; k < size_; k++) {
        entry_[k].ready = false;
        entry_[k].dst   = -1;
    }
}

int ReorderBuffer::allocate(const Instruction &inst)
{
    int idx = tail_;

    entry_[idx].ready = false;
    entry_[idx].dst   = inst.dst();
    entry_[idx].inst  = inst;

    tail_ = (tail_ + 1) % size_;
    count_++;

    return idx;
}

void ReorderBuffer::mark_ready(int idx, const Instruction &inst)
{
    entry_[idx].ready = true;
    entry_[idx].inst  = inst;
}

void ReorderBuffer::pop_head()
{
    entry_[head_].ready = false;
    head_  = (head_ + 1) % size_;
    count_--;
}

/* ================================================================== */
/* Pipeline register                                                  */
/* ================================================================== */

PipelineRegister::PipelineRegister(int capacity)
{
    if (capacity > 0)
        bundle_.reserve(capacity);
}

void PipelineRegister::transfer_to(PipelineRegister &dst, stage_t s,
                                   long long cycle)
{
    for (unsigned k = 0; k < bundle_.size(); k++) {
        bundle_[k].set_begin(s, cycle + 1);
        dst.push(bundle_[k]);
    }
    bundle_.clear();
}

void PipelineRegister::wakeup(int tag)
{
    for (unsigned k = 0; k < bundle_.size(); k++)
        bundle_[k].wakeup(tag);
}

/* ================================================================== */
/* Issue Queue                                                        */
/* ================================================================== */

IssueQueue::IssueQueue(int size) : size_(size)
{
    queue_.reserve(size_);
}

void IssueQueue::select_ready(int width, std::vector<Instruction> &issued)
{
    /* Dispatch appends in program order and issue only removes entries, so
     * the queue is always sorted by sequence number.  One pass therefore
     * picks exactly the "width" oldest ready instructions. */
    std::vector<Instruction> remaining;
    remaining.reserve(queue_.size());

    int n = 0;
    for (unsigned k = 0; k < queue_.size(); k++) {
        if (n < width && queue_[k].ready()) {
            issued.push_back(queue_[k]);
            n++;
        } else {
            remaining.push_back(queue_[k]);
        }
    }
    queue_.swap(remaining);
}

void IssueQueue::wakeup(int tag)
{
    for (unsigned k = 0; k < queue_.size(); k++)
        queue_[k].wakeup(tag);
}

/* ================================================================== */
/* Execute list                                                       */
/* ================================================================== */

ExecuteList::ExecuteList(int capacity)
{
    if (capacity > 0)
        list_.reserve(capacity);
}

void ExecuteList::collect_finished(long long cycle,
                                   std::vector<Instruction> &finished)
{
    std::vector<Instruction> still_running;
    still_running.reserve(list_.size());

    for (unsigned k = 0; k < list_.size(); k++) {
        if (list_[k].last_execute_cycle() == cycle)
            finished.push_back(list_[k]);
        else
            still_running.push_back(list_[k]);
    }
    list_.swap(still_running);
}

/* ================================================================== */
/* Processor                                                          */
/* ================================================================== */

Processor::Processor(int rob_size, int iq_size, int width, FILE *trace)
    : rob_size_(rob_size), iq_size_(iq_size), width_(width), trace_(trace),
      cycle_(0), trace_done_(false), seq_counter_(0), retired_(0),
      DE_(width), RN_(width), RR_(width), DI_(width), WB_(width * 5),
      IQ_(iq_size), execute_list_(width * 5), ROB_(rob_size)
{
}

double Processor::ipc() const
{
    if (cycle_ == 0)
        return 0.0;
    return (double)retired_ / (double)cycle_;
}

void Processor::run()
{
    do {
        Retire();
        Writeback();
        Execute();
        Issue();
        Dispatch();
        RegRead();
        Rename();
        Decode();
        Fetch();
    } while (Advance_Cycle());
}

/* ------------------------------------------------------------------ */

/* Retire up to WIDTH consecutive ready instructions from the ROB head. */
void Processor::Retire()
{
    for (int n = 0; n < width_; n++) {
        if (!ROB_.head_ready())
            break;

        int          idx  = ROB_.head_index();
        Instruction &inst = ROB_.head_instruction();

        inst.set_retire_cycle(cycle_);
        inst.print();

        /* Committing the value to the ARF releases the rename mapping. */
        if (ROB_.dst_of(idx) != -1)
            RMT_.commit(ROB_.dst_of(idx), idx);

        ROB_.pop_head();
        retired_++;
    }
}

/* Mark every instruction of the writeback bundle ready in the ROB. */
void Processor::Writeback()
{
    for (unsigned k = 0; k < WB_.size(); k++) {
        /* Writeback occupies exactly this cycle; from the next cycle the
         * instruction waits in the ROB, which is the Retire stage. */
        WB_[k].set_begin(S_RT, cycle_ + 1);
        ROB_.mark_ready(WB_[k].rob_index(), WB_[k]);
    }

    WB_.clear();
}

/* Move instructions finishing execution this cycle into WB and wake up
 * their dependents. */
void Processor::Execute()
{
    std::vector<Instruction> finished;

    execute_list_.collect_finished(cycle_, finished);

    for (unsigned k = 0; k < finished.size(); k++) {
        finished[k].set_begin(S_WB, cycle_ + 1);
        WB_.push(finished[k]);
        wakeup_dependents(finished[k].rob_index());
    }
}

void Processor::wakeup_dependents(int tag)
{
    IQ_.wakeup(tag);
    DI_.wakeup(tag);
    RR_.wakeup(tag);
}

/* Issue up to WIDTH oldest ready instructions from the IQ. */
void Processor::Issue()
{
    std::vector<Instruction> issued;

    IQ_.select_ready(width_, issued);

    for (unsigned k = 0; k < issued.size(); k++) {
        issued[k].set_begin(S_EX, cycle_ + 1);
        execute_list_.add(issued[k]);
    }
}

/* Move the whole dispatch bundle into the IQ, if it fits. */
void Processor::Dispatch()
{
    if (DI_.empty())
        return;
    if (IQ_.free_entries() < (int)DI_.size())
        return;                         /* not enough free IQ entries */

    for (unsigned k = 0; k < DI_.size(); k++) {
        DI_[k].set_begin(S_IS, cycle_ + 1);
        IQ_.insert(DI_[k]);
    }
    DI_.clear();
}

/* Ascertain the readiness of the renamed source operands, then advance the
 * register-read bundle from RR to DI. */
void Processor::RegRead()
{
    /* Readiness is refreshed every cycle, including while stalled: a
     * producer may have written back in the one-cycle window between its
     * wakeup and the ROB ready flag being set. */
    for (unsigned k = 0; k < RR_.size(); k++)
        RR_[k].refresh_ready(ROB_);

    if (RR_.empty() || !DI_.empty())
        return;                         /* DI cannot accept a bundle */

    RR_.transfer_to(DI_, S_DI, cycle_);
}

/* Allocate ROB entries and rename the bundle, in program order. */
void Processor::Rename()
{
    if (RN_.empty())
        return;
    if (!RR_.empty())
        return;                         /* RR cannot accept a bundle */
    if (ROB_.free_entries() < (int)RN_.size())
        return;                         /* not enough free ROB entries */

    for (unsigned k = 0; k < RN_.size(); k++) {
        Instruction &inst = RN_[k];

        /* (1) allocate an entry in the ROB */
        int idx = ROB_.allocate(inst);
        inst.set_rob_index(idx);

        /* (2) rename the source registers -- before the destination, so
         *     that "add r1, r1, r2" reads the older mapping of r1 */
        inst.rename_sources(RMT_, ROB_);

        /* (3) rename the destination register, if there is one */
        if (inst.dst() != -1)
            RMT_.rename(inst.dst(), idx);

        inst.set_begin(S_RR, cycle_ + 1);
        RR_.push(inst);
    }
    RN_.clear();
}

/* Advance the decode bundle from DE to RN. */
void Processor::Decode()
{
    if (DE_.empty())
        return;
    if (!RN_.empty())
        return;                         /* RN cannot accept a bundle */

    DE_.transfer_to(RN_, S_RN, cycle_);
}

/* Fetch up to WIDTH instructions from the trace into DE. */
void Processor::Fetch()
{
    if (trace_done_)
        return;
    if (!DE_.empty())
        return;                         /* DE cannot accept a bundle */

    for (int n = 0; n < width_; n++) {
        unsigned long pc;
        int op, dst, src1, src2;

        if (fscanf(trace_, "%lx %d %d %d %d",
                   &pc, &op, &dst, &src1, &src2) != 5) {
            trace_done_ = true;
            break;
        }

        Instruction inst(seq_counter_++, pc, op, dst, src1, src2);
        inst.set_begin(S_FE, cycle_);
        inst.set_begin(S_DE, cycle_ + 1);
        DE_.push(inst);
    }
}

bool Processor::pipeline_empty() const
{
    return DE_.empty() && RN_.empty() && RR_.empty() && DI_.empty() &&
           WB_.empty() && IQ_.empty() && execute_list_.empty() &&
           ROB_.empty();
}

/* Advance the simulator cycle; return false once the trace is depleted and
 * the pipeline has drained. */
bool Processor::Advance_Cycle()
{
    cycle_++;

    if (trace_done_ && pipeline_empty())
        return false;

    return true;
}
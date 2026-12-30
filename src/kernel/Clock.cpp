#include "kernel/Clock.hpp"

namespace BoobOS {

void TimerQueue::reset() noexcept {
    while (Thread* t = list_.pop_front()) {
        t->deadline_us = kNoDeadline;
    }
}

uint64_t TimerQueue::next_deadline_us() const noexcept {
    const Thread* head = list_.front();
    return head ? head->deadline_us : kNoDeadline;
}

Status TimerQueue::arm(Thread& thread, uint64_t deadline_us) noexcept {
    if (deadline_us == kNoDeadline) return Status::InvalidArg;
    if (thread.timer_link.is_linked()) return Status::Busy;

    thread.deadline_us = deadline_us;

    // Fast path: empty or later/equal to tail (FIFO on equal deadlines).
    Thread* tail = list_.back();
    if (tail == nullptr || tail->deadline_us <= deadline_us) {
        return list_.push_back(thread);
    }

    // Fast path: strictly earlier than head.
    Thread* head = list_.front();
    if (deadline_us < head->deadline_us) {
        return list_.push_front(thread);
    }

    // Insert in sorted position by rebuilding via a temporary splice.
    // Since TimerQueue is small in v0.x and LinkNode keeps owner/item consistent,
    // walk to the insertion point and rotate suffix cleanly through the API.
    // (Keeps all RawIntrusiveList owner/tail/count invariants intact without raw patching.)
    List suffix;
    while (Thread* cur = list_.front()) {
        if (cur->deadline_us > deadline_us) {
            break;
        }
        (void)list_.pop_front();
        (void)suffix.push_back(*cur);
    }
    (void)suffix.push_back(thread);
    while (Thread* rem = list_.pop_front()) {
        (void)suffix.push_back(*rem);
    }
    while (Thread* item = suffix.pop_front()) {
        (void)list_.push_back(*item);
    }
    return Status::Ok;
}

Status TimerQueue::cancel(Thread& thread) noexcept {
    const Status st = list_.remove(thread);
    if (is_ok(st)) {
        thread.deadline_us = kNoDeadline;
    }
    return st;
}

Thread* TimerQueue::pop_expired(uint64_t now_us) noexcept {
    Thread* head = list_.front();
    if (head == nullptr || head->deadline_us > now_us) {
        return nullptr;
    }
    Thread* popped = list_.pop_front();
    if (popped != nullptr) {
        popped->deadline_us = kNoDeadline;
    }
    return popped;
}

bool TimerQueue::verify_invariants() const noexcept {
    if (!list_.verify_invariants()) return false;
    uint64_t prev_deadline = 0u;
    for (Thread* t = list_.front(); t != nullptr; t = List::next_of(t)) {
        if (t->deadline_us == kNoDeadline) return false;
        if (t->deadline_us < prev_deadline) return false;
        prev_deadline = t->deadline_us;
    }
    return true;
}

}  // namespace BoobOS

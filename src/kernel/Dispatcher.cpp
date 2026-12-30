#include "kernel/Dispatcher.hpp"

namespace BoobOS {

namespace {
bool is_blocked(ThreadState state) noexcept {
    return state >= ThreadState::BlockedSleep && state <= ThreadState::BlockedCond;
}

// A thread may wait for IPC and a deadline at the same time.
void detach_wait(Thread& thread) noexcept {
    if (auto* q = thread.wait_link.owner) q->remove(thread.wait_link);
    if (auto* q = thread.timer_link.owner) q->remove(thread.timer_link);
    thread.blocked_on = nullptr;
    thread.deadline_us = 0;
}
}  // namespace

void Dispatcher::reset() noexcept {
    while (Thread* t = registry_.pop_front()) {
        if (t->ready_link.owner) t->ready_link.owner->remove(t->ready_link);
        detach_wait(*t);
        t->state = ThreadState::Dead;
    }
    ready_lo_ = 0u;
    ready_hi_ = 0u;
    ready_count_ = 0u;
    current_ = nullptr;
    need_resched_ = false;
}

void Dispatcher::set_bit(uint8_t prio) noexcept {
    if (prio < 32u) {
        ready_lo_ |= (1u << prio);
    } else {
        ready_hi_ |= (1u << (prio - 32u));
    }
}

void Dispatcher::clear_bit(uint8_t prio) noexcept {
    if (prio < 32u) {
        ready_lo_ &= ~(1u << prio);
    } else {
        ready_hi_ &= ~(1u << (prio - 32u));
    }
}

int32_t Dispatcher::highest_ready_priority() const noexcept {
    if (ready_hi_ != 0u) {
        return static_cast<int32_t>(63u - static_cast<uint32_t>(std::countl_zero(ready_hi_)));
    }
    if (ready_lo_ != 0u) {
        return static_cast<int32_t>(31u - static_cast<uint32_t>(std::countl_zero(ready_lo_)));
    }
    return -1;
}

void Dispatcher::enqueue_tail(Thread& thread) noexcept {
    const uint8_t p = thread.effective_priority;
    thread.state = ThreadState::Ready;
    thread.blocked_on = nullptr;
    queues_[p].push_back(thread);
    set_bit(p);
    ++ready_count_;
}

void Dispatcher::enqueue_front(Thread& thread) noexcept {
    const uint8_t p = thread.effective_priority;
    thread.state = ThreadState::Ready;
    thread.blocked_on = nullptr;
    queues_[p].push_front(thread);
    set_bit(p);
    ++ready_count_;
}

void Dispatcher::dequeue_ready(Thread& thread) noexcept {
    const uint8_t p = thread.effective_priority;
    queues_[p].remove(thread);
    if (queues_[p].empty()) {
        clear_bit(p);
    }
    --ready_count_;
}

void Dispatcher::update_resched_flag() noexcept {
    if (current_ == nullptr) {
        need_resched_ = (ready_count_ > 0u);
        return;
    }
    const int32_t top = highest_ready_priority();
    need_resched_ = (top > static_cast<int32_t>(current_->effective_priority));
}

Thread* Dispatcher::dispatch_highest() noexcept {
    const int32_t top = highest_ready_priority();
    if (top < 0) {
        current_ = nullptr;
        need_resched_ = false;
        return nullptr;
    }
    const auto p = static_cast<uint8_t>(top);
    Thread* next = queues_[p].pop_front();
    if (queues_[p].empty()) {
        clear_bit(p);
    }
    --ready_count_;
    next->state = ThreadState::Running;
    current_ = next;
    need_resched_ = false;
    return current_;
}

Status Dispatcher::add_thread(Thread& thread, uint8_t priority) noexcept {
    if (priority >= kNumPriorities) {
        return Status::InvalidArg;
    }
    if (thread.state != ThreadState::Dead || thread.ready_link.is_linked() ||
        thread.registry_link.is_linked() || thread.wait_link.is_linked() ||
        thread.timer_link.is_linked()) {
        return Status::Busy;
    }
    registry_.push_back(thread);
    thread.deadline_us = 0;
    thread.base_priority = priority;
    thread.effective_priority = priority;
    enqueue_tail(thread);
    update_resched_flag();
    return Status::Ok;
}

Thread* Dispatcher::start() noexcept {
    if (current_ != nullptr) {
        return current_;
    }
    return dispatch_highest();
}

Status Dispatcher::make_ready(Thread& thread) noexcept {
    if (thread.effective_priority >= kNumPriorities) {
        return Status::InvalidArg;
    }
    if (!registry_.contains(thread)) return Status::NotFound;
    if (!is_blocked(thread.state) || thread.ready_link.is_linked()) return Status::Busy;
    detach_wait(thread);
    enqueue_tail(thread);
    update_resched_flag();
    return Status::Ok;
}

Thread* Dispatcher::yield() noexcept {
    if (current_ != nullptr) {
        Thread* prev = current_;
        current_ = nullptr;
        enqueue_tail(*prev);
    }
    return dispatch_highest();
}

Thread* Dispatcher::preempt() noexcept {
    if (current_ == nullptr) {
        return dispatch_highest();
    }
    const int32_t top = highest_ready_priority();
    if (top <= static_cast<int32_t>(current_->effective_priority)) {
        need_resched_ = false;
        return current_;
    }
    Thread* prev = current_;
    current_ = nullptr;
    // Preempted thread keeps its place at the front of its priority FIFO queue.
    enqueue_front(*prev);
    return dispatch_highest();
}

Thread* Dispatcher::block_current(ThreadState blocked_state, const void* blocked_on) noexcept {
    if (current_ == nullptr) {
        return nullptr;
    }
    if (!is_blocked(blocked_state)) {
        return current_;
    }
    current_->wait_link.priority = current_->effective_priority;
    current_->state = blocked_state;
    current_->blocked_on = blocked_on;
    current_ = nullptr;
    return dispatch_highest();
}

Status Dispatcher::retire(Thread& thread) noexcept {
    if (!registered(thread)) return Status::NotFound;
    if (&thread == current_) {
        exit_current();
    } else {
        if (thread.state == ThreadState::Ready) dequeue_ready(thread);
        detach_wait(thread);
        registry_.remove(thread);
        thread.state = ThreadState::Dead;
        update_resched_flag();
    }
    return Status::Ok;
}

Thread* Dispatcher::exit_current() noexcept {
    if (current_ == nullptr) {
        return nullptr;
    }
    registry_.remove(*current_);
    detach_wait(*current_);
    current_->state = ThreadState::Dead;
    current_ = nullptr;
    return dispatch_highest();
}

Status Dispatcher::set_effective_priority(Thread& thread, uint8_t new_priority) noexcept {
    if (new_priority >= kNumPriorities) {
        return Status::InvalidArg;
    }
    if (!registry_.contains(thread)) return Status::NotFound;
    if (thread.state == ThreadState::Ready &&
        (thread.effective_priority >= kNumPriorities ||
         !queues_[thread.effective_priority].contains(thread))) return Status::InvalidArg;
    if (thread.effective_priority == new_priority) {
        return Status::Ok;
    }

    if (thread.state == ThreadState::Ready) {
        dequeue_ready(thread);
        thread.effective_priority = new_priority;
        enqueue_tail(thread);
    } else if (auto* wait = thread.wait_link.owner) {
        wait->remove(thread.wait_link);
        thread.effective_priority = new_priority;
        thread.wait_link.priority = new_priority;
        wait->insert(thread.wait_link);
    } else {
        thread.effective_priority = new_priority;
        if (is_blocked(thread.state)) thread.wait_link.priority = new_priority;
    }

    update_resched_flag();
    return Status::Ok;
}

bool Dispatcher::verify_invariants() const noexcept {
    if (!registry_.verify_invariants()) return false;
    const int32_t running = current_ ? static_cast<int32_t>(current_->effective_priority) : -1;
    if (need_resched_ != (highest_ready_priority() > running)) return false;
    if (current_ && !registry_.contains(*current_)) return false;
    for (Thread* t = registry_.front(); t; t = decltype(registry_)::next_of(t)) {
        if (t->effective_priority >= kNumPriorities) return false;
        if (t->state == ThreadState::Ready) {
            if (!queues_[t->effective_priority].contains(*t)) return false;
        } else if (t->ready_link.is_linked()) {
            return false;
        }
        if (is_blocked(t->state)) {
            if (t->wait_link.is_linked() && t->wait_link.priority != t->effective_priority)
                return false;
        } else {
            if (t->state != ThreadState::Ready && t != current_) return false;
            if (t->wait_link.is_linked() || t->timer_link.is_linked() || t->blocked_on)
                return false;
        }
    }
    uint32_t total = 0u;
    for (uint8_t p = 0u; p < kNumPriorities; ++p) {
        if (!queues_[p].verify_invariants()) {
            return false;
        }
        const bool bit_set =
            (p < 32u) ? ((ready_lo_ & (1u << p)) != 0u) : ((ready_hi_ & (1u << (p - 32u))) != 0u);
        if (bit_set == queues_[p].empty()) {
            return false;  // bitmap out of sync with queue
        }
        uint32_t qcount = 0u;
        for (Thread* t = queues_[p].front(); t != nullptr; t = ReadyQueue::next_of(t)) {
            if (t == current_ || !registry_.contains(*t)) {
                return false;  // running thread must not be in a ready queue
            }
            if (t->state != ThreadState::Ready) {
                return false;
            }
            if (t->effective_priority != p) {
                return false;
            }
            ++qcount;
        }
        if (qcount != queues_[p].size()) {
            return false;
        }
        total += qcount;
    }

    if (total != ready_count_) {
        return false;
    }
    if (current_ != nullptr) {
        if (current_->state != ThreadState::Running || current_->ready_link.is_linked()) {
            return false;
        }
    }
    return true;
}

}  // namespace BoobOS

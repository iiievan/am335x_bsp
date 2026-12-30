#pragma once

#include <cstdint>

#include "kernel/Status.hpp"

namespace BoobOS {

class PrilList;

enum class PrilType : uint8_t {
    Thread = 1,
    Pulse = 2,
    SyncEvent = 3,
};

// Standard-layout priority-list node inspired by QNX Neutrino PRIL_ENTRY_FIELDS.
// Highest `priority` is kept at the head; equal priorities preserve FIFO order.
struct PrilNode {
    PrilNode() noexcept = default;
    PrilNode(const PrilNode&) = delete;
    PrilNode& operator=(const PrilNode&) = delete;

    PrilList* owner = nullptr;
    void* item = nullptr;
    PrilNode* next = nullptr;
    PrilNode** prev = nullptr;
    PrilType type = PrilType::Thread;
    uint8_t priority = 0;

    constexpr bool is_linked() const noexcept { return prev != nullptr; }
};

class PrilList {
public:
    constexpr PrilList() noexcept = default;

    PrilList(const PrilList&) = delete;
    PrilList& operator=(const PrilList&) = delete;

    bool empty() const noexcept { return head_ == nullptr; }
    uint32_t size() const noexcept { return count_; }
    PrilNode* front() const noexcept { return head_; }

    // Insert in descending priority order; FIFO among equal priorities.
    Status insert(PrilNode& node, void* item = nullptr) noexcept {
        if (node.is_linked()) return Status::Busy;
        node.owner = this;
        if (item != nullptr) node.item = item;
        PrilNode** link = &head_;
        while (*link != nullptr && (*link)->priority >= node.priority) {
            link = &((*link)->next);
        }
        node.next = *link;
        node.prev = link;
        if (*link != nullptr) {
            (*link)->prev = &node.next;
        }
        *link = &node;
        ++count_;
        return Status::Ok;
    }

    PrilNode* pop_front() noexcept {
        if (head_ == nullptr) {
            return nullptr;
        }
        PrilNode* node = head_;
        remove(*node);
        return node;
    }

    Status remove(PrilNode& node) noexcept {
        if (node.owner != this) return Status::NotFound;
        if (node.next != nullptr) {
            node.next->prev = node.prev;
        }
        *node.prev = node.next;
        node.next = nullptr;
        node.prev = nullptr;
        node.owner = nullptr;
        --count_;
        return Status::Ok;
    }

    bool verify_invariants() const noexcept {
        if (head_ == nullptr) {
            return count_ == 0u;
        }
        if (head_->prev != &head_) {
            return false;
        }
        uint32_t seen = 0u;
        PrilNode* cur = head_;
        while (cur != nullptr) {
            if (cur->owner != this || ++seen > count_) {
                return false;
            }
            if (cur->next != nullptr) {
                if (cur->next->prev != &cur->next) {
                    return false;
                }
                if (cur->priority < cur->next->priority) {
                    return false;  // must be non-increasing
                }
            }
            cur = cur->next;
        }
        return seen == count_;
    }

private:
    PrilNode* head_ = nullptr;
    uint32_t count_ = 0u;
};

}  // namespace BoobOS

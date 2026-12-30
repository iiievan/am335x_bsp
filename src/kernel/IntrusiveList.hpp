#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "kernel/Status.hpp"

namespace BoobOS {

class RawIntrusiveList;

// Intrusive list node using the QNX LINK3 prev** trick:
// `prev` points to the `next` field of the predecessor (or to `head_` of the list),
// allowing O(1) removal from head, middle, or tail.
struct LinkNode {
    LinkNode() noexcept = default;
    LinkNode(const LinkNode&) = delete;
    LinkNode& operator=(const LinkNode&) = delete;

    LinkNode* next = nullptr;
    LinkNode** prev = nullptr;

    RawIntrusiveList* owner = nullptr;
    void* item = nullptr;  // Set by the typed wrapper. No container-of arithmetic.

    constexpr bool is_linked() const noexcept { return prev != nullptr; }
};

// Tail removal relies only on pointer interconvertibility with the first member.
static_assert(std::is_standard_layout_v<LinkNode> && offsetof(LinkNode, next) == 0);

class RawIntrusiveList {
public:
    constexpr RawIntrusiveList() noexcept = default;

    RawIntrusiveList(const RawIntrusiveList&) = delete;
    RawIntrusiveList& operator=(const RawIntrusiveList&) = delete;

    bool empty() const noexcept { return head_ == nullptr; }
    uint32_t size() const noexcept { return count_; }
    LinkNode* front() const noexcept { return head_; }
    LinkNode* back() const noexcept { return tail_; }

    bool contains(const LinkNode& node) const noexcept { return node.owner == this; }

    Status push_front(LinkNode& node, void* item = nullptr) noexcept {
        if (node.is_linked()) return Status::Busy;
        node.owner = this;
        node.item = item;
        node.next = head_;
        node.prev = &head_;
        if (head_ != nullptr) {
            head_->prev = &node.next;
        } else {
            tail_ = &node;
        }
        head_ = &node;
        ++count_;
        return Status::Ok;
    }

    Status push_back(LinkNode& node, void* item = nullptr) noexcept {
        if (node.is_linked()) return Status::Busy;
        node.owner = this;
        node.item = item;
        node.next = nullptr;
        if (tail_ != nullptr) {
            node.prev = &tail_->next;
            tail_->next = &node;
        } else {
            node.prev = &head_;
            head_ = &node;
        }
        tail_ = &node;
        ++count_;
        return Status::Ok;
    }

    LinkNode* pop_front() noexcept {
        if (head_ == nullptr) {
            return nullptr;
        }
        LinkNode* node = head_;
        remove(*node);
        return node;
    }

    Status remove(LinkNode& node) noexcept {
        if (!contains(node)) return Status::NotFound;
        if (node.next != nullptr) {
            node.next->prev = node.prev;
        } else {
            // Removing tail: recover predecessor node if any.
            if (node.prev == &head_) {
                tail_ = nullptr;
            } else {
                // `node.prev` points to `pred->next`, which is at offset 0 of LinkNode.
                tail_ = reinterpret_cast<LinkNode*>(node.prev);
            }
        }
        *node.prev = node.next;
        node.next = nullptr;
        node.prev = nullptr;
        node.owner = nullptr;
        node.item = nullptr;
        --count_;
        return Status::Ok;
    }

    bool verify_invariants() const noexcept {
        if (head_ == nullptr) {
            return tail_ == nullptr && count_ == 0u;
        }
        if (tail_ == nullptr || head_->prev != &head_) {
            return false;
        }
        uint32_t seen = 0u;
        LinkNode* cur = head_;
        LinkNode* last = nullptr;
        while (cur != nullptr) {
            if (!contains(*cur) || ++seen > count_) {
                return false;  // cycle or count mismatch
            }
            if (cur->next != nullptr && cur->next->prev != &cur->next) {
                return false;
            }
            last = cur;
            cur = cur->next;
        }
        return seen == count_ && last == tail_ && tail_->next == nullptr;
    }

private:
    LinkNode* head_ = nullptr;
    LinkNode* tail_ = nullptr;
    uint32_t count_ = 0u;
};

template <typename T, LinkNode T::*Member>
class IntrusiveList {
public:
    bool empty() const noexcept { return raw_.empty(); }
    uint32_t size() const noexcept { return raw_.size(); }

    T* front() const noexcept { return from_node(raw_.front()); }
    T* back() const noexcept { return from_node(raw_.back()); }

    bool contains(const T& item) const noexcept { return raw_.contains(item.*Member); }
    Status push_front(T& item) noexcept { return raw_.push_front(item.*Member, &item); }
    Status push_back(T& item) noexcept { return raw_.push_back(item.*Member, &item); }
    T* pop_front() noexcept {
        T* item = front();
        raw_.pop_front();
        return item;
    }
    Status remove(T& item) noexcept { return raw_.remove(item.*Member); }

    bool verify_invariants() const noexcept {
        if (!raw_.verify_invariants()) return false;
        for (auto* node = raw_.front(); node; node = node->next) {
            auto* item = from_node(node);
            if (!item || &(item->*Member) != node) return false;
        }
        return true;
    }

    static T* next_of(T* item) noexcept {
        if (item == nullptr) return nullptr;
        return from_node((item->*Member).next);
    }

private:
    static T* from_node(LinkNode* node) noexcept {
        return node ? static_cast<T*>(node->item) : nullptr;
    }

    RawIntrusiveList raw_{};
};

}  // namespace BoobOS

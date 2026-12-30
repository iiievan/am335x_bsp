#pragma once

#include <cstddef>
#include <cstdint>

namespace BoobOS {

// Intrusive list node using the QNX LINK3 prev** trick:
// `prev` points to the `next` field of the predecessor (or to `head_` of the list),
// allowing branchless O(1) removal from head, middle, or tail.
struct LinkNode {
    LinkNode* next = nullptr;
    LinkNode** prev = nullptr;

    constexpr bool is_linked() const noexcept { return prev != nullptr; }
};

class RawIntrusiveList {
public:
    constexpr RawIntrusiveList() noexcept = default;

    RawIntrusiveList(const RawIntrusiveList&) = delete;
    RawIntrusiveList& operator=(const RawIntrusiveList&) = delete;

    bool empty() const noexcept { return head_ == nullptr; }
    uint32_t size() const noexcept { return count_; }
    LinkNode* front() const noexcept { return head_; }
    LinkNode* back() const noexcept { return tail_; }

    void push_front(LinkNode& node) noexcept {
        node.next = head_;
        node.prev = &head_;
        if (head_ != nullptr) {
            head_->prev = &node.next;
        } else {
            tail_ = &node;
        }
        head_ = &node;
        ++count_;
    }

    void push_back(LinkNode& node) noexcept {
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
    }

    LinkNode* pop_front() noexcept {
        if (head_ == nullptr) {
            return nullptr;
        }
        LinkNode* node = head_;
        remove(*node);
        return node;
    }

    void remove(LinkNode& node) noexcept {
        if (!node.is_linked()) {
            return;
        }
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
        --count_;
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
            if (++seen > count_) {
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

    void push_front(T& item) noexcept { raw_.push_front(item.*Member); }
    void push_back(T& item) noexcept { raw_.push_back(item.*Member); }
    T* pop_front() noexcept { return from_node(raw_.pop_front()); }
    void remove(T& item) noexcept { raw_.remove(item.*Member); }

    bool verify_invariants() const noexcept { return raw_.verify_invariants(); }

    static T* next_of(T* item) noexcept {
        if (item == nullptr) return nullptr;
        return from_node((item->*Member).next);
    }

private:
    static std::size_t member_offset() noexcept {
        const T* null_obj = nullptr;
        return reinterpret_cast<std::size_t>(&(null_obj->*Member));
    }

    static T* from_node(LinkNode* node) noexcept {
        if (node == nullptr) {
            return nullptr;
        }
        auto* raw_bytes = reinterpret_cast<std::byte*>(node) - member_offset();
        return reinterpret_cast<T*>(raw_bytes);
    }

    RawIntrusiveList raw_{};
};

}  // namespace BoobOS

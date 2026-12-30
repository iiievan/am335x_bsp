#include <cstdio>
#include <cstdlib>

#include "kernel/IntrusiveList.hpp"
#include "kernel/PrilList.hpp"

#define CHECK(cond)                                                               \
    do {                                                                          \
        if (!(cond)) {                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::exit(1);                                                         \
        }                                                                         \
    } while (0)

namespace {

struct Item {
    int id = 0;
    BoobOS::LinkNode link{};
};

void test_intrusive_list() {
    BoobOS::IntrusiveList<Item, &Item::link> list;
    Item a{1}, b{2}, c{3}, d{4};

    CHECK(list.empty());
    CHECK(list.verify_invariants());

    list.push_back(a);
    list.push_back(b);
    list.push_back(c);
    list.push_front(d);  // order: d, a, b, c
    CHECK(list.size() == 4u);
    CHECK(list.front() == &d);
    CHECK(list.back() == &c);
    CHECK(list.verify_invariants());

    // Remove middle (b)
    list.remove(b);
    CHECK(!b.link.is_linked());
    CHECK(list.size() == 3u);
    CHECK(list.verify_invariants());

    // Remove tail (c)
    list.remove(c);
    CHECK(list.back() == &a);
    CHECK(list.size() == 2u);
    CHECK(list.verify_invariants());

    // Remove head (d)
    list.remove(d);
    CHECK(list.front() == &a && list.back() == &a);
    CHECK(list.size() == 1u);
    CHECK(list.verify_invariants());

    // Pop last
    CHECK(list.pop_front() == &a);
    CHECK(list.empty());
    CHECK(list.pop_front() == nullptr);
    CHECK(list.verify_invariants());
}

void test_pril_list() {
    BoobOS::PrilList pril;
    BoobOS::PrilNode n1{}, n2{}, n3{}, n4{}, n5{};
    n1.priority = 10; n1.type = BoobOS::PrilType::Thread;
    n2.priority = 50; n2.type = BoobOS::PrilType::Pulse;
    n3.priority = 10; n3.type = BoobOS::PrilType::Thread;  // same prio as n1 -> FIFO after n1
    n4.priority = 63; n4.type = BoobOS::PrilType::Thread;
    n5.priority = 0;  n5.type = BoobOS::PrilType::SyncEvent;

    pril.insert(n1);
    pril.insert(n2);
    pril.insert(n3);
    pril.insert(n4);
    pril.insert(n5);
    CHECK(pril.size() == 5u);
    CHECK(pril.verify_invariants());

    // Expected order: n4(63), n2(50), n1(10), n3(10), n5(0)
    CHECK(pril.pop_front() == &n4);
    CHECK(pril.pop_front() == &n2);
    CHECK(pril.pop_front() == &n1);
    CHECK(pril.pop_front() == &n3);
    CHECK(pril.pop_front() == &n5);
    CHECK(pril.empty());
    CHECK(pril.verify_invariants());

    // Mid-list removal
    pril.insert(n1);
    pril.insert(n2);
    pril.insert(n3);
    pril.remove(n1);
    CHECK(pril.size() == 2u);
    CHECK(pril.verify_invariants());
    CHECK(pril.pop_front() == &n2);
    CHECK(pril.pop_front() == &n3);
    CHECK(pril.empty());
}

}  // namespace

int main() {
    test_intrusive_list();
    test_pril_list();
    std::printf("test_lists: PASS\n");
    return 0;
}

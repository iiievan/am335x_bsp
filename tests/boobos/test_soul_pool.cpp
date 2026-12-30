#include <cstdio>
#include <cstdlib>
#include <vector>

#include "kernel/SoulPool.hpp"

#define CHECK(cond)                                                               \
    do {                                                                          \
        if (!(cond)) {                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::exit(1);                                                         \
        }                                                                         \
    } while (0)

namespace {

struct DummyObj {
    static inline int live_count = 0;
    uint32_t id = 0;
    uint64_t payload = 0;

    DummyObj(uint32_t i, uint64_t p) noexcept : id(i), payload(p) { ++live_count; }
    ~DummyObj() noexcept { --live_count; }
};

void test_basic_exhaustion_and_reserved() {
    BoobOS::SoulPool<DummyObj, 6, 2> pool;
    CHECK(pool.capacity() == 6u);
    CHECK(pool.reserved() == 2u);
    CHECK(pool.normal_limit() == 4u);
    CHECK(pool.used() == 0u);
    CHECK(pool.available() == 4u);

    std::vector<decltype(pool)::Handle> normal;
    for (uint32_t i = 0; i < 4u; ++i) {
        auto p = pool.alloc(i, i * 100ull);
        CHECK(p);
        CHECK(pool.owns(p));
        normal.push_back(p);
    }
    CHECK(pool.used() == 4u);
    CHECK(pool.available() == 0u);
    CHECK(pool.highwater() == 4u);
    CHECK(DummyObj::live_count == 4);

    // Normal alloc must now fail and increment failed counter.
    CHECK(!pool.alloc(99u, 0u));
    CHECK(pool.failed() == 1u);

    // Reserved slots (2) must still succeed via alloc_reserved().
    auto r1 = pool.alloc_reserved(101u, 1u);
    auto r2 = pool.alloc_reserved(102u, 2u);
    CHECK(r1 && r2);
    CHECK(pool.used() == 6u);
    CHECK(pool.highwater() == 6u);

    // Full exhaustion: even alloc_reserved() must fail.
    CHECK(!pool.alloc_reserved(103u, 3u));
    CHECK(pool.failed() == 2u);

    // Double free & foreign handle checks.
    decltype(pool) other;
    auto foreign = other.alloc(777u, 0u);
    CHECK(!pool.owns(foreign));
    CHECK(pool.free(foreign) == BoobOS::Status::InvalidArg);
    CHECK(pool.free({}) == BoobOS::Status::InvalidArg);

    CHECK(pool.free(r1) == BoobOS::Status::Ok);
    CHECK(pool.free(r1) == BoobOS::Status::Stale);  // double free rejected

    // Clean up all remaining objects and verify reuse.
    CHECK(pool.free(r2) == BoobOS::Status::Ok);
    for (auto p : normal) {
        CHECK(pool.free(p) == BoobOS::Status::Ok);
    }
    CHECK(pool.used() == 0u);
    CHECK(pool.highwater() == 6u);
    CHECK(pool.stats().total_allocs == 6u);
    CHECK(pool.stats().total_frees == 6u);
    CHECK(DummyObj::live_count == 1);  // only the other pool

    // Reallocate all 4 normal slots to prove recycling works cleanly.
    for (uint32_t i = 0; i < 4u; ++i) {
        auto p = pool.alloc(200u + i, i);
        CHECK(p);
        CHECK(pool.get(p)->id == 200u + i);
        CHECK(pool.free(p) == BoobOS::Status::Ok);
    }
    CHECK(pool.used() == 0u);
}

void test_pool_lifetime_and_aba() {
    using namespace BoobOS;
    using Pool = SoulPool<DummyObj, 1>;
    {
        Pool pool;
        const auto old = pool.alloc(1u, 1u);
        auto* address = pool.get(old);
        CHECK(address != nullptr);
        CHECK(pool.free(old) == Status::Ok);
        const auto next = pool.alloc(2u, 2u);
        CHECK(pool.get(next) == address);
        CHECK(pool.get(old) == nullptr);
        CHECK(pool.free(old) == Status::Stale);
        CHECK(pool.used() == 1 && pool.get(next)->id == 2);
        pool.reset();
        CHECK(DummyObj::live_count == 0 && pool.used() == 0);
        const auto fresh = pool.alloc(3u, 3u);
        CHECK(pool.get(fresh) == address);
        CHECK(pool.free(next) == Status::Stale);
        CHECK(!pool.owns(old) && pool.owns(fresh));
        CHECK(DummyObj::live_count == 1);
    }
    CHECK(DummyObj::live_count == 0);

    SoulPool<uint8_t, 1, 1> reserved;
    CHECK(!reserved.alloc());
    CHECK(reserved.alloc_reserved());
    struct alignas(64) Aligned { std::byte payload[64]; };
    SoulPool<Aligned, 2> aligned;
    auto h = aligned.alloc();
    CHECK(h && aligned.get(h) && reinterpret_cast<std::uintptr_t>(aligned.get(h)) % alignof(Aligned) == 0);
}

}  // namespace

int main() {
    test_basic_exhaustion_and_reserved();
    CHECK(DummyObj::live_count == 0);
    test_pool_lifetime_and_aba();
    std::printf("test_soul_pool: PASS\n");
    return 0;
}

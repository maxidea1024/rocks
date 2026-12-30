#include <Core/Memory/SystemAllocator.h>
#include <NetReplication/NetListTrim.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 몰린 목록을 줄이는 규칙의 시험이다(Docs/Design/GameNetworking 7.34절).
namespace rocks::net::test::net_list_trim_tests_file {

using rocks::test::NFailAllocator;

namespace {

constexpr usize Burst = NetListTrim::LeastItems * 2;

template <class... Lists>
void EndPasses(NetListTrim& trim, uint32 passes, usize used, Lists&... lists) noexcept {
    for (uint32 pass = 0; pass < passes; ++pass) {
        trim.EndPass(used, lists...);
    }
}

} // namespace

TEST(NetListTrim_GivesBackAfterAQuietWindow) {
    SystemAllocator allocator;
    Array<uint32> list(allocator);
    REQUIRE(list.TryReserve(Burst));
    NetListTrim trim;
    trim.EndPass(Burst, list);
    EndPasses(trim, NetListTrim::Window - 1, 10, list);
    CHECK(list.Capacity() == Burst); // 몰린 패스가 든 Window다
    EndPasses(trim, NetListTrim::Window - 2, 10, list);
    trim.EndPass(100, list);
    CHECK(list.Capacity() == Burst);
    trim.EndPass(10, list);
    CHECK(list.Capacity() == 200);

    // 쓴 것이 없으면 모두 돌려준다.
    REQUIRE(list.TryReserve(Burst));
    EndPasses(trim, NetListTrim::Window, 0, list);
    CHECK(list.Capacity() == 0);
}

TEST(NetListTrim_KeepsWhatIsUsed) {
    SystemAllocator system;
    NFailAllocator allocator(system);
    Array<uint32> list(allocator);
    NetListTrim trim;
    REQUIRE(list.TryReserve(NetListTrim::LeastItems));
    EndPasses(trim, NetListTrim::Window, 0, list);
    CHECK(list.Capacity() == NetListTrim::LeastItems);

    // 한 패스라도 8분의 1을 썼으면 둔다.
    REQUIRE(list.TryReserve(Burst));
    allocator.FailFromAttempt(1);
    trim.EndPass(Burst / 8, list);
    EndPasses(trim, NetListTrim::Window - 1, 0, list);
    CHECK((list.Capacity() == Burst && allocator.Attempts() == 0));
    allocator.DisableFailure();
    trim.EndPass(Burst / 8 - 1, list);
    EndPasses(trim, NetListTrim::Window - 1, 0, list);
    CHECK(list.Capacity() == Burst / 4 - 2);
}

TEST(NetListTrim_FailuresAreRetried) {
    SystemAllocator system;
    NFailAllocator allocator(system);
    Array<uint32> first(allocator);
    Array<uint64> second(allocator);
    REQUIRE((first.TryReserve(Burst) && second.TryReserve(Burst)));
    NetListTrim trim;
    EndPasses(trim, NetListTrim::Window - 1, 10, first, second);
    allocator.FailOnAttempt(1);
    trim.EndPass(10, first, second);
    CHECK((first.Capacity() == Burst && second.Capacity() == 20));
    allocator.DisableFailure();
    EndPasses(trim, NetListTrim::Window, 10, first, second);
    CHECK((first.Capacity() == 20 && second.Capacity() == 20));
}

} // namespace rocks::net::test::net_list_trim_tests_file

#include "../Private/Sockets/SocketViewState.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <TestSupport/Test.h>

// 고른 소켓 시험이다(Docs/Design/MeshEditor 16.5절 1): 고르기, 알림, 목록이 바뀐 뒤의 번호.
namespace socket_view_state_tests_file {

using namespace rocks;
using editor::SameSockets;
using editor::SocketEntry;
using editor::SocketViewState;

namespace {

struct StateBench {
    StateBench() noexcept : names(allocator), state(allocator) {
        ready = names.Initialize(NamePoolConfig{}).IsOk();
        state.SetOnChanged(Delegate<void()>::CreateLambda([this]() noexcept { ++changes; }));
        state.SetOnSelected(Delegate<void()>::CreateLambda([this]() noexcept { ++picks; }));
    }

    void Replace(Span<const StringView> next) noexcept {
        Array<SocketEntry> entries(allocator);
        for (const StringView text : next) {
            const auto name = names.TryIntern(text);
            CHECK(name && entries.TryPushBack({.name = name.Value()}));
        }

        state.Replace(Move(entries));
    }

    void Select(Span<const uint32> sockets) noexcept {
        Array<uint32> next(allocator);
        CHECK(next.TryAppend(sockets));
        state.Select(Move(next));
    }

    bool Selected(Span<const uint32> sockets) const noexcept {
        return SameSockets(state.Selected(), sockets);
    }

    SystemAllocator allocator;
    NamePool names;
    SocketViewState state;
    uint32 changes = 0;
    uint32 picks = 0;
    bool ready = false;
};

} // namespace

// 없는 번호와 겹친 번호는 빠지고 차례는 그대로다. 같은 것을 다시 고르면 알리지 않는다.
TEST(SocketViewState_Select) {
    StateBench bench;
    REQUIRE(bench.ready);
    const StringView names[] = {"A", "B", "C"};
    bench.Replace(names);
    CHECK(bench.changes == 1u && bench.picks == 0u);

    const uint32 given[] = {2, 7, 0, 2};
    const uint32 kept[] = {2, 0};
    bench.Select(given);
    CHECK(bench.Selected(kept) && bench.changes == 2u && bench.picks == 1u);
    CHECK(bench.state.IsSelected(0) && !bench.state.IsSelected(1) && bench.state.IsSelected(2));
    bench.Select(kept);
    CHECK(bench.changes == 2u && bench.picks == 1u);

    // 비우기는 고르기 알림이 아니다.
    bench.Select({});
    CHECK(bench.Selected({}) && bench.changes == 3u && bench.picks == 1u);
    bench.state.Clear();
    CHECK(bench.changes == 3u);
    bench.Select(kept);
    bench.state.Clear();
    CHECK(bench.Selected({}) && bench.changes == 5u && bench.picks == 2u);
}

// 목록이 바뀌면 같은 자리의 이름, 다른 자리의 이름, 이름만 바뀐 자리 순으로 찾고 없으면 뺀다.
TEST(SocketViewState_Replace) {
    struct Case {
        StringView next[4];
        uint32 nextCount;
        uint32 kept[2];
        uint32 keptCount;
    };

    // 처음은 A·B·C이고 B와 C를 골랐다.
    const Case cases[] = {
        {{"A", "B", "C"}, 3, {1, 2}, 2},
        {{"A", "B", "C", "D"}, 4, {1, 2}, 2},
        {{"B", "C"}, 2, {0, 1}, 2},
        {{"C", "B", "A"}, 3, {1, 0}, 2},
        {{"A", "Renamed", "C"}, 3, {1, 2}, 2},
        {{"A", "C"}, 2, {1}, 1},
        {{"A"}, 1, {}, 0},
        {{}, 0, {}, 0},
    };
    const StringView names[] = {"A", "B", "C"};
    const uint32 picked[] = {1, 2};
    for (const Case& test : cases) {
        StateBench bench;
        REQUIRE(bench.ready);
        bench.Replace(names);
        bench.Select(picked);
        const uint32 before = bench.changes;
        bench.Replace(Span<const StringView>(test.next, test.nextCount));
        CHECK(bench.Selected(Span<const uint32>(test.kept, test.keptCount)));
        CHECK(bench.changes == before + 1 && bench.picks == 1u);
    }
}

// 이름이 같은 소켓이 둘이면 제자리의 것을 지키고, 둘이 한 자리로 모이면 하나만 남는다.
TEST(SocketViewState_ReplaceSameNames) {
    StateBench bench;
    REQUIRE(bench.ready);
    const StringView twins[] = {"A", "A", "B"};
    bench.Replace(twins);
    const uint32 second[] = {1};
    bench.Select(second);
    bench.Replace(twins);
    CHECK(bench.Selected(second));

    const uint32 both[] = {0, 1};
    bench.Select(both);
    const StringView one[] = {"B", "A"};
    bench.Replace(one);
    CHECK(bench.Selected(second));
}

} // namespace socket_view_state_tests_file

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <WorldStreaming/WorldLayerStates.h>

// 월드 층 상태 시험이다(Docs/Design/WorldStreaming 4.4.4절): 부모 사슬의 최솟값, 자손까지 바꾸기,
// Editor 종류의 층, 알릴 변화의 순서, 셀에서 층 합치기.
using namespace rocks;

namespace world_layer_states_tests_file {

namespace {

constexpr WorldLayerState Off = WorldLayerState::Unloaded;
constexpr WorldLayerState Half = WorldLayerState::Loaded;
constexpr WorldLayerState On = WorldLayerState::Activated;

constexpr AssetId LayerId(uint32 index) noexcept {
    return AssetId{Guid{0x574c5354ull, index + 1}};
}

constexpr uint64 MaxAllocationFailures = 64;

struct LayerRow {
    int32 parent = NoWorldLayerParent;
    WorldLayerState state = Off;
    WorldLayerType type = WorldLayerType::Runtime;
};

struct LayerTable {
    template <usize Count>
    explicit LayerTable(const LayerRow (&rows)[Count]) noexcept
        : entries(allocator), types(allocator), states(allocator) {
        for (usize index = 0; index < Count; ++index) {
            WorldLayerEntry entry(allocator);
            CHECK(entry.layer.TryAssign(LayerId(static_cast<uint32>(index)), ""));
            entry.parent = rows[index].parent;
            entry.initialState = rows[index].state;
            CHECK(entries.TryPushBack(Move(entry)));
            CHECK(types.TryPushBack(rows[index].type));
        }
    }

    Result<void> Start() noexcept {
        return states.Start(entries.View(), types.View());
    }

    template <usize Count>
    bool EffectiveIs(const WorldLayerState (&expected)[Count]) const noexcept {
        if (states.Effective().Size() != Count) {
            return false;
        }

        for (usize index = 0; index < Count; ++index) {
            if (states.Effective()[index] != expected[index]) {
                return false;
            }
        }

        return true;
    }

    // 다음 변화가 (layer, previous → current)인지다.
    bool NextIs(uint32 layer, WorldLayerState previous, WorldLayerState current) noexcept {
        WorldLayerChange change;
        return states.TakeChange(change) && change.layer == LayerId(layer) &&
               change.previous == previous && change.current == current;
    }

    bool NoMoreChanges() noexcept {
        WorldLayerChange change;
        return !states.TakeChange(change);
    }

    SystemAllocator allocator;
    Array<WorldLayerEntry> entries;
    Array<WorldLayerType> types;
    WorldLayerStates states;
};

} // namespace

// 실효 상태는 자기와 조상 가운데 가장 낮은 것이다.
TEST(WorldLayerStates_ParentsLimitChildren) {
    const struct {
        WorldLayerState states[4];
        WorldLayerState effective[4];
    } rows[] = {{{On, On, On, Off}, {On, On, On, Off}},
                {{Half, On, On, On}, {Half, Half, Half, On}},
                {{On, Off, On, Half}, {On, Off, Off, Half}},
                {{Off, On, On, On}, {Off, Off, Off, On}},
                {{On, Half, Off, On}, {On, Half, Off, On}}};
    for (const auto& row : rows) {
        const LayerRow layers[] = {
            {.state = row.states[0]},
            {.parent = 0, .state = row.states[1]},
            {.parent = 1, .state = row.states[2]},
            {.state = row.states[3]},
        };
        LayerTable table(layers);
        REQUIRE(table.Start());
        CHECK(table.EffectiveIs(row.effective));
        // 시작할 때의 상태는 변화가 아니다.
        CHECK(table.NoMoreChanges());
        for (uint32 index = 0; index < 4; ++index) {
            auto own = table.states.Get(LayerId(index));
            auto effective = table.states.GetEffective(LayerId(index));
            CHECK(own && own.Value() == row.states[index]);
            CHECK(effective && effective.Value() == row.effective[index]);
        }
    }
}

TEST(WorldLayerStates_RejectsBadTables) {
    for (const int32 parent : {1, 2, 9, -2}) {
        const LayerRow layers[] = {{.state = On}, {.parent = parent, .state = On}};
        LayerTable table(layers);
        CHECK(table.Start().Error() == ErrorCode::InvalidArgument);
        CHECK(table.states.Effective().IsEmpty());
    }

    const LayerRow layers[] = {{.state = On}, {.state = On}};
    LayerTable table(layers);
    CHECK(table.states.Start(table.entries.View(), table.types.View().Slice(0, 1)).Error() ==
          ErrorCode::InvalidArgument);
    // 실패한 뒤에도 다시 시작할 수 있다.
    CHECK(table.Start());
    CHECK(table.states.Effective().Size() == 2);
}

// 부모를 끄면 자식의 실효 상태도 내려가고, 다시 켜면 자식이 정한 상태로 돌아온다.
TEST(WorldLayerStates_SetReportsEffectiveChanges) {
    const LayerRow layers[] = {
        {.state = On}, {.parent = 0, .state = Half}, {.parent = 1, .state = On}, {.state = On}};
    LayerTable table(layers);
    REQUIRE(table.Start());
    REQUIRE(table.states.Set(LayerId(0), Off, false));
    CHECK(table.EffectiveIs({Off, Off, Off, On}));
    CHECK(table.NextIs(0, On, Off) && table.NextIs(1, Half, Off) && table.NextIs(2, Half, Off));
    CHECK(table.NoMoreChanges());
    // 정한 상태는 그대로다.
    auto child = table.states.Get(LayerId(2));
    CHECK(child && child.Value() == On);

    // 부모가 막는 동안 자식을 바꾸면 실효 상태가 그대로라 알릴 것이 없다.
    REQUIRE(table.states.Set(LayerId(1), On, false));
    CHECK(table.NoMoreChanges());
    REQUIRE(table.states.Set(LayerId(0), On, false));
    CHECK(table.NextIs(0, Off, On) && table.NextIs(1, Off, On) && table.NextIs(2, Off, On));
    CHECK(table.NoMoreChanges());

    // 같은 상태를 다시 정한다.
    REQUIRE(table.states.Set(LayerId(0), On, true));
    CHECK(table.NoMoreChanges());
}

// recursive는 자손만 바꾼다. 형제와 다른 뿌리는 그대로다.
TEST(WorldLayerStates_SetReachesDescendants) {
    const LayerRow layers[] = {{.state = On},  {.parent = 0, .state = Off},
                               {.state = Off}, {.parent = 1},
                               {.parent = 2},  {.parent = 3},
                               {.parent = 0}};
    LayerTable table(layers);
    REQUIRE(table.Start());
    REQUIRE(table.states.Set(LayerId(1), On, true));
    CHECK(table.EffectiveIs({On, On, Off, On, Off, On, Off}));
    CHECK(table.NextIs(1, Off, On) && table.NextIs(3, Off, On) && table.NextIs(5, Off, On));
    CHECK(table.NoMoreChanges());
    // 앞 호출이 남긴 표시가 다음 호출에 섞이지 않는다.
    REQUIRE(table.states.Set(LayerId(2), Half, true));
    CHECK(table.EffectiveIs({On, On, Half, On, Half, On, Off}));
    REQUIRE(table.states.Set(LayerId(1), Half, false));
    auto grandchild = table.states.Get(LayerId(5));
    CHECK(grandchild && grandchild.Value() == On);
}

// Editor 종류의 층은 상태가 없고, 그 아래 층을 막지 않는다.
TEST(WorldLayerStates_SkipsEditorLayers) {
    const LayerRow layers[] = {{.state = Half},
                               {.parent = 0, .state = Off, .type = WorldLayerType::Editor},
                               {.parent = 1, .state = On},
                               {.state = Off, .type = WorldLayerType::Editor}};
    LayerTable table(layers);
    REQUIRE(table.Start());
    CHECK(table.EffectiveIs({Half, Half, Half, On}));
    for (const uint32 layer : {1u, 3u}) {
        CHECK(table.states.Set(LayerId(layer), On, false).Error() == ErrorCode::InvalidArgument);
        CHECK(table.states.Get(LayerId(layer)).Error() == ErrorCode::InvalidArgument);
        CHECK(table.states.GetEffective(LayerId(layer)).Error() == ErrorCode::InvalidArgument);
    }

    // 자손까지 바꾸기는 Editor 층 아래로도 내려가고, 알림은 실행 중 상태가 있는 층만 받는다.
    REQUIRE(table.states.Set(LayerId(0), On, true));
    CHECK(table.NextIs(0, Half, On) && table.NextIs(2, Half, On));
    CHECK(table.NoMoreChanges());
}

TEST(WorldLayerStates_RejectsUnknownLayersAndStates) {
    const LayerRow layers[] = {{.state = On}};
    LayerTable table(layers);
    CHECK(table.states.Get(LayerId(0)).Error() == ErrorCode::NotFound);
    REQUIRE(table.Start());
    for (const AssetId layer : {LayerId(1), AssetId{}}) {
        CHECK(table.states.Set(layer, Off, false).Error() == ErrorCode::NotFound);
        CHECK(table.states.Get(layer).Error() == ErrorCode::NotFound);
        CHECK(table.states.GetEffective(layer).Error() == ErrorCode::NotFound);
    }

    CHECK(table.states.Set(LayerId(0), static_cast<WorldLayerState>(3), false).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(table.EffectiveIs({On}));
    CHECK(table.NoMoreChanges());

    REQUIRE(table.states.Set(LayerId(0), Off, false));
    table.states.Clear();
    CHECK(table.NoMoreChanges());
    CHECK(table.states.Effective().IsEmpty());
}

// 할당이 실패하면 시작하지 않은 것이 되고, 상태를 바꾸다 실패하면 앞 상태 그대로다.
TEST(WorldLayerStates_AllocationFailures) {
    const LayerRow layers[] = {{.state = On}, {.parent = 0, .state = On}};
    LayerTable table(layers);
    bool started = false;
    for (uint64 attempt = 1; attempt < MaxAllocationFailures && !started; ++attempt) {
        test::NFailAllocator failing(table.allocator);
        WorldLayerStates states(failing);
        failing.FailOnAttempt(attempt);
        const auto result = states.Start(table.entries.View(), table.types.View());
        started = result.IsOk();
        CHECK(started ||
              (result.Error() == ErrorCode::OutOfMemory && states.Effective().IsEmpty()));
    }

    CHECK(started);

    test::NFailAllocator failing(table.allocator);
    WorldLayerStates states(failing);
    REQUIRE(states.Start(table.entries.View(), table.types.View()));
    failing.FailOnAttempt(1);
    CHECK(states.Set(LayerId(0), Off, true).Error() == ErrorCode::OutOfMemory);
    WorldLayerChange change;
    CHECK(!states.TakeChange(change));
    CHECK(states.Effective()[0] == On && states.Effective()[1] == On);
    auto own = states.Get(LayerId(0));
    CHECK(own && own.Value() == On);
}

// 층이 여럿이면 Or는 가장 높은 것, And는 가장 낮은 것이다. 층이 없으면 늘 Activated다.
TEST(WorldLayerStates_CellTarget) {
    SystemAllocator allocator;
    const WorldLayerState effective[] = {Off, Half, On};
    const Span<const WorldLayerState> states(effective);
    const struct {
        uint16 first;
        uint16 second;
        StreamingCellTarget any;
        StreamingCellTarget all;
    } rows[] = {{0, 1, StreamingCellTarget::Loaded, StreamingCellTarget::Unloaded},
                {0, 2, StreamingCellTarget::Activated, StreamingCellTarget::Unloaded},
                {1, 2, StreamingCellTarget::Activated, StreamingCellTarget::Loaded}};
    for (const auto& row : rows) {
        StreamingCellInfo cell(allocator);
        CHECK(StreamingCellLayerTarget(cell, states, WorldLayerOperator::And) ==
              StreamingCellTarget::Activated);
        REQUIRE(cell.layers.TryPushBack(row.first) && cell.layers.TryPushBack(row.second));
        CHECK(StreamingCellLayerTarget(cell, states, WorldLayerOperator::Or) == row.any);
        CHECK(StreamingCellLayerTarget(cell, states, WorldLayerOperator::And) == row.all);
    }

    StreamingCellInfo single(allocator);
    REQUIRE(single.layers.TryPushBack(uint16{1}));
    for (const WorldLayerOperator each : {WorldLayerOperator::Or, WorldLayerOperator::And}) {
        CHECK(StreamingCellLayerTarget(single, states, each) == StreamingCellTarget::Loaded);
    }
}

} // namespace world_layer_states_tests_file

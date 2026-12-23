#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <WorldStreaming/WorldLayerStates.h>

// 층 실효 상태와 셀의 층 상태 시험이다(Docs/Design/WorldStreaming 4.4.4절): 부모 사슬의 최솟값,
// Or와 And, 층 없는 셀, 잘못된 부모.
using namespace rocks;

namespace world_layer_states_tests_file {

namespace {

constexpr WorldLayerState Off = WorldLayerState::Unloaded;
constexpr WorldLayerState Half = WorldLayerState::Loaded;
constexpr WorldLayerState On = WorldLayerState::Activated;

} // namespace

// 실효 상태는 자기와 조상 가운데 가장 낮은 것이다.
TEST(WorldLayerStates_ParentsLimitChildren) {
    SystemAllocator allocator;
    Array<WorldLayerEntry> layers(allocator);
    for (const int32 parent : {NoWorldLayerParent, 0, 1, NoWorldLayerParent}) {
        WorldLayerEntry entry(allocator);
        entry.parent = parent;
        REQUIRE(layers.TryPushBack(Move(entry)));
    }

    const struct {
        WorldLayerState states[4];
        WorldLayerState effective[4];
    } rows[] = {{{On, On, On, Off}, {On, On, On, Off}},
                {{Half, On, On, On}, {Half, Half, Half, On}},
                {{On, Off, On, Half}, {On, Off, Off, Half}},
                {{Off, On, On, On}, {Off, Off, Off, On}},
                {{On, Half, Off, On}, {On, Half, Off, On}}};
    Array<WorldLayerState> effective(allocator);
    for (const auto& row : rows) {
        REQUIRE(ResolveWorldLayerStates(layers.View(), Span<const WorldLayerState>(row.states),
                                        effective));
        REQUIRE(effective.Size() == 4);
        for (usize index = 0; index < 4; ++index) {
            CHECK(effective[index] == row.effective[index]);
        }
    }

    const WorldLayerState states[] = {On, On, On, On};
    CHECK(ResolveWorldLayerStates(layers.View(), Span<const WorldLayerState>(states, 3), effective)
              .Error() == ErrorCode::InvalidArgument);
    for (const int32 parent : {1, 2, 9, -2}) {
        layers[1].parent = parent;
        CHECK(ResolveWorldLayerStates(layers.View(), Span<const WorldLayerState>(states), effective)
                  .Error() == ErrorCode::InvalidArgument);
    }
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

#include "StreamingWorldTestSupport.h"

#include <TestSupport/NFailAllocator.h>

// World::AppendStreamingCellLevels가 WorldStreamingSubsystem의 셀을 찾는 시험이다(Docs/Design/
// GameNetworking 7.29절). 어느 셀을 고르는지는 StreamingCellIndexTests가 본다.
namespace rocks::world_streaming_cell_locator_tests_file {

using namespace streaming_world_test;

namespace {

Vec3d PlaceOf(uint32 cell) noexcept {
    return Vec3d(static_cast<double>(cell) * CellSpacing + CellExtent * 0.5, CellExtent * 0.5, 0.0);
}

// 이 자리의 셀 수다. 저마다 cell의 Level인지도 본다. 셀이 겹치면 cell은 그 가운데 처음이다.
usize CountAt(StreamingScene& scene, const Vec3d& place, uint32 cell) noexcept {
    Array<ObjectHandle> out(scene.allocator);
    CHECK(scene.world->AppendStreamingCellLevels(place, out));
    for (const ObjectHandle level : out) {
        const auto number = scene.world->GetLevelStreamingCell(level);
        CHECK((number && number.Value() >= static_cast<int32>(cell)));
        CHECK(scene.streaming->CellLevel(static_cast<uint32>(number.Value())) == level);
    }

    return out.Size();
}

} // namespace

// 올라 있는 셀만 준다. 내리면 바로 빠진다.
TEST(WorldStreamingCellLocator_GivesLoadedCells) {
    StreamingScene scene({.cells = 2});
    REQUIRE(scene.ready);
    CHECK(CountAt(scene, PlaceOf(0), 0) == 0);
    REQUIRE(scene.Frames(2));
    REQUIRE(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK((CountAt(scene, PlaceOf(0), 0) == 1 && CountAt(scene, PlaceOf(1), 1) == 0));
    CHECK(CountAt(scene, Vec3d(CellSpacing * 0.5, 0.0, 0.0), 0) == 0); // 셀이 없는 자리다
    scene.MoveTo(1);
    REQUIRE(scene.Frames(3));
    REQUIRE(scene.StateOf(0) == StreamingCellState::Unloaded);
    CHECK((CountAt(scene, PlaceOf(0), 0) == 0 && CountAt(scene, PlaceOf(1), 1) == 1));
}

// 겹친 셀은 모두 주고, World에 넣지 않은 셀은 주지 않는다.
TEST(WorldStreamingCellLocator_GivesEveryCellAtThePlace) {
    StreamingScene scene({.cells = 3, .stacked = true, .layered = true});
    REQUIRE((scene.ready && scene.Frames(4)));
    REQUIRE(scene.StateOf(2) == StreamingCellState::Unloaded); // 꺼 둔 층이다
    CHECK(CountAt(scene, PlaceOf(0), 0) == 2);
    REQUIRE(scene.streaming->SetLayerState(LayerAsset, WorldLayerState::Activated, false));
    REQUIRE(scene.Frames(3));
    CHECK(CountAt(scene, PlaceOf(0), 0) == 3);
    REQUIRE(scene.world->DestroyLevel(scene.world->MainLevel()));
    REQUIRE(scene.Frames(3));
    CHECK(CountAt(scene, PlaceOf(0), 0) == 0);
}

// 스트리밍하지 않는 맵에는 셀이 없다.
TEST(WorldStreamingCellLocator_PlainMapsHaveNoCells) {
    StreamingScene scene({.cells = 1, .streaming = false});
    REQUIRE((scene.ready && scene.Frames(2)));
    CHECK(CountAt(scene, PlaceOf(0), 0) == 0);
}

// 할당에 실패하면 더한 것을 모두 뺀다.
TEST(WorldStreamingCellLocator_FailuresAddNothing) {
    StreamingScene scene({.cells = MaxCells, .stacked = true});
    REQUIRE((scene.ready && scene.Frames(6)));
    REQUIRE(scene.CellLevels() == MaxCells);
    bool isDone = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; !isDone; ++attempt) {
        test::NFailAllocator failing(scene.allocator);
        Array<ObjectHandle> out(failing);
        REQUIRE(out.TryPushBack(scene.world->MainLevel()));
        failing.FailOnAttempt(attempt);
        const auto added = scene.world->AppendStreamingCellLevels(PlaceOf(0), out);
        isDone = added.IsOk();
        failures += isDone ? 0 : 1;
        CHECK((isDone || added.Error() == ErrorCode::OutOfMemory));
        CHECK(out.Size() == (isDone ? 1 + MaxCells : 1));
        CHECK(out[0] == scene.world->MainLevel());
        REQUIRE(attempt < 20);
    }

    CHECK(failures > 0);
}

} // namespace rocks::world_streaming_cell_locator_tests_file

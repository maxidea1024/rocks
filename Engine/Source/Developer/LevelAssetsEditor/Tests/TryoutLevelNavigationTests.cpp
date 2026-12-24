#include "CookedLevelTestSupport.h"
#include "CookedStreamingLevelTestSupport.h"
#include "LevelCellCookTestSupport.h"
#include "LevelNavigationTestSupport.h"
#include "LevelStreamingTestSupport.h"
#include "RecordingNavigation.h"
#include "TryoutCellsTestSupport.h"

#include <LevelAssets/LevelAdopt.h>
#include <LevelAssetsEditor/TryoutLevelCells.h>
#include <World/Actor.generated.h>

// Tryout 셀의 navigation 데이터 시험이다(Docs/Design/Navigation 8.5·8.10절 NV9b): 편집 World의
// navmesh를 쿠킹과 같게 나누고, 짓지 않은 편집 World는 저장한 데이터를 쓰고, 셀을 올릴 때마다 같은
// 데이터를 넘긴다.
namespace rocks::tryout_level_navigation_tests_file {

using namespace level_cell_cook_test;
using namespace level_navigation_test;
using namespace tryout_cells_test;

namespace {

constexpr double SavedHeight = 0.0;
constexpr double UnsavedHeight = 40.0;
constexpr double FarX = 5100.0;

// Actor 둘(첫 칸과 먼 칸)과 작은 묶음의 스트리밍 레벨이다.
bool MakeLevel(DescriptorScene& scene) noexcept {
    return EnableStreaming(scene) && UseSmallChunks(scene) &&
           !PointActor<Actor>(scene, Vec3d(100.0, 100.0, 0.0)).IsNull() &&
           !PointActor<Actor>(scene, Vec3d(FarX, 100.0, 0.0)).IsNull();
}

// 셀마다 whole을 나눈 데이터를 가졌는지다.
bool HasCellsOf(const TryoutLevelCells& cells, Span<const uint8> whole) noexcept {
    bool same = cells.navigation.Size() == cells.records.Size();
    usize withTiles = 0;
    for (usize index = 0; same && index < cells.records.Size(); ++index) {
        const Array<uint8> expected = ExpectedCell(whole, cells.records[index].x);
        same = SameNavigation(cells.navigation[index].View(), expected.View()) &&
               cells.records[index].navigationRawBytes == expected.Size();
        withTiles += expected.IsEmpty() ? 0u : 1u;
    }

    return same && withTiles == StripChunks;
}

} // namespace

// 편집 World가 지은 지금의 navmesh를 나눈다. 저장한 데이터가 달라도 지금 것을 쓴다.
TEST(TryoutLevelNavigation_SplitsTheEditedNavMesh) {
    const Array<uint8> saved = StripNavigation(SavedHeight);
    const Array<uint8> edited = StripNavigation(UnsavedHeight);
    REQUIRE(!saved.IsEmpty());
    REQUIRE(!edited.IsEmpty());
    REQUIRE(!SameNavigation(saved.View(), edited.View()));
    RecordingNavigation editNavigation;
    RecordingNavigation tryoutNavigation;
    TryoutCellsScene tryout("tryout-navigation");
    REQUIRE(tryout.ready);
    REQUIRE(MakeLevel(tryout.scene));
    REQUIRE(ExportBytes(editNavigation, saved.View()));
    REQUIRE(tryout.scene.world->SetNavigationSystem(&editNavigation));
    REQUIRE(tryout.scene.Save());
    REQUIRE(ExportBytes(editNavigation, edited.View()));
    REQUIRE(tryout.Encode());
    CHECK(SameNavigation(tryout.body.streaming.navigation.View(), edited.View()));

    REQUIRE(tryout.host.world->SetNavigationSystem(&tryoutNavigation));
    REQUIRE(tryout.OpenMap());
    CHECK(HasCellsOf(tryout.cells, edited.View()));
    CHECK(tryoutNavigation.adoptions == 1);
    CHECK(SameNavigation(tryoutNavigation.adopted.View(), ExpectedMain(edited.View()).View()));

    // 셀마다 자기 데이터를 넘긴다. 내린 셀을 다시 올려도 같다.
    for (uint32 round = 0; round < 2; ++round) {
        for (uint32 cell = 0; cell < tryout.cells.records.Size(); ++cell) {
            const ObjectHandle level = tryout.OpenCell(cell);
            REQUIRE(!level.IsNull());
            const Array<uint8> expected = ExpectedCell(edited.View(), tryout.cells.records[cell].x);
            CHECK(SameNavigation(tryoutNavigation.adopted.View(), expected.View()));
            REQUIRE(tryout.host.world->DestroyLevel(level));
            REQUIRE(tryout.host.world->Settle());
        }
    }
}

// 쿠킹한 셀과 같은 byte다.
TEST(TryoutLevelNavigation_MatchesTheCook) {
    const Array<uint8> whole = StripNavigation(SavedHeight);
    REQUIRE(!whole.IsEmpty());
    RecordingNavigation navigation;
    TryoutCellsScene tryout("tryout-navigation-cook");
    REQUIRE(tryout.ready);
    REQUIRE(MakeLevel(tryout.scene));
    REQUIRE(ExportBytes(navigation, whole.View()));
    REQUIRE(tryout.scene.world->SetNavigationSystem(&navigation));
    REQUIRE(tryout.scene.Save());
    CellCook cooked(tryout.scene.env.allocator);
    REQUIRE(CookMain(tryout.scene, cooked, {}));
    cooked_streaming_level_test::CookedStreamingLevel level(tryout.scene, cooked, 1);
    REQUIRE(level.asset != nullptr);
    REQUIRE(tryout.Encode());
    REQUIRE(tryout.Prepare(nullptr));
    REQUIRE(tryout.cells.records.Size() == level.asset->streamingCells.Size());
    REQUIRE(tryout.cells.navigation.Size() == tryout.cells.records.Size());
    for (usize index = 0; index < tryout.cells.records.Size(); ++index) {
        const StreamingCellRecord& cell = level.asset->streamingCells[index];
        CHECK(SameCell(tryout.cells.records[index], cell));
        Array<uint8> bytes(tryout.scene.env.allocator);
        if (!cell.navigationData.IsEmpty()) {
            REQUIRE(cooked_level_test::CookedBulkBytes(
                level.env, *level.registry, level.loaded, cooked.sink.Bytes(),
                cooked.sidecar.Bytes(), cell.navigationData, cell.navigationCodec,
                cell.navigationRawBytes, bytes, level.inPackage));
        }

        CHECK(SameNavigation(tryout.cells.navigation[index].View(), bytes.View()));
    }
}

// 이 세션에서 navmesh를 짓지 않았거나 navigation이 없는 편집 World는 저장한 데이터를 쓴다.
TEST(TryoutLevelNavigation_UsesStoredData) {
    const Array<uint8> whole = StripNavigation(SavedHeight);
    REQUIRE(!whole.IsEmpty());
    RecordingNavigation navigation;
    TryoutCellsScene tryout("tryout-navigation-stored");
    REQUIRE(tryout.ready);
    REQUIRE(MakeLevel(tryout.scene));
    REQUIRE(ExportBytes(navigation, whole.View()));
    REQUIRE(tryout.scene.world->SetNavigationSystem(&navigation));
    REQUIRE(tryout.scene.Save());

    navigation.exportError = ErrorCode::NotReady;
    REQUIRE(tryout.Encode());
    CHECK(SameNavigation(tryout.body.streaming.navigation.View(), whole.View()));
    REQUIRE(tryout.Prepare(nullptr));
    CHECK(HasCellsOf(tryout.cells, whole.View()));

    REQUIRE(tryout.scene.world->SetNavigationSystem(nullptr));
    REQUIRE(tryout.Encode());
    CHECK(SameNavigation(tryout.body.streaming.navigation.View(), whole.View()));
}

// 내보내지 못하면 알리고 데이터 없이 시작한다. 낡은 저장 데이터로 바꾸지 않는다.
TEST(TryoutLevelNavigation_ExportFailureIsReported) {
    const Array<uint8> whole = StripNavigation(SavedHeight);
    REQUIRE(!whole.IsEmpty());
    RecordingNavigation navigation;
    DescriptorLogs logs("the level is played without it");
    REQUIRE(logs.started);
    TryoutCellsScene tryout("tryout-navigation-failure");
    REQUIRE(tryout.ready);
    REQUIRE(MakeLevel(tryout.scene));
    REQUIRE(ExportBytes(navigation, whole.View()));
    REQUIRE(tryout.scene.world->SetNavigationSystem(&navigation));
    REQUIRE(tryout.scene.Save());
    navigation.exportError = ErrorCode::CapacityExceeded;
    REQUIRE(tryout.Encode());
    logs.Pump();
    CHECK(logs.counter.warnings == 1);
    CHECK(tryout.body.streaming.navigation.IsEmpty());

    // 할당 실패는 Tryout을 멈춘다.
    navigation.exportError = ErrorCode::OutOfMemory;
    CHECK(tryout.Encode().Error() == ErrorCode::OutOfMemory);
}

// 지은 적도 저장한 적도 없는 레벨은 데이터 없이 나뉜다.
TEST(TryoutLevelNavigation_LevelsWithoutData) {
    RecordingNavigation navigation;
    TryoutCellsScene tryout("tryout-navigation-none");
    REQUIRE(tryout.ready);
    REQUIRE(MakeLevel(tryout.scene));
    REQUIRE(tryout.scene.Save());
    REQUIRE(tryout.Encode());
    CHECK(tryout.body.streaming.navigation.IsEmpty());
    REQUIRE(tryout.host.world->SetNavigationSystem(&navigation));
    REQUIRE(tryout.OpenMap());
    CHECK(navigation.adoptions == 1 && navigation.adopted.IsEmpty());
    REQUIRE(tryout.cells.records.Size() == 2);
    REQUIRE(tryout.cells.navigation.Size() == 2);
    for (const Array<uint8>& cell : tryout.cells.navigation) {
        CHECK(cell.IsEmpty());
    }
}

// 본문을 다시 떠 셀을 갱신해도(스크립트 다시 읽기) navigation 데이터는 같다.
TEST(TryoutLevelNavigation_RefreshKeepsTheData) {
    const Array<uint8> whole = StripNavigation(SavedHeight);
    REQUIRE(!whole.IsEmpty());
    RecordingNavigation navigation;
    TryoutCellsScene tryout("tryout-navigation-refresh");
    REQUIRE(tryout.ready);
    REQUIRE(MakeLevel(tryout.scene));
    REQUIRE(ExportBytes(navigation, whole.View()));
    REQUIRE(tryout.scene.world->SetNavigationSystem(&navigation));
    REQUIRE(tryout.Encode());
    REQUIRE(tryout.OpenMap());
    REQUIRE(HasCellsOf(tryout.cells, whole.View()));
    REQUIRE(RefreshTryoutCells(tryout.host.allocator, *tryout.host.world, tryout.body, nullptr,
                               tryout.cells));
    CHECK(HasCellsOf(tryout.cells, whole.View()));
}

} // namespace rocks::tryout_level_navigation_tests_file

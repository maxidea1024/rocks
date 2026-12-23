#include "PrefabStreamingGameTestScene.h"

// prefab 배치가 든 셀을 내리고 다시 읽는 시험이다(Docs/Design/WorldStreaming 4.4.3절·5.5절 WS5):
// 옛 셀 Level이 파괴를 기다리는 동안 같은 셀을 다시 바라도 펼친 Actor의 Entity ID와 배치 열쇠가
// 겹치지 않는다.
namespace rocks::prefab_streaming_runtime_tests_file {

using namespace prefab_streaming_game_test;

namespace {

// 기본 격자에서 두 배치가 서로의 로드 범위 밖인 자리(cm)다.
constexpr double DistantX = 1000000.0;

// 배치 둘이 있는 스트리밍 레벨을 저장한다.
bool SavePlacedCells(PlacementScene& scene) noexcept {
    EditorSide side(scene);
    if (!side.Start(2) || !side.Open()) {
        return false;
    }

    auto close = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
    auto distant = side.Place(SecondInstance, At(DistantX, 0.0, 0.0));
    auto enabled = side.world->With<WorldSettings>(
        side.world->LevelWorldSettings(side.level),
        [](WorldSettings& settings) noexcept { settings.streaming.enabled = true; });
    return close && distant && enabled && side.Save().IsOk();
}

} // namespace

TEST(PrefabStreaming_ReloadsPlacedCellWhileOldLevelLeaves) {
    PlacementScene scene("prefab-streaming-runtime");
    REQUIRE(scene.ready && SavePlacedCells(scene));
    StreamedPrefabGame game(scene, {});
    REQUIRE(game.ready);
    REQUIRE(
        game.RunUntil([&]() noexcept { return !game.ExpandedOf(FirstInstance, Guid{}).IsNull(); }));
    CHECK(game.ExpandedOf(SecondInstance, Guid{}).IsNull());
    const ObjectHandle first = game.ExpandedOf(FirstInstance, Guid{});
    const Guid entity = game.world->GetEntityId(first);
    auto level = game.world->GetActorLevel(first);
    REQUIRE(level);

    // 파괴를 기다리는 동안 다시 바란다.
    REQUIRE(game.world->DestroyLevel(level.Value()));
    REQUIRE(game.RunUntil([&]() noexcept {
        const ObjectHandle again = game.ExpandedOf(FirstInstance, Guid{});
        return !again.IsNull() && again != first;
    }));
    CHECK(game.world->GetEntityId(game.ExpandedOf(FirstInstance, Guid{})) == entity);
    CHECK(!game.world->HasLevel(level.Value()));
    CHECK(game.streaming->Stats().failedCells == 0);

    // 멀리 갔다가 돌아와도 같다.
    game.source.location = Vec3d(DistantX, 0.0, 0.0);
    REQUIRE(game.RunUntil(
        [&]() noexcept { return !game.ExpandedOf(SecondInstance, Guid{}).IsNull(); }));
    REQUIRE(
        game.RunUntil([&]() noexcept { return game.ExpandedOf(FirstInstance, Guid{}).IsNull(); }));
    game.source.location = Vec3d{};
    REQUIRE(
        game.RunUntil([&]() noexcept { return !game.ExpandedOf(FirstInstance, Guid{}).IsNull(); }));
    CHECK(game.world->GetEntityId(game.ExpandedOf(FirstInstance, Guid{})) == entity);
    CHECK(game.streaming->Stats().failedCells == 0);
}

} // namespace rocks::prefab_streaming_runtime_tests_file

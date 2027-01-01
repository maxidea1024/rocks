#include "CookedStreamingLevelTestSupport.h"
#include "LevelHlodCookTestSupport.h"
#include "TryoutCellsTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <LevelAssetsEditor/TryoutLevelCells.h>

// Tryout이 마지막으로 구운 HLOD를 셀로 잇는 시험이다(Docs/Design/Hlod 7.8절): 셀과 격자가 쿠킹과
// 같고, 뜬 뒤의 저장이 섞이지 않고, 낡은 결과는 쓰고, 읽거나 나눌 수 없는 결과는 플레이를 막지
// 않는다.
namespace rocks::tryout_level_hlod_tests_file {

using namespace cooked_streaming_level_test;
using namespace level_hlod_test;
using namespace tryout_cells_test;

namespace {

constexpr Guid StrayEntity{0x0e7e0000bb120000ull, 0x51};

// 0번과 5번 칸에 Actor가 하나씩 있고 그 둘을 구운 레벨이다.
struct TryoutHlodScene {
    explicit TryoutHlodScene(const char* name) noexcept : tryout(name), baked(tryout.scene) {
        if (!tryout.ready || !baked.ready) {
            return;
        }

        near = PointActor<SaveActor>(tryout.scene, Vec3d(100.0, 100.0, 0.0));
        far = PointActor<SaveActor>(tryout.scene, Vec3d(5100.0, 100.0, 0.0));
        ready = !near.IsNull() && !far.IsNull() && !baked.Bake(0).IsNull() &&
                !baked.Bake(5).IsNull() && baked.FinishBake() && baked.SaveAll();
    }

    usize HlodCells() const noexcept {
        usize count = 0;
        for (const StreamingCellRecord& cell : tryout.cells.records) {
            count += cell.hlod ? 1 : 0;
        }

        return count;
    }

    TryoutCellsScene tryout;
    HlodBakeScene baked;
    ObjectHandle near;
    ObjectHandle far;
    bool ready = false;
};

} // namespace

TEST(TryoutLevelHlod_MatchesTheCook) {
    TryoutHlodScene scene("tryout-hlod-cook");
    REQUIRE(scene.ready);
    TryoutCellsScene& tryout = scene.tryout;
    REQUIRE(tryout.Encode());
    CellCook cooked(tryout.scene.env.allocator);
    REQUIRE(CookMain(tryout.scene, cooked, ClientOptions()));
    const CookedStreamingLevel level(tryout.scene, cooked, 70);
    REQUIRE(level.asset != nullptr);

    // 뜬 뒤에 바꾼 굽기 결과는 다음 Tryout부터 보인다.
    LevelHlodData* data = scene.baked.Data();
    REQUIRE(data != nullptr);
    data->publishId = Guid{};
    REQUIRE(scene.baked.PointMainAt(AssetId{}));

    REQUIRE(tryout.OpenMap());
    const Array<StreamingCellRecord>& expected = level.asset->streamingCells;
    REQUIRE(expected.Size() == 4 && tryout.cells.records.Size() == 4);
    for (usize index = 0; index < 4; ++index) {
        CHECK(SameCell(tryout.cells.records[index], expected[index]));
        CHECK(tryout.cells.records[index].hlodSources.Size() == (index < 2 ? 0 : 1));
    }

    // 편집기와 이름 풀이 다르므로 이름을 Tryout World의 풀에서 찾는다.
    auto name = tryout.host.names.TryIntern("Main:Hlod0");
    REQUIRE(name);
    REQUIRE(tryout.cells.hlodGrids.Size() == 1);
    CHECK(tryout.cells.hlodGrids[0].name == name.Value() &&
          tryout.cells.hlodGrids[0].cellSize == HlodCellSize &&
          tryout.cells.hlodGrids[0].loadingRange == HlodLoadingRange);

    World& world = *tryout.host.world;
    const Guid entity = HlodBakeScene::Entity(scene.baked.SourceCell(0));
    CHECK(world.FindActorByEntityId(entity).IsNull());
    REQUIRE(!tryout.OpenCell(2).IsNull());
    CHECK(!world.FindActorByEntityId(entity).IsNull());
    CHECK(tryout.Copied(scene.near).IsNull());

    // 스크립트를 다시 읽은 뒤에도 셀 번호가 같다.
    REQUIRE(RefreshTryoutCells(tryout.host.allocator, world, tryout.body, tryout.cells));
    REQUIRE(tryout.cells.records.Size() == 4 && tryout.cells.hlodGrids.Size() == 1);
    CHECK(SameCell(tryout.cells.records[3], expected[3]));
}

// 굽지 않은 셀이 생기거나 대신하던 셀이 없어져도 플레이한다. 뺀 Actor의 셀만 없다.
TEST(TryoutLevelHlod_PlaysStaleBakes) {
    TryoutHlodScene scene("tryout-hlod-stale");
    REQUIRE(scene.ready);
    TryoutCellsScene& tryout = scene.tryout;
    REQUIRE(tryout.scene.world->DestroyActor(scene.far));
    REQUIRE(!PointActor<SaveActor>(tryout.scene, Vec3d(9100.0, 100.0, 0.0)).IsNull());
    REQUIRE(tryout.Encode() && tryout.OpenMap());
    CHECK(tryout.cells.records.Size() == 3 && scene.HlodCells() == 1);
}

// 상한 굽기 결과는 HLOD만 없앤다.
TEST(TryoutLevelHlod_PlaysWithoutDamagedBakes) {
    TryoutHlodScene scene("tryout-hlod-damaged");
    REQUIRE(scene.ready);
    TryoutCellsScene& tryout = scene.tryout;
    REQUIRE(!scene.baked.AddActor(StrayEntity).IsNull() && scene.baked.SaveAll());
    REQUIRE(tryout.Encode());
    CHECK(tryout.body.streaming.hlod.baked);
    AssetDiagnosticCode code = AssetDiagnosticCode::CorruptPackage;
    REQUIRE(tryout.Prepare(&code));
    CHECK(code == AssetDiagnosticCode::None);
    CHECK(tryout.cells.records.Size() == 2 && scene.HlodCells() == 0 &&
          tryout.cells.hlodGrids.IsEmpty());

    // 표가 규칙에 어긋나면 읽을 때 안다.
    scene.baked.Data()->cells.Clear();
    REQUIRE(tryout.Encode());
    CHECK(!tryout.body.streaming.hlod.looked && tryout.body.streaming.hlod.actors.IsEmpty());
    REQUIRE(tryout.Prepare(nullptr));
    CHECK(tryout.cells.records.Size() == 2 && scene.HlodCells() == 0);
}

TEST(TryoutLevelHlod_LevelsWithoutBakes) {
    TryoutCellsScene tryout("tryout-hlod-none");
    REQUIRE(tryout.ready && EnableStreaming(tryout.scene));
    REQUIRE(!PointActor<SaveActor>(tryout.scene, Vec3d(100.0, 100.0, 0.0)).IsNull());
    REQUIRE(tryout.Encode());
    CHECK(tryout.body.streaming.hlod.looked && !tryout.body.streaming.hlod.baked);
    REQUIRE(tryout.Prepare(nullptr));
    CHECK(tryout.cells.records.Size() == 1 && tryout.cells.hlodGrids.IsEmpty());

    // 가리키는 자료의 파일이 없다.
    LevelAsset* main = EditAsset(tryout.scene);
    REQUIRE(main != nullptr && main->hlodData.TryAssign(HlodBakeScene::DataId(), ""));
    REQUIRE(tryout.Encode());
    CHECK(!tryout.body.streaming.hlod.looked);
    REQUIRE(tryout.Prepare(nullptr));
    CHECK(tryout.cells.records.Size() == 1);
}

} // namespace rocks::tryout_level_hlod_tests_file

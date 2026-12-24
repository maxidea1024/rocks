#include "CookedLevelTestSupport.h"
#include "LevelCellCookTestSupport.h"
#include "LevelStreamingTestSupport.h"
#include "TryoutCellsTestSupport.h"

#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/WorldLayerAsset.generated.h>
#include <LevelAssetsEditor/TryoutLevelCells.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <WorldTestFixtures/NativeEditDataFixture.generated.h>
#include <WorldTestFixtures/NativeEditDataFixture.h>

// Tryout 레벨의 셀 나누기 시험이다(Docs/Design/WorldStreaming 4.12절·5.5절 WS6): 쿠킹과 같은 셀이
// 나오고, 주 본문과 셀을 따로 편입하고, native 편집 데이터가 자기 셀을 따라가고, 저장하지 않은
// 편집까지 뜨되 뜬 뒤의 편집은 섞이지 않고, 나누지 않는 레벨은 그대로 통째 편입된다.
namespace rocks::tryout_level_cells_tests_file {

using namespace level_cell_cook_test;
using namespace tryout_cells_test;
using cooked_level_test::LoadCooked;
using cooked_level_test::LoadedCookedLevel;
using cooked_level_test::MakeLoadRegistry;
using world_fixture::NativePayloadComponent;
using world_fixture::NativePayloadPoison;
using world_fixture::SaveActor;

namespace {

constexpr uint64 NotesLayerId = 5496;
constexpr int32 NightPriority = 10;
constexpr int32 SavedScore = 7;
constexpr int32 LaterScore = 8;
constexpr double TooFar = 1.0e30;
constexpr LinearColor NightColor{0.0f, 0.0f, 1.0f, 1.0f};
constexpr uint8 NearPayload[] = {4, 2};
constexpr uint8 PoisonPayload[] = {NativePayloadPoison, 1};

} // namespace

TEST(TryoutLevelCells_MatchTheCook) {
    TryoutCellsScene tryout("tryout-cells-cook");
    REQUIRE(tryout.ready);
    DescriptorScene& scene = tryout.scene;
    REQUIRE(EnableStreaming(scene));
    REQUIRE(AddMapLayer(scene, NightId, NightPriority));
    const ObjectHandle nearby = PointActor<SaveActor>(scene, Vec3d(100.0, 100.0, 0.0));
    const ObjectHandle distant = PointActor<Actor>(scene, Vec3d(5100.0, 200.0, 0.0));
    const ObjectHandle night = PointActor<Actor>(scene, Vec3d(100.0, 100.0, 0.0));
    REQUIRE(!nearby.IsNull() && !distant.IsNull() && !night.IsNull());
    REQUIRE(!scene.Spawn<Actor>().IsNull());
    const uint64 layers[] = {NightId};
    REQUIRE(SetLayers(scene, night, layers));
    REQUIRE(scene.Save());

    CellCook cooked(scene.env.allocator);
    REQUIRE(CookMain(scene, cooked, {}));
    UniquePtr<ObjectRegistry> registry = MakeLoadRegistry(scene.env, 1);
    REQUIRE(registry.Get() != nullptr);
    LoadedCookedLevel loaded;
    REQUIRE(LoadCooked(scene.env, *registry, cooked.sink.Bytes(), loaded));
    const LevelAsset* asset = Pointer<LevelAsset>(*registry, loaded.asset);
    REQUIRE(asset != nullptr);

    REQUIRE(tryout.Encode());
    CHECK(tryout.body.streaming.enabled);
    REQUIRE(tryout.Prepare(nullptr));
    REQUIRE(asset->streamingCells.Size() == 3);
    REQUIRE(tryout.cells.records.Size() == 3);
    CHECK(tryout.cells.bodies.Size() == 3 && tryout.cells.nativeNodes.Size() == 3);
    for (usize index = 0; index < 3; ++index) {
        CHECK(SameCell(tryout.cells.records[index], asset->streamingCells[index]));
        CHECK(tryout.cells.records[index].bodyRawBytes == tryout.cells.bodies[index].Size());
        CHECK(!tryout.cells.bodies[index].IsEmpty());
    }
}

// 주 본문에는 셀로 간 Actor가 없고, 셀은 순서와 무관하게 편입하고 다시 읽을 수 있다.
TEST(TryoutLevelCells_AdoptMapAndCells) {
    TryoutCellsScene tryout("tryout-cells-adopt");
    REQUIRE(tryout.ready);
    DescriptorScene& scene = tryout.scene;
    REQUIRE(EnableStreaming(scene));
    const ObjectHandle nearby = PointActor<SaveActor>(scene, Vec3d(100.0, 0.0, 0.0));
    const ObjectHandle distant = PointActor<Actor>(scene, Vec3d(5100.0, 0.0, 0.0));
    const ObjectHandle always = scene.Spawn<Actor>();
    REQUIRE(!nearby.IsNull() && !distant.IsNull() && !always.IsNull());
    // 저장하지 않은 편집도 뜬다.
    REQUIRE(SetScore(*scene.world, nearby, SavedScore));
    REQUIRE(tryout.Encode());
    REQUIRE(SetScore(*scene.world, nearby, LaterScore));

    REQUIRE(tryout.OpenMap());
    CHECK(tryout.report.adopted.failedActors == 0);
    World& world = *tryout.host.world;
    CHECK(world.MainLevel() == tryout.report.adopted.level);
    CHECK(!tryout.Copied(always).IsNull());
    CHECK(tryout.Copied(nearby).IsNull() && tryout.Copied(distant).IsNull());

    const uint32 farCell = tryout.CellAt(5);
    const uint32 nearCell = tryout.CellAt(0);
    REQUIRE(tryout.cells.records.Size() == 2 && farCell < 2 && nearCell < 2);
    const ObjectHandle farLevel = tryout.OpenCell(farCell);
    REQUIRE(!farLevel.IsNull());
    CHECK(!tryout.Copied(distant).IsNull() && tryout.Copied(nearby).IsNull());
    auto number = world.GetLevelStreamingCell(farLevel);
    CHECK(number && number.Value() == static_cast<int32>(farCell));

    // 뜬 뒤의 편집은 섞이지 않는다. 내린 셀을 다시 읽어도 같다.
    for (uint32 round = 0; round < 2; ++round) {
        const ObjectHandle level = tryout.OpenCell(nearCell);
        REQUIRE(!level.IsNull());
        CHECK(ScoreOf(world, tryout.Copied(nearby)) == SavedScore);
        REQUIRE(world.DestroyLevel(level));
        REQUIRE(world.Settle());
        CHECK(tryout.Copied(nearby).IsNull());
    }

    CHECK(ScoreOf(*scene.world, nearby) == LaterScore);
}

TEST(TryoutLevelCells_NativeDataFollowsActors) {
    TryoutCellsScene tryout("tryout-cells-native");
    REQUIRE(tryout.ready);
    DescriptorScene& scene = tryout.scene;
    REQUIRE(EnableStreaming(scene));
    const ObjectHandle nearby = PointActor<Actor>(scene, Vec3d(100.0, 0.0, 0.0));
    const ObjectHandle distant = PointActor<Actor>(scene, Vec3d(5100.0, 0.0, 0.0));
    const ObjectHandle always = scene.Spawn<Actor>();
    REQUIRE(!nearby.IsNull() && !distant.IsNull() && !always.IsNull());
    const ObjectHandle mainPayload = AddPayloadTo(*scene.world, always, CellPayload);
    const ObjectHandle nearPayload = AddPayloadTo(*scene.world, nearby, NearPayload);
    const ObjectHandle badPayload = AddPayloadTo(*scene.world, distant, PoisonPayload);
    REQUIRE(!mainPayload.IsNull() && !nearPayload.IsNull() && !badPayload.IsNull());
    REQUIRE(tryout.Encode());
    REQUIRE(tryout.body.nativeNodes.Size() == 3 && tryout.body.nativeData.Size() == 3);

    // 주 본문은 자기 노드만 읽는다. 셀의 노드를 찾지 못했다는 오류가 없다.
    REQUIRE(tryout.OpenMap());
    CHECK(tryout.report.nativeDataNodes == 1);
    CHECK(tryout.report.nativeDataError == ErrorCode::None);
    CHECK(HasPayload(tryout, mainPayload, tryout.report.adopted.level, CellPayload));

    const ObjectHandle nearLevel = tryout.OpenCell(tryout.CellAt(0));
    REQUIRE(!nearLevel.IsNull());
    CHECK(HasPayload(tryout, nearPayload, nearLevel, NearPayload));
    // 읽지 못한 데이터는 셀을 막지 않는다.
    const ObjectHandle farLevel = tryout.OpenCell(tryout.CellAt(5));
    REQUIRE(!farLevel.IsNull());
    CHECK(HasPayload(tryout, badPayload, farLevel, {}));
}

// 층은 편집기 패키지 집합에서 읽는다: 저장하지 않은 편집이 보이고, 없는 층은 경고하고 뺀다.
TEST(TryoutLevelCells_ReadsLayers) {
    TryoutCellsScene tryout("tryout-cells-layers");
    REQUIRE(tryout.ready);
    DescriptorScene& scene = tryout.scene;
    REQUIRE(EnableStreaming(scene));
    REQUIRE(scene.NewLayer(NotesLayerId, "/Game/Layers/Notes", WorldLayerType::Editor));
    REQUIRE(AddMapLayer(scene, NightId, NightPriority));
    REQUIRE(AddMapLayer(scene, MissingLayerId, 0));
    REQUIRE(AddMapLayer(scene, NotesLayerId, 0));
    const ObjectHandle night = PointActor<Actor>(scene, Vec3d(100.0, 0.0, 0.0));
    const ObjectHandle missing = PointActor<Actor>(scene, Vec3d(5100.0, 0.0, 0.0));
    REQUIRE(!night.IsNull() && !missing.IsNull());
    const uint64 nightLayers[] = {NightId};
    const uint64 missingLayers[] = {MissingLayerId};
    REQUIRE(SetLayers(scene, night, nightLayers));
    REQUIRE(SetLayers(scene, missing, missingLayers));
    REQUIRE(scene.set.Open(FixedId(NightId)));
    {
        auto borrowed = scene.set.Registry().ResolveForWrite<WorldLayerAsset>(
            scene.set.Access(), RepresentativeOf(scene.set, NightId));
        REQUIRE(borrowed);
        auto layer = borrowed.Value().Get();
        REQUIRE(layer);
        layer.Value()->debugColor = NightColor;
    }

    DescriptorLogs logs("has no asset");
    REQUIRE(logs.started);
    REQUIRE(tryout.Encode());
    logs.Pump();
    CHECK(logs.counter.warnings == 1);
    const Array<TryoutLevelStreaming::Layer>& layers = tryout.body.streaming.layers;
    REQUIRE(layers.Size() == 3);
    CHECK(layers[0].asset == FixedId(NightId) && layers[0].type == WorldLayerType::Runtime &&
          layers[0].debugColor == NightColor.ToSRGB());
    CHECK(layers[1].asset == FixedId(MissingLayerId) && layers[1].type == WorldLayerType::Editor);
    CHECK(layers[2].type == WorldLayerType::Editor);

    REQUIRE(tryout.Prepare(nullptr));
    REQUIRE(tryout.cells.layerTypes.Size() == 3);
    CHECK(tryout.cells.layerTypes[0] == WorldLayerType::Runtime &&
          tryout.cells.layerTypes[2] == WorldLayerType::Editor);
    REQUIRE(tryout.cells.records.Size() == 2);
    // 없는 층은 셀을 나누지 않으므로 CellAt(층 없는 셀)이 찾는다.
    CHECK(tryout.CellAt(5) < 2);
    CHECK(tryout.CellAt(0) == 2);
}

// 층에 든 셀은 저장한 navmesh에 들지 않은 셀로 편입한다(Docs/Design/Navigation 8.7.1절).
TEST(TryoutLevelCells_LayeredCellIsNotBaseNavigation) {
    TryoutCellsScene tryout("tryout-cells-base-navigation");
    REQUIRE(tryout.ready);
    DescriptorScene& scene = tryout.scene;
    REQUIRE(EnableStreaming(scene));
    REQUIRE(AddMapLayer(scene, NightId, NightPriority));
    const ObjectHandle night = PointActor<Actor>(scene, Vec3d(100.0, 0.0, 0.0));
    const ObjectHandle plain = PointActor<Actor>(scene, Vec3d(5100.0, 0.0, 0.0));
    REQUIRE(!night.IsNull() && !plain.IsNull());
    const uint64 nightLayers[] = {NightId};
    REQUIRE(SetLayers(scene, night, nightLayers));
    REQUIRE(tryout.Encode());
    REQUIRE(tryout.OpenMap());
    REQUIRE(tryout.cells.records.Size() == 2);
    for (uint32 cell = 0; cell < tryout.cells.records.Size(); ++cell) {
        const StreamingCellRecord& record = tryout.cells.records[cell];
        CHECK(record.baseNavigation == record.layers.IsEmpty());
        const ObjectHandle level = tryout.OpenCell(cell);
        REQUIRE(!level.IsNull());
        auto base = tryout.host.world->IsLevelBaseNavigation(level);
        REQUIRE(base);
        CHECK(base.Value() == record.layers.IsEmpty());
    }

    CHECK(tryout.CellAt(5) < 2);
    CHECK(tryout.CellAt(0) == 2);
}

// 나누지 않는 레벨은 성공하고 아무것도 더하지 않는다. 앞 Encode의 값도 남지 않는다.
TEST(TryoutLevelCells_SkipsUndividedLevels) {
    TryoutCellsScene tryout("tryout-cells-skip");
    REQUIRE(tryout.ready);
    DescriptorScene& scene = tryout.scene;
    const ObjectHandle nearby = PointActor<Actor>(scene, Vec3d(100.0, 0.0, 0.0));
    REQUIRE(!nearby.IsNull());
    REQUIRE(tryout.Encode());
    CHECK(!tryout.body.streaming.enabled && tryout.body.streaming.descriptors.IsEmpty());
    CHECK(tryout.Prepare(nullptr).Error() == ErrorCode::InvalidArgument);

    REQUIRE(EnableStreaming(scene));
    REQUIRE(tryout.Encode());
    CHECK(tryout.body.streaming.enabled && !tryout.body.streaming.descriptors.IsEmpty());
    // 하위 Level은 스트리밍하지 않는다.
    tryout.body.main = false;
    REQUIRE(EncodeLevelStreamingForTryout(scene.env.allocator, *scene.world, scene.level,
                                          scene.hooks, scene.set, tryout.body));
    CHECK(!tryout.body.streaming.enabled && tryout.body.streaming.descriptors.IsEmpty() &&
          tryout.body.streaming.hooks == nullptr);

    REQUIRE(tryout.Encode());
    REQUIRE(tryout.body.streaming.enabled);
    // 나눌 값이 있어도 PrepareTryoutLevel은 레벨을 통째로 준비한다.
    REQUIRE(
        AdoptTryoutLevel(tryout.host.allocator, *tryout.host.world, tryout.body, nullptr, nullptr));
    CHECK(!tryout.Copied(nearby).IsNull());
}

TEST(TryoutLevelCells_Refusals) {
    TryoutCellsScene tryout("tryout-cells-refusals");
    REQUIRE(tryout.ready);
    DescriptorScene& scene = tryout.scene;
    REQUIRE(EnableStreaming(scene));
    REQUIRE(AddMapLayer(scene, NightId, NightPriority));
    const ObjectHandle nearby = PointActor<Actor>(scene, Vec3d(100.0, 0.0, 0.0));
    REQUIRE(!nearby.IsNull());
    REQUIRE(tryout.Encode());

    // 게임 World는 Tryout이 아니다.
    {
        TryoutHost game(WorldKind::Game);
        REQUIRE(game.world.Get() != nullptr);
        TryoutLevelCells cells(game.allocator);
        TryoutLevelAdoption report;
        CHECK(PrepareTryoutStreamingLevel(game.allocator, *game.world, tryout.body, nullptr, cells,
                                          report, nullptr)
                  .Error() == ErrorCode::InvalidArgument);
    }

    REQUIRE(tryout.Prepare(nullptr));
    REQUIRE(tryout.cells.records.Size() == 1);
    CHECK(PrepareTryoutCell(tryout.host.allocator, *tryout.host.world, tryout.body, tryout.cells, 1,
                            nullptr)
              .Error() == ErrorCode::InvalidArgument);

    // 격자에 놓을 수 없는 묶음은 쿠킹과 같은 오류다. 다시 뜨기의 실패는 셀을 바꾸지 않는다.
    const Guid entity = scene.world->GetEntityId(nearby);
    StreamingActorDescriptor* row = nullptr;
    for (StreamingActorDescriptor& each : tryout.body.streaming.descriptors) {
        row = each.entity == entity ? &each : row;
    }

    REQUIRE(row != nullptr);
    const double edge = row->boundsMax.x;
    row->boundsMax.x = TooFar;
    CHECK(RefreshTryoutCells(tryout.host.allocator, *tryout.host.world, tryout.body, nullptr,
                             tryout.cells)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(tryout.cells.records.Size() == 1 && !tryout.cells.bodies[0].IsEmpty());
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
    CHECK(tryout.Prepare(&code).Error() == ErrorCode::InvalidArgument);
    CHECK(code == AssetDiagnosticCode::StreamingCellTooLarge);
    CHECK(tryout.cells.records.IsEmpty() && tryout.cells.bodies.IsEmpty());
    row->boundsMax.x = edge;
    CHECK(tryout.Prepare(&code));
    CHECK(code == AssetDiagnosticCode::None);

    // 뜨지 않은 층이다.
    tryout.body.streaming.layers.Clear();
    CHECK(tryout.Prepare(nullptr).Error() == ErrorCode::NotFound);

    // 층이 아닌 에셋을 층으로 쓴다.
    REQUIRE(AddMapLayer(scene, BaseId, 0));
    CHECK(tryout.Encode().Error() == ErrorCode::TypeMismatch);
    CHECK(!tryout.body.streaming.enabled && tryout.body.streaming.layers.IsEmpty());
}

// 다시 떠도 셀 번호와 자리가 같고, 다시 뜬 셀을 읽는다.
TEST(TryoutLevelCells_Refresh) {
    TryoutCellsScene tryout("tryout-cells-refresh");
    REQUIRE(tryout.ready);
    DescriptorScene& scene = tryout.scene;
    REQUIRE(EnableStreaming(scene));
    const ObjectHandle nearby = PointActor<SaveActor>(scene, Vec3d(100.0, 0.0, 0.0));
    const ObjectHandle distant = PointActor<Actor>(scene, Vec3d(5100.0, 0.0, 0.0));
    REQUIRE(!nearby.IsNull() && !distant.IsNull());
    REQUIRE(SetScore(*scene.world, nearby, SavedScore));
    REQUIRE(tryout.Encode());
    REQUIRE(tryout.OpenMap());
    TryoutLevelCells refreshed(tryout.host.allocator);
    // 셀 수가 다른 표는 다른 레벨의 것이다.
    CHECK(RefreshTryoutCells(tryout.host.allocator, *tryout.host.world, tryout.body, nullptr,
                             refreshed)
              .Error() == ErrorCode::CorruptData);
    TryoutLevelAdoption report;
    REQUIRE(PrepareTryoutStreamingLevel(tryout.host.allocator, *tryout.host.world, tryout.body,
                                        nullptr, refreshed, report, nullptr));
    REQUIRE(RefreshTryoutCells(tryout.host.allocator, *tryout.host.world, tryout.body, nullptr,
                               refreshed));
    REQUIRE(refreshed.records.Size() == 2 && tryout.cells.records.Size() == 2);
    for (usize index = 0; index < 2; ++index) {
        CHECK(SameCell(refreshed.records[index], tryout.cells.records[index]));
    }

    tryout.cells = Move(refreshed);
    CHECK(!tryout.OpenCell(tryout.CellAt(0)).IsNull());
    CHECK(ScoreOf(*tryout.host.world, tryout.Copied(nearby)) == SavedScore);
}

} // namespace rocks::tryout_level_cells_tests_file

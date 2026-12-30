// 저장한 에셋에서 읽는 grass 머티리얼과, 편집 World 서비스에 붙은 grass map 만들기의 시험이다
// (Docs/Design/Terrain 6.8.7절 4 — 에디터 데이터 빌드): 저장하지 않은 편집, 함수를 고친 뒤의 해시,
// 머티리얼이 아닌 에셋, 자동 저장과 레벨 저장, 다시 연 레벨, 머티리얼만 바뀐 레벨의 dirty, 콘솔
// 명령, 지운 map의 저장, Tryout 동안의 배경 작업, 열린 grass 종류.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/EditorPackageSet.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/ScopeExit.h>
#include <Object/ObjectAccessContext.h>
#include <Progress/ProgressHub.h>
#include <Progress/ProgressSnapshot.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Grass/TerrainGrassType.generated.h>
#include <Terrain/Grass/TerrainGrassType.h>
#include <Terrain/Render/TerrainConsoleSettings.h>
#include <TerrainEditor/Grass/TerrainEditorGrassMaterials.h>
#include <TerrainEditor/Grass/TerrainEditorGrassTypes.h>

#include "../Private/Grass/TerrainGrassProgress.h"
#include "TerrainGrassServiceTestSupport.h"

namespace rocks::test::terrain_editor::grass_service_tests_file {

using namespace grass_service_support;

namespace {

constexpr uint64 GrassMissingId = 5601;
constexpr uint64 GrassSurfaceId = 5602;

// 칸 (0, 0) 짝의 충돌이 저장된 충돌 map으로 만들어졌고 모든 정점이 병합 높이 + raised인지다.
bool GrassCollisionFollows(ServiceTerrainScene& setup, uint16 raised) noexcept {
    const TerrainInfo* info = setup.Subsystem().FindInfo(OpsTerrainGuid());
    if (info == nullptr) {
        return false;
    }

    bool follows = false;
    Array<uint16> expected(TerrainAllocator());
    ContentHash hash{};
    CHECK(setup.GetWorld().With<TerrainComponent>(
        info->FindComponent(IntVec2{}), [&](const TerrainComponent& value) noexcept {
            CHECK(expected.TryAppend(value.EditData()->merged.heights.View()));
            hash = value.EditData()->grass.CollisionHash();
        }));
    CHECK(setup.GetWorld().With<TerrainCollisionComponent>(
        info->FindCollisionComponent(IntVec2{}),
        [&](const TerrainCollisionComponent& value) noexcept {
            const TerrainCollisionData* data = value.CollisionData();
            follows = data != nullptr && !(hash == ContentHash{}) && data->mapHash == hash &&
                      data->heights.Size() == expected.Size() &&
                      value.outputPhysicalMaterials.Size() == 1 &&
                      value.outputPhysicalMaterials[0].asset == FixedId(GrassSurfaceId);
            for (usize vertex = 0; follows && vertex < expected.Size(); ++vertex) {
                follows = data->heights[vertex] == expected[vertex] + raised;
            }
        }));
    return follows;
}

} // namespace

// 저장한 내용만 답한다. 머티리얼이 부르는 함수에 저장하지 않은 편집이 있어도 기다리고, 저장하면 새
// 해시를 준다.
TEST(TerrainEditor_GrassMaterialsReadSavedAssets) {
    AssetEnv env;
    REQUIRE(env.Ready());
    GrassServiceScene scene(env);
    REQUIRE(scene.ready);
    EditorPackageSet& set = scene.setup.Packages();
    TerrainEditorGrassMaterials materials(scene.setup.services);
    const uint64 first = materials.Refresh();
    auto found = materials.Find(FixedId(GrassMaterialId));
    REQUIRE(found && found.Value() != nullptr);
    const ContentHash hash = found.Value()->hash;
    REQUIRE(found.Value()->outputs.Size() == 1);
    CHECK(found.Value()->outputs[0].name.View() == GrassOutputName);
    CHECK(found.Value()->outputs[0].grassType == FixedId(GrassTypeId));
    CHECK(materials.Refresh() == first);

    // 머티리얼이 아니거나 없는 에셋은 grass가 없는 것이지 오류가 아니다.
    const AssetId others[] = {FixedId(GrassTypeId), FixedId(GrassMissingId), AssetId{}};
    for (const AssetId& other : others) {
        auto none = materials.Find(other);
        CHECK((none && none.Value() == nullptr));
    }

    REQUIRE(asset_test::WithBorrow<MaterialFunction>(
        set.Registry(), editor_set_test::RepresentativeOf(set, GrassFunctionId),
        [&](MaterialFunction& function) noexcept {
            return scene.assets->AddNode(function.graph, TerrainLayerWeightNodeType,
                                         TerrainLayerWeightProperties{});
        }));
    REQUIRE(set.MarkDirty(FixedId(GrassFunctionId)));
    const uint64 edited = materials.Refresh();
    CHECK(edited > first);
    CHECK(materials.Find(FixedId(GrassMaterialId)).Error() == ErrorCode::NotReady);
    CHECK(materials.Refresh() == edited);
    REQUIRE(scene.assets->Save(GrassFunctionId));
    CHECK(materials.Refresh() > edited);
    auto saved = materials.Find(FixedId(GrassMaterialId));
    REQUIRE(saved && saved.Value() != nullptr);
    CHECK(!(saved.Value()->hash == hash));
    CHECK(scene.setup.EditorErrors() == 0 && scene.setup.EditorWarnings() == 0);
}

// 서비스 tick이 map을 만들고 레벨은 저장된 채로 둔다. 자동 저장은 만들지 않고, 레벨 저장은 남은
// 것을 끝낸다. 다시 연 레벨은 그릴 것이 없다.
TEST(TerrainEditor_GrassServiceBuildsAndSaves) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FakeGrassRenderer renderer;
    GrassServiceScene scene(env);
    REQUIRE(scene.ready);
    ServiceTerrainScene& setup = scene.setup;
    REQUIRE(setup.SpawnTerrain(false));
    REQUIRE(scene.assets->UseMaterial(setup.GetWorld(), setup.spawned.owner, GrassMaterialId));
    REQUIRE(setup.level.SaveSettled());
    setup.service.SetGrassRenderer(&renderer);
    setup.services.Tick();
    REQUIRE(renderer.waiting.Size() == 1);
    CHECK(renderer.waiting[0].material == FixedId(GrassMaterialId));
    const usize undo = setup.History().UndoCount();
    renderer.CompleteAll();
    setup.services.Tick();
    CHECK(ReadGrass(setup.GetWorld(), setup.spawned.component).map);
    CHECK(!setup.LevelDirty() && setup.History().UndoCount() == undo);

    REQUIRE(scene.assets->Touch<Material>(GrassMaterialId));
    setup.services.NotifySaving(FixedId(MainLevelId), true);
    CHECK(renderer.waits == 0);
    REQUIRE(setup.level.SaveSettled());
    CHECK(renderer.waits == 1 && !setup.LevelDirty());
    TerrainEditorGrassMaterials materials(setup.services);
    auto grass = materials.Find(FixedId(GrassMaterialId));
    REQUIRE(grass && grass.Value() != nullptr);
    const ContentHash key = ReadGrass(setup.GetWorld(), setup.spawned.component).key;
    CHECK(key == CurrentKey(setup.GetWorld(), setup.spawned.component, grass.Value()->hash));

    const uint32 begins = renderer.begins;
    REQUIRE(setup.level.levels->Close());
    REQUIRE(setup.OpenLevel());
    setup.services.Tick();
    setup.services.Tick();
    const TerrainInfo* info = setup.Subsystem().FindInfo(OpsTerrainGuid());
    REQUIRE(info != nullptr);
    const TerrainGrassBuilder* builder = setup.service.FindGrassBuilder(setup.GetWorld());
    REQUIRE(builder != nullptr);
    CHECK(builder->PendingCount() == 0 && renderer.begins == begins);
    CHECK(ReadGrass(setup.GetWorld(), info->FindComponent(IntVec2{})).key == key);
    setup.service.SetGrassRenderer(nullptr);
    CHECK(setup.EditorErrors() == 0 && setup.EditorWarnings() == 0);
}

// 레벨 저장은 병합, 그림, 그림으로 만드는 충돌을 모두 끝낸다(4.7.4절). 다시 연 레벨은 할 일이 없고
// dirty가 아니다. 충돌을 만들기 전에 저장된 레벨은 열 때 맞춘다.
TEST(TerrainEditor_GrassServiceBakesCollisionBeforeSave) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FakeGrassRenderer renderer;
    GrassServiceScene scene(env);
    REQUIRE(scene.ready);
    ServiceTerrainScene& setup = scene.setup;
    REQUIRE(scene.assets->CreateAsset("/Game/Terrain/Surface",
                                      GeneratedType<PhysicalMaterial>::Id(), GrassSurfaceId) &&
            scene.assets->Save(GrassSurfaceId));
    REQUIRE(scene.assets->Edit<Material>(
        GrassMaterialId, [&](nodegraph::GraphDocument& graph) noexcept {
            graph.graphs[0].nodes.Clear();
            return scene.assets->AddPhysicalMaterial(graph, GrassSurfaceId);
        }));
    REQUIRE(setup.SpawnTerrain(false));
    REQUIRE(scene.assets->UseMaterial(setup.GetWorld(), setup.spawned.owner, GrassMaterialId));
    REQUIRE(
        setup.GetWorld().With<TerrainProxy>(setup.spawned.owner, [](TerrainProxy& proxy) noexcept {
            proxy.bakeMaterialPositionOffsetIntoCollision = true;
        }));
    setup.service.SetGrassRenderer(&renderer);
    constexpr TerrainMergeKind Merged = TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap;
    REQUIRE(setup.Subsystem().RequestFullMerge(OpsTerrainGuid(), Merged));
    renderer.raised = 64;
    REQUIRE(setup.level.SaveSettled());
    CHECK(GrassCollisionFollows(setup, 64));
    CHECK(!setup.HasMerge() && !setup.LevelDirty());

    const uint32 begins = renderer.begins;
    const auto reopen = [&]() noexcept {
        const bool opened = setup.level.levels->Close().IsOk() && setup.OpenLevel();
        setup.services.Tick();
        setup.services.Tick();
        return opened;
    };
    REQUIRE(reopen());
    CHECK(renderer.begins == begins && GrassCollisionFollows(setup, 64));
    CHECK(!setup.HasMerge() && !setup.LevelDirty());

    // 병합이 충돌을 다시 만들어도 저장된 값을 쓰므로 다시 열 때 할 일이 없다.
    REQUIRE(setup.Subsystem().RequestFullMerge(OpsTerrainGuid(), Merged));
    REQUIRE(setup.level.SaveSettled() && reopen());
    CHECK(renderer.begins == begins && GrassCollisionFollows(setup, 64));
    CHECK(!setup.HasMerge() && !setup.LevelDirty());

    // "Build Grass Maps"도 충돌까지 끝낸다.
    renderer.raised = 32;
    REQUIRE(scene.assets->Touch<Material>(GrassMaterialId));
    CHECK(setup.service.BuildGrassMaps(setup.GetWorld()).IsComplete());
    CHECK(GrassCollisionFollows(setup, 32) && !setup.HasMerge() && setup.LevelDirty());

    // 저장된 그림과 다른 충돌이 저장된 레벨이다.
    const TerrainInfo* info = setup.Subsystem().FindInfo(OpsTerrainGuid());
    REQUIRE(info != nullptr);
    const ObjectHandle component = info->FindComponent(IntVec2{});
    {
        auto unrecorded = setup.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        CHECK(setup.GetWorld().With<TerrainComponent>(
            component, [](TerrainComponent& value) noexcept -> Result<void> {
                TerrainStoredGrassMap stored = value.EditData()->grass;
                Array<int16> offsets(TerrainAllocator());
                Array<uint8> numbers(TerrainAllocator());
                Array<AssetId> materials(TerrainAllocator());
                CHECK(offsets.TryResize(OpsVertices) && numbers.TryResize(OpsVertices) &&
                      materials.TryPushBack(FixedId(GrassSurfaceId)));
                for (int16& offset : offsets) {
                    offset = 16;
                }

                auto changed = TerrainCollisionMap::TryCreate(OpsQuads, Move(offsets),
                                                              Move(numbers), Move(materials));
                if (!changed) {
                    return Result<void>::Failure(changed.Error());
                }

                stored.collision = Move(changed.Value());
                return value.StoreGrassMap(Move(stored),
                                           Array<TerrainNamedGrassType>(TerrainAllocator()));
            }));
        setup.History().MarkPackages(Span<const ObjectHandle>(&component, 1));
    }

    REQUIRE(setup.level.SaveSettled());
    CHECK(!GrassCollisionFollows(setup, 16) && !setup.LevelDirty());
    REQUIRE(reopen());
    CHECK(GrassCollisionFollows(setup, 16) && !setup.HasMerge() && setup.LevelDirty());
    setup.service.SetGrassRenderer(nullptr);
    CHECK(setup.EditorErrors() == 0 && setup.EditorWarnings() == 0);
}

// 머티리얼만 바뀐 레벨은 dirty가 아니다. 새 map은 저장할 때까지 낡은 것과 함께 세고,
// BuildGrassMaps가 레벨을 dirty로 만든다.
TEST(TerrainEditor_GrassServiceMarksUnsavedMaps) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FakeGrassRenderer renderer;
    GrassServiceScene scene(env);
    REQUIRE(scene.ready);
    ServiceTerrainScene& setup = scene.setup;
    REQUIRE(setup.SpawnTerrain(false));
    REQUIRE(scene.assets->UseMaterial(setup.GetWorld(), setup.spawned.owner, GrassMaterialId));
    setup.service.SetGrassRenderer(&renderer);
    REQUIRE(setup.level.SaveSettled());
    TerrainGrassBuilder* builder = setup.service.FindGrassBuilder(setup.GetWorld());
    REQUIRE(builder != nullptr);
    CHECK(builder->OutdatedCount() == 0 && !setup.LevelDirty());

    REQUIRE(scene.assets->Touch<Material>(GrassMaterialId));
    setup.services.Tick();
    REQUIRE(renderer.waiting.Size() == 1);
    CHECK(builder->OutdatedCount() == 1);
    renderer.CompleteAll();
    setup.services.Tick();
    CHECK(builder->PendingCount() == 0 && builder->OutdatedCount() == 1);
    CHECK(!setup.LevelDirty());
    const usize undo = setup.History().UndoCount();
    const TerrainGrassBuildSummary built = setup.service.BuildGrassMaps(setup.GetWorld());
    CHECK(built.built == 0 && built.unsaved == 1 && built.IsComplete());
    CHECK(setup.LevelDirty() && builder->OutdatedCount() == 0);
    CHECK(setup.History().UndoCount() == undo);
    REQUIRE(setup.level.SaveSettled());
    CHECK(builder->OutdatedCount() == 0 && !setup.LevelDirty());
    CHECK(setup.service.BuildGrassMaps(setup.GetWorld()).unsaved == 0 && !setup.LevelDirty());

    // 콘솔 명령은 낡지 않은 map도 다시 만든다.
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    REQUIRE(terrain::RegisterTerrainConsoleSettings(settings.Context()));
    REQUIRE(settings.Context().Sync() && settings.Context().CompleteStartup());
    const uint32 begins = renderer.begins;
    REQUIRE(settings.Context().ExecuteConsoleLine("terrain.grass.map.rebuild", nullptr));
    REQUIRE(settings.Context().Sync());
    setup.services.Tick();
    CHECK(renderer.begins == begins + 1);
    setup.service.SetGrassRenderer(nullptr);
    CHECK(setup.EditorErrors() == 0 && setup.EditorWarnings() == 0);
}

// grass를 내지 않는 머티리얼로 바꾸면 저장된 map을 지운다. 지운 것도 저장할 것이다.
TEST(TerrainEditor_GrassServiceMarksClearedMaps) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FakeGrassRenderer renderer;
    GrassServiceScene scene(env);
    REQUIRE(scene.ready);
    ServiceTerrainScene& setup = scene.setup;
    REQUIRE(setup.SpawnTerrain(false));
    REQUIRE(scene.assets->UseMaterial(setup.GetWorld(), setup.spawned.owner, GrassMaterialId));
    setup.service.SetGrassRenderer(&renderer);
    REQUIRE(setup.level.SaveSettled());
    REQUIRE(ReadGrass(setup.GetWorld(), setup.spawned.component).map);
    REQUIRE(scene.assets->UseMaterial(setup.GetWorld(), setup.spawned.owner, 0));
    REQUIRE(
        setup.GetWorld().With<TerrainProxy>(setup.spawned.owner, [](TerrainProxy& value) noexcept {
            return value.ResendRenderValues();
        }));
    REQUIRE(grass_build_support::DropRequests(setup.GetWorld()));
    const uint32 begins = renderer.begins;
    CHECK(!setup.LevelDirty());
    const TerrainGrassBuildSummary built = setup.service.BuildGrassMaps(setup.GetWorld());
    CHECK(built.unsaved == 1 && built.IsComplete() && setup.LevelDirty());
    CHECK(!ReadGrass(setup.GetWorld(), setup.spawned.component).map && renderer.begins == begins);
    setup.service.SetGrassRenderer(nullptr);
}

// 남은 map은 배경 작업으로 보인다. Tryout이 Tick을 멈추면 거두고, 다시 오면 잇는다.
TEST(TerrainEditor_GrassServiceSuspendsProgress) {
    SystemAllocator allocator;
    REQUIRE(ProgressHub::Get().Initialize(allocator, {}));
    ROCKS_ON_SCOPE_EXIT {
        ProgressHub::Get().Shutdown();
    };
    AssetEnv env;
    REQUIRE(env.Ready());
    FakeGrassRenderer renderer;
    GrassServiceScene scene(env);
    REQUIRE(scene.ready);
    ServiceTerrainScene& setup = scene.setup;
    REQUIRE(setup.SpawnTerrain(false));
    REQUIRE(scene.assets->UseMaterial(setup.GetWorld(), setup.spawned.owner, GrassMaterialId));
    REQUIRE(setup.level.SaveSettled());
    setup.service.SetGrassRenderer(&renderer);
    uint64 cursor = 0;
    const auto tasks = [&]() noexcept -> usize {
        ProgressSnapshot snapshot(allocator);
        CHECK(ProgressHub::Get().Snapshot(snapshot, cursor));
        return snapshot.tasks.Size();
    };
    CHECK(tasks() == 0);
    setup.services.Tick();
    CHECK(tasks() == 1);
    setup.services.Suspend();
    CHECK(tasks() == 0 && renderer.waiting.Size() == 1);
    setup.services.Tick();
    CHECK(tasks() == 1);
    renderer.CompleteAll();
    setup.services.Tick();
    CHECK(tasks() == 0 && ReadGrass(setup.GetWorld(), setup.spawned.component).map);
    setup.service.SetGrassRenderer(nullptr);
}

// 열린 grass 종류는 저장하지 않은 값을 준다. 열려 있지 않으면 저장된 에셋을 읽게 한다.
TEST(TerrainEditor_GrassTypesReadOpenAssets) {
    AssetEnv env;
    REQUIRE(env.Ready());
    GrassServiceScene scene(env);
    REQUIRE(scene.ready);
    EditorPackageSet& set = scene.setup.Packages();
    TerrainEditorGrassTypes types(scene.setup.services);
    constexpr float EditedCull = 1234.0f;
    REQUIRE(asset_test::WithBorrow<TerrainGrassType>(
        set.Registry(), editor_set_test::RepresentativeOf(set, GrassTypeId),
        [](TerrainGrassType& type) noexcept {
            type.varieties[0].endCullDistance.defaultValue = EditedCull;
            return true;
        }));
    uint32 calls = 0;
    float cull = 0.0f;
    const auto visit =
        TerrainGrassTypeSource::Visitor::CreateLambda([&](const TerrainGrassType& type) noexcept {
            ++calls;
            cull = type.varieties[0].endCullDistance.defaultValue;
        });
    auto open = types.Read(FixedId(GrassTypeId), visit);
    REQUIRE(open);
    CHECK(open.Value() && calls == 1 && cull == EditedCull);
    // 지형은 World의 프레임 안에서 읽는다. 그때의 접근 범위는 World의 것이다.
    cull = 0.0f;
    {
        ObjectAccessScope frame(scene.setup.GetWorld().Access());
        auto inside = types.Read(FixedId(GrassTypeId), visit);
        CHECK(inside && inside.Value() && cull == EditedCull);
    }

    calls = 1;
    auto missing = types.Read(FixedId(GrassMissingId), visit);
    REQUIRE(missing);
    CHECK(!missing.Value() && calls == 1);
    CHECK(!types.Read(FixedId(GrassMaterialId), visit) && calls == 1);
}

// 배경 작업은 남은 것이 있는 동안 하나다. 도중에 일이 늘면 총수도 는다.
TEST(TerrainEditor_GrassProgressFollowsRemaining) {
    SystemAllocator allocator;
    {
        TerrainGrassProgress off;
        off.Update(2);
        off.Update(0);
    }

    REQUIRE(ProgressHub::Get().Initialize(allocator, {}));
    ROCKS_ON_SCOPE_EXIT {
        ProgressHub::Get().Shutdown();
    };
    TerrainGrassProgress progress;
    struct Step {
        usize remaining;
        uint64 done;
        uint64 total;
    };

    const Step steps[] = {{3, 0, 3}, {1, 2, 3}, {2, 2, 4}, {2, 2, 4}, {1, 3, 4}};
    uint64 cursor = 0;
    ProgressTaskId id = NoProgressTask;
    for (const Step& step : steps) {
        progress.Update(step.remaining);
        ProgressSnapshot snapshot(allocator);
        REQUIRE(ProgressHub::Get().Snapshot(snapshot, cursor));
        REQUIRE(snapshot.tasks.Size() == 1);
        const ProgressTaskView& task = snapshot.tasks[0];
        CHECK(task.presentation == ProgressPresentation::Background && !task.cancellable);
        CHECK(task.shape == ProgressShape::Count);
        CHECK(task.done == step.done && task.total == step.total);
        CHECK(id == NoProgressTask || id == task.id);
        id = task.id;
    }

    progress.Update(0);
    ProgressSnapshot ended(allocator);
    REQUIRE(ProgressHub::Get().Snapshot(ended, cursor));
    CHECK(ended.tasks.IsEmpty());
}

} // namespace rocks::test::terrain_editor::grass_service_tests_file

#endif // ROCKS_WITH_EDITOR_DATA

// grass map과 같은 그림에서 충돌을 바꾸는 값을 만드는 시험이다(Docs/Design/Terrain 4.7.7절 —
// 에디터 데이터 빌드): 물리 머티리얼만 정하는 머티리얼, 높이를 굽는 지형, 충돌 예약, 그릴 것이 없는
// 머티리얼과 셰이더가 없는 머티리얼, 그리는 사이의 편집, 취소한 저장.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/ScopeExit.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/World/TerrainInfo.h>
#include <World/Physics/HeightfieldData.h>

#include "TerrainGrassBuildTestSupport.h"

namespace rocks::test::terrain_editor::grass_collision_tests_file {

using namespace grass_build_support;

namespace {

constexpr uint16 GrassRaised = 96;
constexpr uint16 GrassCollisionHeight = 40000;

ObjectHandle CollisionPair(GrassScene& scene, ObjectHandle component) noexcept {
    const TerrainInfo* info = scene.editor.scene.Subsystem().FindInfo(OpsTerrainGuid());
    const Optional<IntVec2> cell =
        info != nullptr ? info->ComponentKey(component) : Optional<IntVec2>();
    return cell.HasValue() ? info->FindCollisionComponent(*cell) : ObjectHandle{};
}

// component의 짝에 저장된 충돌 map으로 만든 것처럼 평평한 충돌 데이터를 넣는다.
bool GiveCollision(GrassScene& scene, ObjectHandle component) noexcept {
    TerrainCollisionData data(TerrainAllocator());
    data.collisionSizeQuads = OpsQuads;
    data.cachedLocalBox = Box<double>(Vec3d(0.0, 0.0, -1.0), Vec3d(OpsQuads, OpsQuads, 1.0));
    if (const auto stored = scene.Read(component).collision; stored) {
        data.mapHash = stored->Hash();
    }

    if (!data.heights.TryResize(OpsVertices) ||
        !data.cellMaterials.TryResize(data.ComplexCellCount()) ||
        !data.materials.TryPushBack(BodyMaterial{})) {
        return false;
    }

    for (uint16& height : data.heights) {
        height = HeightfieldZeroHeight;
    }

    auto set = scene.GetWorld().With<TerrainCollisionComponent>(
        CollisionPair(scene, component), [&](TerrainCollisionComponent& value) noexcept {
            return value.SetCollisionData(Move(data));
        });
    return set.IsOk();
}

bool GiveCollisions(GrassScene& scene) noexcept {
    return GiveCollision(scene, scene.Owner()) && GiveCollision(scene, scene.Region());
}

// 예약을 비우고, 충돌만 예약한 component 수를 준다. 다른 종류의 예약이 있으면 시험이 실패한다.
usize TakeCollisionRequests(GrassScene& scene) noexcept {
    TerrainMergeBatch batch;
    CHECK(scene.editor.scene.Subsystem().TakeMergeRequests(OpsTerrainGuid(), batch));
    CHECK(batch.full == TerrainMergeKind::None);
    for (const TerrainMergeRequest& request : batch.components) {
        CHECK(request.kind == TerrainMergeKind::Collision);
    }

    return batch.components.Size();
}

} // namespace

// grass가 없어도 물리 머티리얼을 정하는 머티리얼은 그린다. 충돌은 값이 바뀐 때만 다시 만들고,
// 머티리얼이 더는 정하지 않으면 지운 값으로 다시 만든다.
TEST(TerrainEditor_GrassCollisionFollowsPhysicalMaterials) {
    GrassScene scene;
    REQUIRE(scene.ready && scene.SetMaterial(GrassStone) && GiveCollisions(scene));
    const usize undo = scene.editor.History().UndoCount();
    scene.builder.Tick();
    REQUIRE(scene.renderer.waiting.Size() == 2);
    CHECK(scene.renderer.waiting[0].weightCount == 0);
    CHECK(scene.renderer.waiting[0].readsPhysicalMaterial);
    CHECK(!scene.builder.TakeCollisionRequested());
    scene.renderer.raised = GrassRaised;
    scene.renderer.CompleteAll();
    scene.builder.Tick();
    const StoredGrass stored = scene.Read(scene.Owner());
    REQUIRE(stored.map && stored.collision);
    CHECK(stored.map->IsEmpty());
    // 높이를 굽지 않는 지형이면 옮긴 높이를 버린다.
    CHECK(stored.collision->HeightOffsets().Size() == 0);
    REQUIRE(stored.collision->MaterialNumbers().Size() == OpsVertices);
    CHECK(stored.collision->MaterialNumbers()[5] == 1);
    REQUIRE(stored.collision->Materials().Size() == 2);
    CHECK(stored.collision->Materials()[0] == GrassStoneSurface);
    CHECK(scene.builder.TakeCollisionRequested() && !scene.builder.TakeCollisionRequested());
    CHECK(TakeCollisionRequests(scene) == 2);
    CHECK(scene.editor.History().UndoCount() == undo);

    // 다시 만들어도 값이 같으면 예약하지 않는다.
    REQUIRE(GiveCollisions(scene));
    scene.builder.RebuildAll();
    REQUIRE(scene.BuildAll());
    CHECK(!scene.builder.TakeCollisionRequested() && TakeCollisionRequests(scene) == 0);
    scene.renderer.surface = 2;
    scene.builder.RebuildAll();
    REQUIRE(scene.BuildAll());
    CHECK(scene.builder.TakeCollisionRequested() && TakeCollisionRequests(scene) == 2);

    REQUIRE(GiveCollisions(scene) && scene.SetMaterial(GrassBare));
    scene.builder.Tick();
    CHECK(!scene.Read(scene.Owner()).map && !scene.Read(scene.Owner()).collision);
    CHECK(scene.builder.TakeCollisionRequested() && TakeCollisionRequests(scene) == 2);
    CHECK(scene.editor.EditorErrors() == 0 && scene.editor.EditorWarnings() == 0);
}

// 높이를 굽는 지형은 머티리얼에 출력이 없어도 그린다. 속성을 켜고 끄면 다시 만들거나 지운다.
// 머티리얼이 없으면 엔진 기본 머티리얼이라 그리지 않는다.
TEST(TerrainEditor_GrassCollisionBakesHeights) {
    GrassScene scene;
    REQUIRE(scene.ready && scene.SetMaterial(GrassBare) && GiveCollisions(scene));
    scene.builder.Tick();
    REQUIRE(scene.renderer.begins == 0);
    REQUIRE(scene.SetBakesHeight(true));
    scene.renderer.raised = GrassRaised;
    scene.builder.Tick();
    REQUIRE(scene.renderer.waiting.Size() == 2);
    CHECK(scene.renderer.waiting[0].weightCount == 0);
    CHECK(!scene.renderer.waiting[0].readsPhysicalMaterial);
    scene.renderer.CompleteAll();
    scene.builder.Tick();
    const StoredGrass stored = scene.Read(scene.Owner());
    REQUIRE(stored.map && stored.collision);
    CHECK(stored.map->IsEmpty() && stored.collision->MaterialNumbers().Size() == 0);
    REQUIRE(stored.collision->HeightOffsets().Size() == OpsVertices);
    CHECK(stored.collision->HeightOffsets()[0] == GrassRaised);
    CHECK(stored.collision->HeightOffsets()[OpsVertices - 1] == GrassRaised);
    CHECK(stored.key == CurrentKey(scene.GetWorld(), scene.Owner(), scene.table.bare.hash, true));
    CHECK(TakeCollisionRequests(scene) == 2 && scene.builder.TakeCollisionRequested());
    REQUIRE(GiveCollisions(scene));

    // 깎은 뒤 다시 그려도 옮긴 만큼이 같으면 충돌을 다시 예약하지 않는다. 병합이 이미 만들었다.
    REQUIRE(SetMergedHeight(scene.GetWorld(), scene.Owner(), GrassCollisionHeight));
    scene.builder.Tick();
    REQUIRE(scene.renderer.waiting.Size() == 1);
    scene.renderer.CompleteAll();
    scene.builder.Tick();
    CHECK(scene.Read(scene.Owner()).collision->Hash() == stored.collision->Hash());
    CHECK(!scene.builder.TakeCollisionRequested() && TakeCollisionRequests(scene) == 0);

    REQUIRE(scene.SetBakesHeight(false));
    scene.builder.Tick();
    CHECK(!scene.Read(scene.Owner()).map && !scene.Read(scene.Owner()).collision);
    CHECK(scene.builder.TakeCollisionRequested() && TakeCollisionRequests(scene) == 2);

    const uint32 begins = scene.renderer.begins;
    REQUIRE(scene.SetBakesHeight(true) && scene.SetMaterial(AssetId{}));
    scene.builder.Tick();
    CHECK(scene.renderer.begins == begins && scene.builder.PendingCount() == 0);
    CHECK(scene.editor.EditorErrors() == 0 && scene.editor.EditorWarnings() == 0);
}

// 옮기지 않는 머티리얼에는 이 pass의 셰이더가 없다. 높이만 청했으면 옮긴 것이 없다는 결과로 저장해
// 다시 묻지 않는다. 다른 것을 청했거나 셰이더가 있어야 하는데 없으면 실패다.
TEST(TerrainEditor_GrassCollisionWithoutShaders) {
    GrassScene scene;
    REQUIRE(scene.ready && scene.SetMaterial(GrassBare) && scene.SetBakesHeight(true) &&
            GiveCollisions(scene));
    scene.builder.Tick();
    REQUIRE(scene.renderer.waiting.Size() == 2);
    scene.renderer.CompleteAll(ErrorCode::Unsupported);
    scene.builder.Tick();
    scene.builder.Tick();
    CHECK(scene.renderer.begins == 2 && scene.builder.PendingCount() == 0);
    const StoredGrass stored = scene.Read(scene.Owner());
    CHECK(stored.map && stored.map->IsEmpty() && !stored.collision);
    CHECK(!scene.builder.TakeCollisionRequested() && TakeCollisionRequests(scene) == 0);
    CHECK(scene.editor.EditorErrors() == 0);

    scene.builder.RebuildAll();
    scene.builder.Tick();
    REQUIRE(scene.renderer.waiting.Size() == 2);
    scene.renderer.CompleteAll(ErrorCode::DependencyFailed);
    scene.builder.Tick();
    CHECK(scene.editor.EditorErrors() == 2);

    REQUIRE(scene.SetMaterial(GrassStone));
    scene.builder.Tick();
    REQUIRE(scene.renderer.waiting.Size() == 2);
    scene.renderer.CompleteAll(ErrorCode::Unsupported);
    scene.builder.Tick();
    CHECK(scene.editor.EditorErrors() == 4 && !scene.Read(scene.Owner()).collision);
}

// 그리는 사이에 높이가 바뀌면 그 그림에서 뺀 차이를 저장하지 않고 다시 그린다.
TEST(TerrainEditor_GrassCollisionDropsHeightsOfOldEdits) {
    GrassScene scene;
    REQUIRE(scene.ready && scene.SetMaterial(GrassBare) && scene.SetBakesHeight(true));
    scene.renderer.raised = GrassRaised;
    scene.builder.Tick();
    REQUIRE(scene.renderer.waiting.Size() == 2);
    REQUIRE(SetMergedHeight(scene.GetWorld(), scene.Owner(), GrassCollisionHeight));
    scene.renderer.CompleteAll();
    scene.builder.Tick();
    CHECK(!scene.Read(scene.Owner()).map && scene.Read(scene.Region()).collision);
    // 바뀐 높이로 다시 청한다.
    for (uint32 step = 0; step < 2 && scene.builder.PendingCount() != 0; ++step) {
        scene.builder.Tick();
        scene.renderer.CompleteAll();
        scene.builder.Tick();
    }

    const StoredGrass stored = scene.Read(scene.Owner());
    REQUIRE(stored.collision);
    CHECK(stored.collision->HeightOffsets()[0] == GrassRaised);
    CHECK(scene.editor.EditorErrors() == 0);
}

// 충돌 예약만 남은 지형은 그릴 것을 미루지 않는다. 충돌은 그림의 입력이 아니다.
TEST(TerrainEditor_GrassCollisionRequestsDoNotBlock) {
    GrassScene scene;
    REQUIRE(scene.ready && scene.SetMaterial(GrassStone));
    TerrainWorldSubsystem& subsystem = scene.editor.scene.Subsystem();
    REQUIRE(subsystem.RequestMerge(OpsTerrainGuid(), scene.Owner(), TerrainMergeKind::Collision));
    CHECK(subsystem.HasMergeRequests(OpsTerrainGuid()));
    CHECK(subsystem.HasMergeRequests(OpsTerrainGuid(), TerrainMergeKind::Collision));
    constexpr TerrainMergeKind Merged = TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap;
    CHECK(!subsystem.HasMergeRequests(OpsTerrainGuid(), Merged));
    scene.builder.Tick();
    CHECK(scene.renderer.waiting.Size() == 2);

    REQUIRE(subsystem.RequestFullMerge(OpsTerrainGuid(), TerrainMergeKind::Weightmap));
    CHECK(subsystem.HasMergeRequests(OpsTerrainGuid(), Merged));
    scene.renderer.CompleteAll();
    scene.builder.RebuildAll();
    const uint32 begins = scene.renderer.begins;
    scene.builder.Tick();
    CHECK(scene.renderer.begins == begins);
}

// 저장 직전에 취소해도 그때까지 저장한 그림의 충돌은 예약한다.
TEST(TerrainEditor_GrassCollisionKeepsWhatWasBuiltBeforeCancel) {
    SystemAllocator allocator;
    REQUIRE(ProgressHub::Get().Initialize(allocator, {}));
    ROCKS_ON_SCOPE_EXIT {
        ProgressHub::Get().Shutdown();
    };
    GrassScene scene;
    REQUIRE(scene.ready && scene.SetMaterial(GrassStone) && GiveCollisions(scene));
    scene.builder.SetMaxRendering(1);
    scene.builder.Tick();
    REQUIRE(scene.renderer.waiting.Size() == 1);
    scene.renderer.CompleteAll();
    scene.renderer.isCancelling = true;
    const TerrainGrassBuildSummary summary = scene.builder.Finish();
    CHECK(summary.isCancelled && summary.built == 1);
    CHECK(scene.builder.TakeCollisionRequested() && TakeCollisionRequests(scene) == 1);
    CHECK(scene.editor.EditorErrors() == 0);
}

} // namespace rocks::test::terrain_editor::grass_collision_tests_file

#endif // ROCKS_WITH_EDITOR_DATA

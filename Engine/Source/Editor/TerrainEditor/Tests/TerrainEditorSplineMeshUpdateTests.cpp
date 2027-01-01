// 편집 World의 spline 메시 갱신 시험이다(Docs/Design/Terrain 8.13.6절, 8.13.9절): 열린
// Transaction과 끌기 밖에서만 돌기, undo와 redo, 지형의 삭제와 되살리기, 읽는 중인 메시와 저장,
// 문제의 로그, 주인의 값을 살피기, 저장하고 다시 열기, 편집 World 서비스의 연결.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/ActorDuplicate.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>
#include <Terrain/Splines/TerrainSplineMeshesActor.generated.h>
#include <Terrain/Splines/TerrainSplineMeshesActor.h>
#include <Terrain/Splines/TerrainSplineNetwork.h>
#include <Terrain/Splines/TerrainSplinesComponent.generated.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainEditor/TerrainEditorSplineMeshUpdate.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>

#include "../../../Developer/TerrainTools/Tests/TerrainSplineUpdateTestSupport.h"
#include "../../../Developer/TerrainTools/Tests/TerrainTestSplineMeshBoxes.h"
#include "../../EditorBackend/Tests/PlacedPrefabTestSupport.h"
#include "TerrainEditorServiceTestSupport.h"

namespace rocks::test::terrain_editor::spline_mesh_update_tests_file {

using namespace service_support;
using namespace rocks::test::terrain_spline;
using editor::TransactionHistory;
using editor::TransactionScope;

namespace {

constexpr double MeshRow = 30.0;
// 길이 40의 길에 길이 10인 메시가 놓이는 수다.
constexpr usize MeshCount = 4;
constexpr usize MeshShortCount = 2;

Vec3d MeshAt(double x) noexcept {
    return Vec3d(x, MeshRow, 0.0);
}

// world의 만든 메시 수다.
usize MeshPlacedCount(World& world) noexcept {
    usize count = 0;
    for (const ObjectHandle actor :
         world.GetSubsystem<TerrainWorldSubsystem>()->SplineMeshActors()) {
        CHECK(world.With<TerrainSplineMeshesActor>(
            actor,
            [&](TerrainSplineMeshesActor& value) noexcept { count += value.meshes.Size(); }));
    }

    return count;
}

// 만든 메시를 담은 하나뿐인 Actor다. 없거나 여럿이면 null이다.
ObjectHandle MeshHolder(World& world) noexcept {
    const Span<const ObjectHandle> actors =
        world.GetSubsystem<TerrainWorldSubsystem>()->SplineMeshActors();
    return actors.Size() == 1 ? actors[0] : ObjectHandle{};
}

Guid MeshHolderGuid(World& world) noexcept {
    Guid guid;
    CHECK(world.With<Actor>(MeshHolder(world),
                            [&](Actor& value) noexcept { guid = value.GetEntityGuid(); }));
    return guid;
}

// 병합 처리기와 메시 갱신을 달고 메시가 있는 길 하나를 놓은 장면이다.
struct MeshEditScene {
    explicit MeshEditScene(bool withRegion = false) noexcept
        : editor(OpsLayerCount, false, withRegion),
          merge(editor.GetWorld(), editor.History(), paint, TerrainTestCollision(), modulation,
                TerrainTestSplineMeshes()),
          meshes(editor.GetWorld(), editor.History(), boxes) {
        boxes.Set(UpdateRoad, Vec3d::Zero(), UpdateRoadExtent);
        if (!editor.ready || !merge.Attach()) {
            return;
        }

        {
            auto unrecorded = editor.History().BeginUnrecorded();
            if (!unrecorded) {
                return;
            }

            if (withRegion &&
                !GetWorld().With<Terrain>(editor.scene.owner, [](Terrain& terrain) noexcept {
                    terrain.gridSizeInComponents = 1;
                })) {
                return;
            }

            spline = AddUpdateSpline(GetWorld(), editor.scene.owner, MeshAt(10.0), MeshAt(50.0));
            if (!spline.IsReady() || !AddUpdateRoad(GetWorld(), spline)) {
                return;
            }
        }

        Tick();
        ready = Count() == MeshCount && !IsRequested();
    }

    World& GetWorld() noexcept {
        return editor.GetWorld();
    }

    void Tick() noexcept {
        merge.Tick();
        meshes.Tick();
    }

    bool IsRequested() noexcept {
        return editor.scene.Subsystem().SplineMeshRequest(OpsTerrainGuid()) != 0;
    }

    usize Count() noexcept {
        return MeshPlacedCount(GetWorld());
    }

    template <class T>
    bool SetDouble(ObjectHandle object, StringView path, double value) noexcept {
        World& world = GetWorld();
        PropertyPathBuffer parsed;
        {
            auto lease = world.Objects().Types().Acquire(ObjectTypeIdOf<T>());
            if (!lease || !ParsePropertyPath(lease.Value(), path, parsed)) {
                return false;
            }
        }

        FieldValue field(editor.allocator);
        field.kind = ValueKind::Float64;
        field.float64 = value;
        const ObjectHandle objects[] = {object};
        auto edited = EditField(world.Objects(), world.Access(), objects, parsed.View(), field,
                                EditChangeKind::Committed, EditOrigin::Tool);
        return edited && edited.Value().written == 1;
    }

    // 길의 끝을 x로 옮긴다.
    bool MoveEnd(double x) noexcept {
        return SetDouble<TerrainSplinePoint>(spline.end, "location.x", x);
    }

    // 기록하지 않고 길의 끝을 옮긴다.
    bool MoveEndUnrecorded(double x) noexcept {
        auto unrecorded = editor.History().BeginUnrecorded();
        return unrecorded && MoveEnd(x);
    }

    EditorScene editor;
    OpsPaintTable paint;
    UpdateModulation modulation;
    FakeSplineMeshBoxes boxes;
    TerrainEditorMerge merge;
    TerrainEditorSplineMeshUpdate meshes;
    UpdateSpline spline;
    bool ready = false;
};

} // namespace

// 열린 Transaction 안에서는 돌지 않고, 끝난 다음 Tick이 맞춘다. 메시는 기록하지 않으므로 undo는
// 점의 편집 하나고, 되돌린 다음 Tick이 메시를 다시 맞춘다.
TEST(TerrainEditor_SplineMeshesFollowUndo) {
    MeshEditScene scene;
    REQUIRE(scene.ready);
    TransactionHistory& history = scene.editor.History();
    const Guid guid = MeshHolderGuid(scene.GetWorld());
    {
        TransactionScope scope(history, "Move Point");
        REQUIRE(scene.MoveEnd(30.0));
        scene.Tick();
        CHECK(scene.IsRequested() && scene.Count() == MeshCount);
    }

    CHECK(scene.IsRequested() && scene.Count() == MeshCount);
    scene.Tick();
    CHECK(!scene.IsRequested() && scene.Count() < MeshCount);
    const usize fewer = scene.Count();
    CHECK(history.UndoCount() == 1);
    REQUIRE(history.Undo());
    scene.Tick();
    CHECK(scene.Count() == MeshCount && history.RedoCount() == 1);
    REQUIRE(history.Redo());
    scene.Tick();
    CHECK(scene.Count() == fewer && MeshHolderGuid(scene.GetWorld()) == guid);

    // 할 일이 없는 Tick은 메시를 묻지도 않는다.
    const usize finds = scene.boxes.finds;
    scene.Tick();
    scene.Tick();
    CHECK(scene.boxes.finds == finds);
    CHECK(scene.editor.BackendWarnings() == 0);
    CHECK(scene.editor.EditorWarnings() == 0 && scene.editor.EditorErrors() == 0);
}

// 지형을 지우면 메시도 다음 Tick에 없어지고, 되돌리면 같은 GUID의 Actor로 돌아온다.
TEST(TerrainEditor_SplineMeshesFollowTerrain) {
    MeshEditScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TransactionHistory& history = scene.editor.History();
    const Guid guid = MeshHolderGuid(world);
    {
        TransactionScope scope(history, "Delete Terrain");
        const ObjectHandle doomed[] = {scene.editor.scene.owner};
        REQUIRE(editor::DestroyActorsRecorded(history, world, doomed));
    }

    REQUIRE(world.Settle());
    scene.Tick();
    REQUIRE(world.Settle());
    CHECK(scene.Count() == 0 && MeshHolder(world).IsNull());
    CHECK(history.UndoCount() == 1);
    REQUIRE(history.Undo());
    scene.Tick();
    CHECK(scene.Count() == MeshCount && MeshHolderGuid(world) == guid);
    REQUIRE(history.Redo());
    REQUIRE(world.Settle());
    scene.Tick();
    REQUIRE(world.Settle());
    CHECK(MeshHolder(world).IsNull());
    CHECK(scene.editor.EditorWarnings() == 0 && scene.editor.EditorErrors() == 0);
}

// 지형을 복제하면 다음 Tick이 사본의 메시를 따로 만든다. 만든 메시의 Actor는 복제하지 않는다.
// undo가 없애고 redo가 같은 GUID로 다시 만든다.
TEST(TerrainEditor_SplineMeshesFollowDuplicate) {
    MeshEditScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TransactionHistory& history = scene.editor.History();
    const TerrainWorldSubsystem& subsystem = scene.editor.scene.Subsystem();
    const ObjectHandle holder = MeshHolder(world);
    const ObjectHandle sources[] = {scene.editor.scene.owner};
    ObjectHandle copies[1];
    {
        TransactionScope scope(history, "Duplicate Terrain");
        REQUIRE(editor::DuplicateActorsRecorded(history, world, sources,
                                                {.offset = Vec3d(0.0, 100000.0, 0.0)}, copies));
    }

    // 사본의 점과 segment는 값이 같은 다른 객체다.
    TerrainSplineNetwork networks[2];
    const ObjectHandle splines[] = {TerrainSplinesComponent::Find(world, sources[0]),
                                    TerrainSplinesComponent::Find(world, copies[0])};
    CHECK(!splines[1].IsNull() && !(splines[0] == splines[1]));
    for (usize index = 0; index < 2; ++index) {
        CHECK(world.With<TerrainSplinesComponent>(splines[index],
                                                  [&](TerrainSplinesComponent& value) noexcept {
                                                      return value.CopyNetwork(networks[index]);
                                                  }));
    }

    CHECK(networks[1].points.Size() == 2 && networks[1].segments.Size() == 1);
    CHECK(networks[0].IsSame(networks[1]));

    CHECK(MeshHolder(world) == holder && scene.Count() == MeshCount);
    scene.Tick();
    CHECK(scene.Count() == MeshCount * 2 && subsystem.SplineMeshActors().Size() == 2);
    // 사본을 만든 메시의 Actor다. 없으면 null GUID다.
    const auto copyHolderGuid = [&]() noexcept {
        Guid guid;
        for (const ObjectHandle actor : subsystem.SplineMeshActors()) {
            if (!(actor == holder)) {
                CHECK(world.With<Actor>(
                    actor, [&](Actor& value) noexcept { guid = value.GetEntityGuid(); }));
            }
        }

        return guid;
    };
    const Guid guid = copyHolderGuid();
    CHECK(!(guid == Guid{}));

    REQUIRE(history.Undo());
    REQUIRE(world.Settle());
    scene.Tick();
    REQUIRE(world.Settle());
    CHECK(MeshHolder(world) == holder && scene.Count() == MeshCount);
    REQUIRE(history.Redo());
    scene.Tick();
    CHECK(scene.Count() == MeshCount * 2 && copyHolderGuid() == guid);
    CHECK(history.UndoCount() == 1);
    CHECK(scene.editor.EditorWarnings() == 0 && scene.editor.EditorErrors() == 0);
}

// 읽는 중인 메시는 다 읽은 다음 Tick이 놓는다. 저장은 기다리고, 자동 저장의 사본은 기다리지 않고
// 알린다.
TEST(TerrainEditor_SplineMeshesWaitForAssets) {
    MeshEditScene scene;
    REQUIRE(scene.ready);
    const Guid guid = OpsTerrainGuid();
    scene.boxes.Set(UpdateRoad, Vec3d::Zero(), UpdateRoadExtent, ErrorCode::NotReady);
    REQUIRE(scene.MoveEndUnrecorded(30.0));
    scene.Tick();
    CHECK(scene.IsRequested() && scene.meshes.IsWaiting(guid) && !scene.meshes.HasFailed(guid));
    CHECK(scene.Count() == MeshCount && scene.meshes.Issues(guid).IsEmpty());
    // 다 읽기 전에는 다시 묻지 않는다.
    const usize finds = scene.boxes.finds;
    scene.Tick();
    CHECK(scene.boxes.finds == finds);

    scene.meshes.ProcessBeforeSave(false);
    CHECK(scene.IsRequested() && scene.Count() == MeshCount && scene.boxes.blockings == 0);
    CHECK(scene.editor.EditorWarnings() == 1);
    scene.meshes.ProcessBeforeSave(true);
    CHECK(!scene.IsRequested() && !scene.meshes.IsWaiting(guid));
    CHECK(scene.Count() < MeshCount && scene.boxes.blockings == 1 && !scene.boxes.isBlocking);
    CHECK(scene.editor.EditorWarnings() == 1);

    REQUIRE(scene.MoveEndUnrecorded(50.0));
    scene.Tick();
    CHECK(scene.meshes.IsWaiting(guid) && scene.Count() < MeshCount);
    scene.boxes.Set(UpdateRoad, Vec3d::Zero(), UpdateRoadExtent);
    ++scene.boxes.readySerial;
    scene.Tick();
    CHECK(!scene.IsRequested() && !scene.meshes.IsWaiting(guid) && scene.Count() == MeshCount);
    CHECK(scene.editor.EditorErrors() == 0);
}

// 저장 전의 갱신이 메시를 없애도 World를 정리해 두므로 바로 저장할 수 있다.
TEST(TerrainEditor_SplineMeshesSettleBeforeSave) {
    MeshEditScene scene;
    REQUIRE(scene.ready && scene.GetWorld().Settle());
    REQUIRE(scene.MoveEndUnrecorded(30.0));
    scene.meshes.ProcessBeforeSave(true);
    CHECK(scene.Count() < MeshCount && scene.GetWorld().IsSettled());
    const ObjectHandle doomed[] = {scene.editor.scene.owner};
    {
        TransactionScope scope(scene.editor.History(), "Delete Terrain");
        REQUIRE(editor::DestroyActorsRecorded(scene.editor.History(), scene.GetWorld(), doomed));
    }

    REQUIRE(scene.GetWorld().Settle());
    scene.meshes.ProcessBeforeSave(true);
    CHECK(MeshHolder(scene.GetWorld()).IsNull() && scene.GetWorld().IsSettled());
    CHECK(scene.editor.EditorWarnings() == 0 && scene.editor.EditorErrors() == 0);
}

// 읽지 못한 메시는 한 번만 알리고 옛것을 남긴다. 그 패키지가 바뀌거나 저장할 때 다시 읽는다.
TEST(TerrainEditor_SplineMeshesReportIssues) {
    MeshEditScene scene;
    REQUIRE(scene.ready);
    const Guid guid = OpsTerrainGuid();
    scene.boxes.Set(UpdateRoad, Vec3d::Zero(), UpdateRoadExtent, ErrorCode::IoError);
    for (const double end : {30.0, 40.0}) {
        REQUIRE(scene.MoveEndUnrecorded(end));
        scene.Tick();
        CHECK(!scene.IsRequested() && scene.Count() == MeshCount);
        REQUIRE(scene.meshes.Issues(guid).Size() == 1);
        CHECK(scene.meshes.Issues(guid)[0].kind == TerrainSplineMeshIssueKind::UnreadableMesh);
        CHECK(!scene.meshes.HasFailed(guid) && scene.editor.EditorErrors() == 1);
    }

    const AssetId others[] = {OpsGrass};
    scene.meshes.PackagesChanged(others);
    CHECK(!scene.IsRequested());
    // 자동 저장은 다시 읽지 않는다.
    scene.meshes.ProcessBeforeSave(false);
    CHECK(scene.boxes.retries == 0 && scene.meshes.Issues(guid).Size() == 1);
    scene.meshes.ProcessBeforeSave(true);
    CHECK(scene.boxes.retries == 1 && scene.meshes.Issues(guid).Size() == 1);
    CHECK(scene.editor.EditorErrors() == 1 && scene.editor.EditorWarnings() == 0);

    scene.boxes.Set(UpdateRoad, Vec3d::Zero(), UpdateRoadExtent);
    const AssetId road[] = {UpdateRoad};
    scene.meshes.PackagesChanged(road);
    CHECK(scene.IsRequested());
    scene.Tick();
    CHECK(!scene.IsRequested() && scene.meshes.Issues(guid).IsEmpty());
    CHECK(scene.Count() < MeshCount);
}

// 지형의 자리와 region의 스트리밍 값은 아무도 요청하지 않아도 따라간다.
TEST(TerrainEditor_SplineMeshesWatchTerrain) {
    MeshEditScene scene(true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle holder = MeshHolder(world);
    REQUIRE(!holder.IsNull());
    const auto isSpatial = [&]() noexcept {
        bool isOn = false;
        CHECK(world.With<Actor>(holder,
                                [&](Actor& value) noexcept { isOn = value.IsSpatiallyLoaded(); }));
        return isOn;
    };
    CHECK(isSpatial());
    {
        auto unrecorded = scene.editor.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        REQUIRE(world.With<Terrain>(scene.editor.scene.owner, [](Terrain& terrain) noexcept {
            terrain.newRegionsSpatiallyLoaded = false;
        }));
    }

    scene.Tick();
    CHECK(MeshHolder(world) == holder && !isSpatial() && !scene.IsRequested());

    // 만든 첫 메시의 높이다.
    const auto height = [&]() noexcept {
        double z = 0.0;
        ObjectHandle mesh;
        CHECK(world.With<TerrainSplineMeshesActor>(
            holder, [&](TerrainSplineMeshesActor& value) noexcept {
                mesh = value.meshes.IsEmpty() ? ObjectHandle{} : value.meshes[0].component.Handle();
            }));
        CHECK(world.With<SceneComponent>(mesh, [&](SceneComponent& component) noexcept {
            z = component.WorldMatrix().TransformPoint(Vec3d::Zero()).z;
        }));
        return z;
    };
    const double before = height();
    constexpr double Raise = 25.0;
    {
        auto unrecorded = scene.editor.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        ObjectHandle root;
        REQUIRE(world.With<Actor>(scene.editor.scene.owner,
                                  [&](Actor& owner) noexcept { root = owner.RootComponent(); }));
        REQUIRE(world.With<SceneComponent>(root, [](SceneComponent& component) noexcept {
            Transform moved = component.RelativeTransform();
            moved.translation.z += Raise;
            return component.SetRelativeTransform(moved);
        }));
    }

    scene.Tick();
    CHECK(math::Abs(height() - before - Raise) < 1.0e-6 && scene.Count() == MeshCount);
    CHECK(scene.editor.EditorWarnings() == 0 && scene.editor.EditorErrors() == 0);
}

// 레벨에 놓은 prefab의 지형은 맞추지 않고, 저장도 낡은 메시라고 알리지 않는다. prefab에서 벗어나면
// 다음 Tick이 맞춘다.
TEST(TerrainEditor_SplineMeshesSkipPlacedPrefab) {
    MeshEditScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    placed_prefab_test::PlacedPrefabMark mark(world);
    REQUIRE(mark.Place(scene.editor.scene.owner));
    REQUIRE(scene.MoveEndUnrecorded(30.0));
    CHECK(scene.IsRequested());
    scene.Tick();
    CHECK(scene.Count() == MeshCount && !scene.IsRequested());
    scene.editor.scene.Subsystem().RequestAllSplineMeshUpdates();
    scene.meshes.ProcessBeforeSave(true);
    CHECK(scene.Count() == MeshCount && !scene.IsRequested());
    CHECK(scene.editor.EditorWarnings() == 0 && scene.editor.EditorErrors() == 0);

    REQUIRE(mark.Release(scene.editor.scene.owner));
    scene.Tick();
    CHECK(scene.Count() < MeshCount && !scene.IsRequested());
    CHECK(scene.editor.EditorWarnings() == 0 && scene.editor.EditorErrors() == 0);
}

// 저장하고 다시 열면 만든 메시가 그대로고, 열면서 다시 맞춰도 레벨이 바뀌지 않는다. 닫힌 동안 바뀐
// 메시는 열면서 따라잡는다.
TEST(TerrainEditor_SplineMeshesReopen) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceTerrainScene setup(env);
    REQUIRE(setup.Start(env, false) && setup.OpenLevel());
    FakeSplineMeshBoxes boxes;
    boxes.Set(UpdateRoad, Vec3d::Zero(), UpdateRoadExtent);
    {
        auto unrecorded = setup.History().BeginUnrecorded();
        REQUIRE(unrecorded && setup.SpawnTerrain(false));
        const UpdateSpline spline =
            AddUpdateSpline(setup.GetWorld(), setup.spawned.owner, MeshAt(10.0), MeshAt(50.0));
        REQUIRE(spline.IsReady() && AddUpdateRoad(setup.GetWorld(), spline));
    }

    Guid guid;
    REQUIRE(setup.level.SaveSettled() && !setup.LevelDirty());
    {
        TerrainEditorSplineMeshUpdate meshes(setup.GetWorld(), setup.History(), boxes);
        meshes.Tick();
        CHECK(MeshPlacedCount(setup.GetWorld()) == MeshCount && setup.LevelDirty());
        guid = MeshHolderGuid(setup.GetWorld());
        const uint64 revision = setup.Revision();
        meshes.Tick();
        CHECK(setup.Revision() == revision);
        REQUIRE(setup.level.SaveSettled());
    }

    REQUIRE(setup.level.levels->Close() && setup.OpenLevel());
    CHECK(MeshPlacedCount(setup.GetWorld()) == MeshCount);
    {
        TerrainEditorSplineMeshUpdate meshes(setup.GetWorld(), setup.History(), boxes);
        meshes.Tick();
        CHECK(MeshPlacedCount(setup.GetWorld()) == MeshCount && !setup.LevelDirty());
        CHECK(MeshHolderGuid(setup.GetWorld()) == guid);
        CHECK(meshes.Issues(OpsTerrainGuid()).IsEmpty());
    }

    // 두 배 긴 메시다.
    REQUIRE(setup.level.levels->Close() && setup.OpenLevel());
    boxes.Set(UpdateRoad, Vec3d::Zero(),
              Vec3d(UpdateRoadExtent.x * 2.0, UpdateRoadExtent.y, UpdateRoadExtent.z));
    TerrainEditorSplineMeshUpdate meshes(setup.GetWorld(), setup.History(), boxes);
    meshes.Tick();
    CHECK(MeshPlacedCount(setup.GetWorld()) == MeshShortCount && setup.LevelDirty());
    CHECK(MeshHolderGuid(setup.GetWorld()) == guid);
    CHECK(setup.EditorWarnings() == 0 && setup.EditorErrors() == 0);
}

// 편집 World 서비스가 Tick, 저장, 패키지 알림을 넘긴다. 이 장면의 World에는 에셋을 읽는 곳이 없어
// 메시는 늘 읽지 못한다.
TEST(TerrainEditor_SplineMeshesServiceHookup) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceTerrainScene setup(env);
    REQUIRE(setup.Start(env, false) && setup.Register() && setup.OpenLevel());
    World& world = setup.GetWorld();
    TerrainEditorSplineMeshUpdate* meshes = setup.service.FindSplineMeshUpdate(world);
    REQUIRE(meshes != nullptr);
    {
        auto unrecorded = setup.History().BeginUnrecorded();
        REQUIRE(unrecorded && setup.SpawnTerrain(false));
        const UpdateSpline spline =
            AddUpdateSpline(world, setup.spawned.owner, MeshAt(10.0), MeshAt(50.0));
        REQUIRE(spline.IsReady() && AddUpdateRoad(world, spline));
    }

    setup.services.Tick();
    REQUIRE(meshes->Issues(OpsTerrainGuid()).Size() == 1);
    CHECK(meshes->Issues(OpsTerrainGuid())[0].error == ErrorCode::DependencyFailed);
    CHECK(setup.Subsystem().SplineMeshRequest(OpsTerrainGuid()) == 0);
    CHECK(setup.EditorErrors() == 1 && MeshPlacedCount(world) == 0);

    const AssetId road[] = {UpdateRoad};
    setup.services.NotifyPackagesChanged(road);
    CHECK(setup.Subsystem().SplineMeshRequest(OpsTerrainGuid()) != 0);
    REQUIRE(setup.level.SaveSettled());
    CHECK(setup.Subsystem().SplineMeshRequest(OpsTerrainGuid()) == 0);
    CHECK(setup.EditorErrors() == 1);
    REQUIRE(setup.level.levels->Close());
    CHECK(setup.service.Count() == 0);
}

} // namespace rocks::test::terrain_editor::spline_mesh_update_tests_file

#endif // ROCKS_WITH_EDITOR_DATA

// 만든 spline 메시를 지금 spline에 맞추는 시험이다(Docs/Design/Terrain 8.13.6절, 8.13.9절): 만들기,
// 값만 고치기, 줄이기, 점의 메시, region의 칸, 읽지 못한 메시, 주인이 없어진 것, 주인의 값, 도중의
// 실패.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Object/NativeClass.h>
#include <Terrain/Splines/TerrainSplineMeshesActor.generated.h>
#include <Terrain/Splines/TerrainSplineMeshesActor.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Spline/TerrainSplineMeshOutcome.h>
#include <TerrainTools/Spline/TerrainSplineMeshUpdate.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

#include "TerrainSplineUpdateTestSupport.h"
#include "TerrainTestSplineMeshBoxes.h"

namespace rocks::test::terrain_spline_mesh_update_tests_file {

using namespace rocks::test::terrain_edit_layer_ops;
using namespace rocks::test::terrain_spline;

namespace {

constexpr AssetId UpdateCrossing{Guid{0x63726f7373696e67ull, 12}};
constexpr double UpdateRow = 30.0;
constexpr double UpdateNear = 1.0e-6;

Vec3d UpdateAt(double x) noexcept {
    return Vec3d(x, UpdateRow, 0.0);
}

// 고른 함수를 한 번 실패하는 sink다.
class UpdateFailingSink final : public TerrainChangeSink {
public:
    Result<void> RecordChange(const TerrainChangeRecord& change) noexcept override {
        (void)change;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> RecordLayerEntry(const TerrainLayerEntryRecord& entry) noexcept override {
        (void)entry;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> SpawnActors(World& world, Span<const TerrainActorSpawn> spawns,
                             Span<ObjectHandle> spawned) noexcept override {
        return Take(failsSpawn) ? Result<void>::Failure(ErrorCode::OutOfMemory)
                                : TerrainChangeSink::SpawnActors(world, spawns, spawned);
    }

    Result<void> AddComponents(World& world, Span<const TerrainComponentAdd> adds,
                               Span<ObjectHandle> added) noexcept override {
        return Take(failsAdd) ? Result<void>::Failure(ErrorCode::OutOfMemory)
                              : TerrainChangeSink::AddComponents(world, adds, added);
    }

    Result<void> DestroyComponents(World& world,
                                   Span<const ObjectHandle> components) noexcept override {
        return Take(failsDestroy) ? Result<void>::Failure(ErrorCode::OutOfMemory)
                                  : TerrainChangeSink::DestroyComponents(world, components);
    }

    bool failsSpawn = false;
    bool failsAdd = false;
    bool failsDestroy = false;

private:
    static bool Take(bool& fails) noexcept {
        const bool isFailing = fails;
        fails = false;
        return isFailing;
    }
};

// 곧은 길 하나가 있는 지형이다. 길의 메시는 길이가 10이고 폭이 길과 같아 늘어나지 않는다.
struct UpdateScene {
    explicit UpdateScene(bool withRegion = false) noexcept
        : scene(OpsLayerCount, false, withRegion) {
        if (!scene.ready) {
            return;
        }

        if (withRegion && !SetGrid(1)) {
            return;
        }

        spline = AddUpdateSpline(GetWorld(), scene.owner, UpdateAt(10.0), UpdateAt(50.0));
        boxes.Set(UpdateRoad, Vec3d::Zero(), UpdateRoadExtent);
        boxes.Set(UpdateCrossing, Vec3d::Zero(), Vec3d(2.0, 2.0, 1.0));
        ready = spline.IsReady() && AddUpdateRoad(GetWorld(), spline);
    }

    World& GetWorld() noexcept {
        return scene.GetWorld();
    }

    bool SetGrid(int32 size) noexcept {
        return GetWorld()
            .With<Terrain>(scene.owner,
                           [&](Terrain& terrain) noexcept { terrain.gridSizeInComponents = size; })
            .IsOk();
    }

    template <class Change>
    bool ChangeSegment(Change&& change) noexcept {
        return GetWorld().With<TerrainSplineSegment>(spline.segment, change).IsOk();
    }

    // 길의 끝을 x로 옮긴다. 접선도 새 길이에 맞춘다.
    bool MoveEnd(double x) noexcept {
        const float length = static_cast<float>(x - 10.0);
        return GetWorld()
                   .With<TerrainSplinePoint>(
                       spline.end,
                       [&](TerrainSplinePoint& point) noexcept { point.location = UpdateAt(x); })
                   .IsOk() &&
               ChangeSegment([&](TerrainSplineSegment& segment) noexcept {
                   segment.start.tangentLength = length;
                   segment.end.tangentLength = -length;
               });
    }

    Result<void> Update(TerrainChangeSink& changes) noexcept {
        outcome = TerrainSplineMeshOutcome();
        auto updated =
            TerrainSplineMeshUpdate::Process(GetWorld(), OpsTerrainGuid(), boxes, changes, outcome);
        CHECK(GetWorld().Settle());
        return updated;
    }

    bool Update() noexcept {
        return Update(sink).IsOk();
    }

    // 갱신이 아무것도 바꾸지 않는지다.
    bool IsCurrent() noexcept {
        return Update() && outcome.added == 0 && outcome.changed == 0 && outcome.removed == 0 &&
               outcome.modifiedActors.IsEmpty();
    }

    Span<const ObjectHandle> Actors() noexcept {
        return scene.Subsystem().SplineMeshActors();
    }

    bool IsHolder(ObjectHandle actor) noexcept {
        for (const ObjectHandle holder : Actors()) {
            if (holder == actor) {
                return true;
            }
        }

        return false;
    }

    // 모든 Actor의 메시다. 기록과 컴포넌트가 맞는지도 본다.
    void Components(Array<ObjectHandle>& out) noexcept {
        out.Clear();
        for (const ObjectHandle actor : Actors()) {
            CHECK(GetWorld().With<TerrainSplineMeshesActor>(
                actor, [&](TerrainSplineMeshesActor& value) noexcept {
                    CHECK(value.terrainGuid == OpsTerrainGuid());
                    for (const TerrainSplineMeshRecord& record : value.meshes) {
                        CHECK(!record.source.IsNone());
                        CHECK(out.TryPushBack(record.component.Handle()));
                    }
                }));
        }

        for (const ObjectHandle component : out) {
            CHECK(GetWorld().With<StaticMeshComponent>(component,
                                                       [&](StaticMeshComponent& mesh) noexcept {
                                                           CHECK(IsHolder(mesh.GetOwner()));
                                                           CHECK(!mesh.GetStaticMesh().IsNull());
                                                       }));
        }
    }

    usize Count() noexcept {
        Array<ObjectHandle> components(TerrainAllocator());
        Components(components);
        return components.Size();
    }

    // 칸 cell의 Actor다. 없으면 null이다. cell이 비면 늘 로드되는 하나다.
    ObjectHandle Find(Optional<IntVec2> cell) noexcept {
        ObjectHandle found;
        for (const ObjectHandle actor : Actors()) {
            CHECK(GetWorld().With<TerrainSplineMeshesActor>(
                actor, [&](TerrainSplineMeshesActor& value) noexcept {
                    if (value.isCell == cell.HasValue() && (!cell || value.cell == *cell)) {
                        CHECK(found.IsNull());
                        found = actor;
                    }
                }));
        }

        return found;
    }

    // 만든 메시들의 앞 끝이 World에서 길 위의 x = 10, 20, …에 하나씩 있는지다.
    bool IsOnRoad(usize count) noexcept {
        Mat4d fromWorld = Mat4d::Identity();
        CHECK(GetWorld().With<SceneComponent>(spline.component, [&](SceneComponent& road) noexcept {
            auto inverse = road.WorldMatrix().TryInverse();
            CHECK(inverse);
            fromWorld = inverse ? inverse.Value() : fromWorld;
        }));
        Array<ObjectHandle> components(TerrainAllocator());
        Components(components);
        uint32 seen = 0;
        bool isOn = components.Size() == count;
        for (const ObjectHandle component : components) {
            CHECK(GetWorld().With<SplineMeshComponent>(
                component, [&](SplineMeshComponent& mesh) noexcept {
                    const Vec3d at = fromWorld.TransformPoint(
                        mesh.WorldMatrix().TransformPoint(mesh.GetSpline().startPos));
                    const int32 number = math::RoundToInt32(at.x / 10.0);
                    isOn = isOn && number >= 1 && number <= static_cast<int32>(count) &&
                           (at - UpdateAt(number * 10.0)).Length() < 0.05;
                    seen |= isOn ? 1u << number : 0u;
                }));
        }

        return isOn && seen == ((1u << (count + 1)) - 2u);
    }

    Guid EntityGuid(ObjectHandle actor) noexcept {
        Guid guid;
        CHECK(GetWorld().With<Actor>(actor,
                                     [&](Actor& value) noexcept { guid = value.GetEntityGuid(); }));
        return guid;
    }

    OpsScene scene;
    UpdateSpline spline;
    FakeSplineMeshBoxes boxes;
    TerrainDiscardChangeSink sink;
    TerrainSplineMeshOutcome outcome;
    bool ready = false;
};

bool UpdateSameHandles(const Array<ObjectHandle>& left, const Array<ObjectHandle>& right,
                       usize count) noexcept {
    if (left.Size() < count || right.Size() < count) {
        return false;
    }

    for (usize index = 0; index < count; ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

// 길이 40에 길이 10인 메시를 놓는다. 만든 Actor는 spline과 같은 자리에 서고, 고를 수 없으며,
// 누르면 지형을 가리킨다. 다시 맞추면 아무것도 쓰지 않는다.
TEST(TerrainTools_SplineMeshUpdateCreates) {
    UpdateScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    CHECK(TerrainSplineMeshUpdate::HasWork(world, OpsTerrainGuid()));
    REQUIRE(scene.Update());
    CHECK(scene.outcome.added == 4 && scene.outcome.changed == 0 && scene.outcome.removed == 0);
    CHECK(scene.outcome.issues.IsEmpty() && !scene.outcome.isWaiting);
    REQUIRE(scene.Actors().Size() == 1);
    const ObjectHandle actor = scene.Actors()[0];
    REQUIRE(scene.outcome.modifiedActors.Size() == 1);
    CHECK(scene.outcome.modifiedActors[0] == actor);
    CHECK(
        world.With<TerrainSplineMeshesActor>(actor, [&](TerrainSplineMeshesActor& value) noexcept {
            CHECK(!value.isCell && !value.IsSpatiallyLoaded());
            CHECK(!value.IsListedInOutliner());
            CHECK(value.PickTarget() == scene.scene.owner);
        }));

    Array<ObjectHandle> components(TerrainAllocator());
    scene.Components(components);
    REQUIRE(components.Size() == 4);
    double start = 10.0;
    for (const ObjectHandle component : components) {
        // 메시마다 앞의 끝에서 이어진다.
        CHECK(world.With<SplineMeshComponent>(component, [&](SplineMeshComponent& mesh) noexcept {
            CHECK(mesh.GetStaticMesh().asset == UpdateRoad);
            const Vec3d at = mesh.WorldMatrix().TransformPoint(mesh.GetSpline().startPos);
            CHECK((at - UpdateAt(start)).Length() < 0.05);
            start += 10.0;
        }));
    }

    CHECK(scene.IsCurrent());
    Array<ObjectHandle> again(TerrainAllocator());
    scene.Components(again);
    CHECK(UpdateSameHandles(components, again, 4) && again.Size() == 4);
    CHECK(scene.scene.logs.ToolErrors() == 0);
}

// 값만 바뀌면 컴포넌트는 그대로고, 짧아지면 뒤의 것만 없어지고, 길어지면 이어서 생긴다. 메시를 모두
// 빼면 Actor도 없어진다.
TEST(TerrainTools_SplineMeshUpdateKeepsComponents) {
    UpdateScene scene;
    REQUIRE(scene.ready && scene.Update());
    World& world = scene.GetWorld();
    const ObjectHandle actor = scene.Find({});
    Array<ObjectHandle> before(TerrainAllocator());
    Array<ObjectHandle> after(TerrainAllocator());
    scene.Components(before);
    REQUIRE(before.Size() == 4);

    REQUIRE(scene.ChangeSegment(
        [](TerrainSplineSegment& segment) noexcept { segment.rendering.castShadow = false; }));
    REQUIRE(scene.Update());
    CHECK(scene.outcome.changed == 4 && scene.outcome.added == 0 && scene.outcome.removed == 0);
    CHECK(scene.outcome.modifiedActors.Size() == 1);
    scene.Components(after);
    CHECK(UpdateSameHandles(before, after, 4) && after.Size() == 4);
    for (const ObjectHandle component : after) {
        CHECK(world.With<StaticMeshComponent>(
            component, [](StaticMeshComponent& mesh) noexcept { CHECK(!mesh.CastsShadow()); }));
    }

    REQUIRE(scene.MoveEnd(30.0));
    REQUIRE(scene.Update());
    CHECK(scene.outcome.removed == 2 && scene.outcome.added == 0);
    scene.Components(after);
    CHECK(after.Size() == 2 && UpdateSameHandles(before, after, 2));
    CHECK(!world.GetComponentState(before[3]));

    REQUIRE(scene.MoveEnd(60.0));
    REQUIRE(scene.Update());
    CHECK(scene.outcome.added == 3 && scene.outcome.removed == 0);
    scene.Components(after);
    CHECK(after.Size() == 5 && UpdateSameHandles(before, after, 2));
    CHECK(scene.Find({}) == actor && scene.IsCurrent());

    REQUIRE(scene.ChangeSegment(
        [](TerrainSplineSegment& segment) noexcept { segment.meshes.Clear(); }));
    REQUIRE(scene.Update());
    CHECK(scene.outcome.removed == 5 && scene.outcome.modifiedActors.IsEmpty());
    CHECK(scene.Actors().IsEmpty() && scene.IsCurrent());
}

// 점의 메시는 휘지 않는 보통의 메시다. 같은 이름의 출처라도 종류가 다르면 다시 만든다.
TEST(TerrainTools_SplineMeshUpdatePlacesPoints) {
    UpdateScene scene;
    REQUIRE(scene.ready && scene.Update());
    World& world = scene.GetWorld();
    const auto setPoint = [&](const AssetId& mesh, double scale) noexcept {
        return world
            .With<TerrainSplinePoint>(scene.spline.start,
                                      [&](TerrainSplinePoint& point) noexcept -> Result<void> {
                                          point.meshScale = Vec3d(scale, scale, scale);
                                          if (mesh.IsNull()) {
                                              point.mesh =
                                                  SoftObjectRef<StaticMesh>(TerrainAllocator());
                                              return Result<void>::Success();
                                          }

                                          return point.mesh.TryAssign(mesh, StringView());
                                      })
            .IsOk();
    };

    REQUIRE(setPoint(UpdateCrossing, 1.0) && scene.Update());
    CHECK(scene.outcome.added == 1 && scene.outcome.removed == 0);
    ObjectHandle placed;
    const auto find = [&]() noexcept {
        placed = {};
        Array<ObjectHandle> components(TerrainAllocator());
        scene.Components(components);
        for (const ObjectHandle component : components) {
            if (world.With<SplineMeshComponent>(component, [](SplineMeshComponent&) noexcept {})) {
                continue;
            }

            CHECK(placed.IsNull());
            placed = component;
        }

        return !placed.IsNull();
    };
    REQUIRE(find());
    const ObjectHandle first = placed;
    CHECK(world.With<StaticMeshComponent>(first, [](StaticMeshComponent& mesh) noexcept {
        CHECK(mesh.GetStaticMesh().asset == UpdateCrossing);
        CHECK((mesh.WorldMatrix().TransformPoint(Vec3d::Zero()) - UpdateAt(10.0)).Length() <
              UpdateNear);
    }));

    REQUIRE(setPoint(UpdateCrossing, 2.0) && scene.Update());
    CHECK(scene.outcome.changed == 1 && scene.outcome.added == 0 && find() && placed == first);
    CHECK(world.With<StaticMeshComponent>(first, [](StaticMeshComponent& mesh) noexcept {
        CHECK((mesh.WorldScale3D() - Vec3d(2.0, 2.0, 2.0)).Length() < UpdateNear);
    }));

    REQUIRE(setPoint(AssetId(), 2.0) && scene.Update());
    CHECK(scene.outcome.removed >= 1 && !find() && scene.IsCurrent());
}

// region이 있으면 메시의 자리가 드는 칸마다 Actor가 있고 region처럼 스트리밍된다. 칸을 다시 쓰면
// 같은 GUID의 Actor가 돌아온다.
TEST(TerrainTools_SplineMeshUpdateFollowsRegions) {
    UpdateScene scene(true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Name grid = scene.scene.fixture.Intern("Roads");
    REQUIRE(world.With<Actor>(scene.scene.owner,
                              [&](Actor& owner) noexcept { return owner.SetRuntimeGrid(grid); }));
    // 칸의 폭은 63이다.
    REQUIRE(scene.MoveEnd(110.0) && scene.Update());
    CHECK(scene.outcome.added == 10 && scene.Actors().Size() == 2);
    const ObjectHandle left = scene.Find(IntVec2{0, 0});
    const ObjectHandle right = scene.Find(IntVec2{1, 0});
    REQUIRE(!left.IsNull() && !right.IsNull());
    // root는 칸 땅의 가운데에 서고, 메시는 World에서 길 위 그대로다.
    const auto isPlacedAt = [&](ObjectHandle actor, double x, double y, double first) noexcept {
        ObjectHandle root;
        ObjectHandle mesh;
        CHECK(world.With<TerrainSplineMeshesActor>(
            actor, [&](TerrainSplineMeshesActor& value) noexcept {
                root = value.SceneRootHandle();
                mesh = value.meshes.IsEmpty() ? ObjectHandle{} : value.meshes[0].component.Handle();
            }));
        const auto isAt = [&](ObjectHandle component, const Vec3d& expected) noexcept {
            auto near = world.With<SceneComponent>(component, [&](SceneComponent& scene) noexcept {
                return (scene.WorldLocation() - expected).Length() < 0.05;
            });
            return near && near.Value();
        };
        return isAt(root, Vec3d(x, y, 0.0)) && isAt(mesh, UpdateAt(first));
    };
    CHECK(isPlacedAt(left, 31.5, 31.5, 15.0) && isPlacedAt(right, 94.5, 31.5, 65.0));
    const Guid leftGuid = scene.EntityGuid(left);
    const Guid rightGuid = scene.EntityGuid(right);
    CHECK(leftGuid != rightGuid);
    for (const ObjectHandle actor : {left, right}) {
        CHECK(world.With<TerrainSplineMeshesActor>(
            actor, [&](TerrainSplineMeshesActor& value) noexcept {
                CHECK(value.IsSpatiallyLoaded() && value.RuntimeGrid() == grid);
                // 메시의 자리는 두 끝의 가운데다: 55까지 다섯은 왼쪽, 65부터는 오른쪽 칸이다.
                CHECK(value.meshes.Size() == 5);
            }));
    }

    // 왼쪽 칸으로 물러났다가 돌아온다.
    REQUIRE(scene.MoveEnd(50.0) && scene.Update());
    CHECK(scene.Actors().Size() == 1 && scene.Find(IntVec2{0, 0}) == left);
    REQUIRE(scene.MoveEnd(110.0) && scene.Update());
    const ObjectHandle returned = scene.Find(IntVec2{1, 0});
    REQUIRE(!returned.IsNull());
    CHECK(returned != right && scene.EntityGuid(returned) == rightGuid);
    CHECK(scene.Find(IntVec2{0, 0}) == left && scene.EntityGuid(left) == leftGuid);
    CHECK(scene.IsCurrent());

    // 주인의 값만 바뀌면 메시는 그대로고 Actor의 값만 따라간다.
    REQUIRE(world.With<Actor>(scene.scene.owner,
                              [](Actor& owner) noexcept { return owner.SetRuntimeGrid(Name()); }));
    REQUIRE(scene.Update());
    CHECK(scene.outcome.added == 0 && scene.outcome.changed == 0 && scene.outcome.removed == 0);
    CHECK(scene.outcome.modifiedActors.Size() == 2);
    SoftObjectRef<Object> hlodLayer(TerrainAllocator());
    REQUIRE(hlodLayer.TryAssign(AssetId{Guid{0x4c41, 1}}, ""));
    REQUIRE(world.With<Actor>(
        scene.scene.owner, [&](Actor& owner) noexcept { return owner.SetHlodLayer(hlodLayer); }));
    CHECK(!scene.IsCurrent());
    REQUIRE(scene.Update());
    CHECK(scene.outcome.added == 0 && scene.outcome.changed == 0 && scene.outcome.removed == 0);
    CHECK(scene.outcome.modifiedActors.Size() == 2 && scene.IsCurrent());
    CHECK(world.With<TerrainSplineMeshesActor>(left, [&](TerrainSplineMeshesActor& value) noexcept {
        CHECK(value.IncludesInHlod() && value.HlodLayer() == hlodLayer);
    }));

    // 격자를 키우면 한 칸에 모인다.
    REQUIRE(scene.SetGrid(2) && scene.Update());
    CHECK(scene.Actors().Size() == 1 && scene.Find(IntVec2{0, 0}) == left);
    CHECK(scene.Count() == 10 && scene.IsCurrent() && isPlacedAt(left, 63.0, 63.0, 15.0));

    // 스트리밍하지 않는 메시는 늘 로드되는 하나에 모인다.
    REQUIRE(scene.ChangeSegment(
        [](TerrainSplineSegment& segment) noexcept { segment.rendering.placesInRegions = false; }));
    REQUIRE(scene.Update());
    const ObjectHandle always = scene.Find({});
    REQUIRE(scene.Actors().Size() == 1 && !always.IsNull());
    CHECK(scene.EntityGuid(always) != leftGuid && scene.Count() == 10);
    CHECK(isPlacedAt(always, 0.0, 0.0, 15.0));
    CHECK(
        world.With<TerrainSplineMeshesActor>(always, [](TerrainSplineMeshesActor& value) noexcept {
            CHECK(!value.IsSpatiallyLoaded());
        }));
    CHECK(scene.IsCurrent() && scene.scene.logs.ToolErrors() == 0);
}

// 지형을 옮기고 돌리고 키우거나 spline component를 뒤집어도 메시는 길 위에 있다. 메시는 Actor의
// root에 붙어 있어 지형을 옮긴 뒤에는 root만 따라가면 된다.
TEST(TerrainTools_SplineMeshUpdateFollowsTurnedTerrain) {
    for (const bool isMirrored : {false, true}) {
        UpdateScene scene(true);
        REQUIRE(scene.ready && scene.MoveEnd(110.0));
        World& world = scene.GetWorld();
        ObjectHandle root;
        REQUIRE(world.With<Actor>(scene.scene.owner,
                                  [&](Actor& owner) noexcept { root = owner.RootComponent(); }));
        const auto move = [&](ObjectHandle component, const Vec3d& at, double yaw,
                              const Vec3d& scale) noexcept {
            return world
                .With<SceneComponent>(component,
                                      [&](SceneComponent& value) noexcept {
                                          Transform placed = value.RelativeTransform();
                                          placed.translation = at;
                                          placed.rotation =
                                              Rotator<double>(0.0, yaw, 0.0).ToQuaternion();
                                          placed.scale = scale;
                                          return value.SetRelativeTransform(placed);
                                      })
                .IsOk();
        };
        REQUIRE(move(root, Vec3d(500.0, -200.0, 40.0), 30.0, Vec3d(2.0, 2.0, 1.0)));
        if (isMirrored) {
            REQUIRE(
                move(scene.spline.component, Vec3d(0.0, 126.0, 0.0), 0.0, Vec3d(1.0, -1.0, 1.0)));
        }

        REQUIRE(scene.Update());
        CHECK(scene.Actors().Size() == 2 && scene.IsOnRoad(10) && scene.IsCurrent());

        REQUIRE(move(root, Vec3d(-70.0, 90.0, 0.0), -120.0, Vec3d(2.0, 2.0, 1.0)));
        REQUIRE(scene.Update());
        CHECK(scene.outcome.added == 0 && scene.outcome.changed == 0 && scene.outcome.removed == 0);
        CHECK(scene.outcome.modifiedActors.Size() == 2);
        CHECK(scene.IsOnRoad(10) && scene.IsCurrent());
    }
}

// 메시를 아직 읽지 못한 동안 격자가 바뀌어 root가 옮겨 가도 전에 만든 메시는 길 위에 남는다. 다
// 읽으면 새 칸에 모인다.
TEST(TerrainTools_SplineMeshUpdateKeepsUnreadInPlace) {
    UpdateScene scene(true);
    REQUIRE(scene.ready && scene.MoveEnd(110.0) && scene.Update());
    REQUIRE(scene.Actors().Size() == 2 && scene.IsOnRoad(10));
    scene.boxes.Set(UpdateRoad, Vec3d::Zero(), UpdateRoadExtent, ErrorCode::NotReady);
    REQUIRE(scene.SetGrid(2) && scene.Update());
    CHECK(scene.outcome.isWaiting && scene.outcome.changed == 0);
    CHECK(scene.Actors().Size() == 2 && scene.IsOnRoad(10) && scene.IsCurrent());

    scene.boxes.Set(UpdateRoad, Vec3d::Zero(), UpdateRoadExtent);
    REQUIRE(scene.Update());
    CHECK(scene.Actors().Size() == 1 && scene.IsOnRoad(10) && scene.IsCurrent());
}

// 스크립트가 넣은 범위 밖의 값은 잘라 쓴다. 그 뒤의 segment도 맞춘다.
TEST(TerrainTools_SplineMeshUpdateClampsSettings) {
    UpdateScene scene;
    REQUIRE(scene.ready && scene.ChangeSegment([](TerrainSplineSegment& segment) noexcept {
        segment.rendering.maxDrawDistance = -5.0f;
        segment.rendering.customDepthStencilValue = 300;
    }));
    REQUIRE(scene.Update());
    CHECK(scene.IsOnRoad(4) && scene.IsCurrent());
    Array<ObjectHandle> components(TerrainAllocator());
    scene.Components(components);
    for (const ObjectHandle component : components) {
        CHECK(scene.GetWorld().With<StaticMeshComponent>(
            component, [](StaticMeshComponent& mesh) noexcept {
                CHECK(mesh.DesiredMaxDrawDistance() == 0.0f);
                CHECK(mesh.CustomDepthStencilValue() == 255);
            }));
    }
}

// 메시를 읽지 못했거나 아직 읽는 중이면 그 segment에 만들어 둔 것을 그대로 둔다. 다 읽으면 이어서
// 맞춘다.
TEST(TerrainTools_SplineMeshUpdateKeepsUnread) {
    UpdateScene scene;
    REQUIRE(scene.ready && scene.Update());
    Array<ObjectHandle> before(TerrainAllocator());
    Array<ObjectHandle> after(TerrainAllocator());
    scene.Components(before);
    REQUIRE(scene.MoveEnd(30.0));
    for (const ErrorCode error : {ErrorCode::NotReady, ErrorCode::IoError}) {
        scene.boxes.Set(UpdateRoad, Vec3d::Zero(), UpdateRoadExtent, error);
        CHECK(scene.IsCurrent());
        CHECK(scene.outcome.isWaiting == (error == ErrorCode::NotReady));
        REQUIRE(scene.outcome.issues.Size() == (error == ErrorCode::NotReady ? 0u : 1u));
        scene.Components(after);
        CHECK(after.Size() == 4 && UpdateSameHandles(before, after, 4));
    }

    CHECK(scene.outcome.issues[0].kind == TerrainSplineMeshIssueKind::UnreadableMesh);
    CHECK(scene.outcome.issues[0].mesh == UpdateRoad);
    CHECK(scene.outcome.issues[0].error == ErrorCode::IoError);
    scene.boxes.Set(UpdateRoad, Vec3d::Zero(), UpdateRoadExtent);
    REQUIRE(scene.Update());
    CHECK(scene.outcome.issues.IsEmpty() && scene.Count() == 2);
}

// spline component가 없어지면 만든 것을 없앤다. 지형이 없어지면 남은 것은 주인이 없는 것이다.
TEST(TerrainTools_SplineMeshUpdateRemovesOrphans) {
    {
        UpdateScene scene;
        REQUIRE(scene.ready && scene.Update());
        World& world = scene.GetWorld();
        CHECK(!TerrainSplineMeshUpdate::HasOrphans(world));
        REQUIRE(world.DestroyComponent(scene.spline.component) && world.Settle());
        CHECK(!TerrainSplineMeshUpdate::HasOrphans(world));
        CHECK(TerrainSplineMeshUpdate::HasWork(world, OpsTerrainGuid()));
        REQUIRE(scene.Update());
        CHECK(scene.outcome.removed == 4 && scene.Actors().IsEmpty());
        CHECK(!TerrainSplineMeshUpdate::HasWork(world, OpsTerrainGuid()));
        CHECK(scene.IsCurrent());
    }

    // region이 남아 지형이 색인에 있어도 주인이 없으면 주인 없는 것이다.
    for (const bool withRegion : {false, true}) {
        UpdateScene scene(withRegion);
        REQUIRE(scene.ready && scene.Update());
        World& world = scene.GetWorld();
        REQUIRE(world.DestroyActor(scene.scene.owner) && world.Settle());
        REQUIRE(TerrainSplineMeshUpdate::HasOrphans(world));
        auto removed = TerrainSplineMeshUpdate::RemoveOrphans(world, scene.sink);
        REQUIRE(removed);
        CHECK(removed.Value() == 1 && !TerrainSplineMeshUpdate::HasOrphans(world));
        REQUIRE(world.Settle());
        CHECK(scene.Actors().IsEmpty());
        removed = TerrainSplineMeshUpdate::RemoveOrphans(world, scene.sink);
        CHECK(removed && removed.Value() == 0);
    }
}

// 결과를 정하는 주인의 값이 바뀔 때만 해시가 달라진다.
TEST(TerrainTools_SplineMeshUpdateOwnerKey) {
    UpdateScene scene(true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const auto key = [&]() noexcept {
        auto made = TerrainSplineMeshUpdate::OwnerKey(world, OpsTerrainGuid());
        CHECK(made);
        return made ? made.Value() : ContentHash();
    };
    ContentHash last = key();
    CHECK(key() == last);
    // spline의 바뀜은 요청이 따로 있다.
    REQUIRE(scene.MoveEnd(30.0));
    CHECK(key() == last);
    const auto changes = [&](Result<void> changed) noexcept {
        CHECK(changed);
        const ContentHash next = key();
        const bool isNew = next != last && key() == next;
        last = next;
        return isNew;
    };
    const Name grid = scene.scene.fixture.Intern("Roads");
    CHECK(changes(world.With<Terrain>(
        scene.scene.owner, [](Terrain& terrain) noexcept { terrain.gridSizeInComponents = 2; })));
    CHECK(changes(world.With<Terrain>(scene.scene.owner, [](Terrain& terrain) noexcept {
        terrain.newRegionsSpatiallyLoaded = false;
    })));
    CHECK(changes(world.With<Actor>(
        scene.scene.owner, [&](Actor& owner) noexcept { return owner.SetRuntimeGrid(grid); })));
    CHECK(changes(
        world.With<SceneComponent>(scene.spline.component, [](SceneComponent& component) noexcept {
            Transform frame = component.RelativeTransform();
            frame.translation.z += 5.0;
            return component.SetRelativeTransform(frame);
        })));
    // 없애기로 한 component는 Settle에서 사라진다.
    REQUIRE(world.DestroyComponent(scene.spline.component) && world.Settle());
    CHECK(changes(Result<void>::Success()));
    CHECK(!changes(world.With<Terrain>(
        scene.scene.owner, [](Terrain& terrain) noexcept { terrain.gridSizeInComponents = 1; })));
    CHECK(TerrainSplineMeshUpdate::OwnerKey(world, Guid{1, 2}).Error() == ErrorCode::NotFound);
}

// 도중에 실패해도 다시 부르면 맞는다. 실패 전까지 바뀐 Actor는 알린다.
TEST(TerrainTools_SplineMeshUpdateResumes) {
    UpdateScene scene;
    REQUIRE(scene.ready);
    CHECK(TerrainSplineMeshUpdate::Process(scene.GetWorld(), Guid{1, 2}, scene.boxes, scene.sink,
                                           scene.outcome)
              .Error() == ErrorCode::NotFound);
    UpdateFailingSink failing;
    failing.failsSpawn = true;
    CHECK(scene.Update(failing).Error() == ErrorCode::OutOfMemory);
    CHECK(scene.Actors().IsEmpty() && scene.outcome.added == 0);
    CHECK(scene.outcome.modifiedActors.IsEmpty());
    REQUIRE(scene.Update(failing));
    CHECK(scene.Count() == 4);

    // 첫 단계인 없애기가 실패하면 아무것도 바뀌지 않았다.
    REQUIRE(scene.MoveEnd(30.0));
    failing.failsDestroy = true;
    CHECK(scene.Update(failing).Error() == ErrorCode::OutOfMemory);
    CHECK(scene.Count() == 4 && scene.outcome.modifiedActors.IsEmpty());
    REQUIRE(scene.Update(failing));
    CHECK(scene.Count() == 2);

    // 더하기가 실패하면 그 앞에서 고친 것까지 남는다.
    REQUIRE(scene.MoveEnd(60.0) && scene.ChangeSegment([](TerrainSplineSegment& segment) noexcept {
        segment.rendering.castShadow = false;
    }));
    failing.failsAdd = true;
    CHECK(scene.Update(failing).Error() == ErrorCode::OutOfMemory);
    CHECK(scene.Count() == 2 && scene.outcome.changed == 2 && scene.outcome.added == 0);
    CHECK(scene.outcome.modifiedActors.Size() == 1);
    REQUIRE(scene.Update(failing));
    CHECK(scene.Count() == 5 && scene.IsCurrent());
}

} // namespace rocks::test::terrain_spline_mesh_update_tests_file

#endif // ROCKS_WITH_EDITOR_DATA

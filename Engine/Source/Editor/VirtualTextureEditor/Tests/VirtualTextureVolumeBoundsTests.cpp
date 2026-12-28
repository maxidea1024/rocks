// 가상 텍스처 볼륨을 레벨의 물체에 맞추는 시험이다(Docs/Design/VirtualTexture 9.1.1절): 그리는
// 물체, 맞출 Actor, 넓히기, 평평한 범위, 부모, 지형, 맞출 수 없는 까닭.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "BoundsTestScene.h"
#include "../Private/VirtualTextureEditorAllocator.h"

#include <Base/InitializerList.h>
#include <AssetRuntime/AssetBoundsExtension.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <VirtualTextureEditor/VirtualTextureVolumeBounds.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks::editor::virtual_texture_volume_bounds_tests_file {

using namespace bounds_test;

namespace {

constexpr Vec3d BoxExtent(100.0, 50.0, 20.0);
constexpr AssetId RockMesh{Guid{0x626f756e64737674ull, 3}};
// 볼륨의 로컬 [0, 1] 값의 반올림 오차다.
constexpr double TurnedError = 1.0e-9;

Result<bool> ReadMeshBox(Allocator&, ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                         Box<double>& box) noexcept {
    box = Box<double>(Vec3d(-10.0, -20.0, -30.0), Vec3d(10.0, 20.0, 30.0));
    return Result<bool>::Success(true);
}

constexpr AssetBoundsHook MeshBoundsHook{&ReadMeshBox};

struct FitScene : BoundsScene {
    using BoundsScene::BoundsScene;

    VirtualTextureVolumeFit Find(ObjectHandle volume) noexcept {
        auto found = VirtualTextureVolumeBounds::Find(GetWorld(), setup.Packages(), volume);
        CHECK(found);
        return found ? found.Value() : VirtualTextureVolumeFit();
    }

    VirtualTextureVolumeProblem ProblemOf(ObjectHandle volume) noexcept {
        return Find(volume).problem;
    }

    bool Set(ObjectHandle volume) noexcept {
        TransactionScope scope(History(), "Set Bounds");
        auto set = VirtualTextureVolumeBounds::Set(GetWorld(), setup.Packages(), volume);
        return scope.IsOpen() && set && set.Value().problem == VirtualTextureVolumeProblem::None;
    }

    template <typename Edit>
    void Change(ObjectHandle volume, Edit&& edit) noexcept {
        CHECK(
            GetWorld().With<Volume>(volume, [&](Volume& component) noexcept { edit(component); }));
    }
};

} // namespace

// 같은 가상 텍스처에 그리는 물체만 덮고, 볼륨의 회전은 지킨다. 실행 취소 하나로 돌아오고, 이미
// 맞으면 기록이 늘지 않는다.
TEST(VirtualTextureVolumeBounds_CoversDrawingPrimitives) {
    AssetEnv env;
    FitScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(!scene.AddBox(Vec3d(0.0, 0.0, 0.0), BoxExtent, GroundTexture).IsNull());
    REQUIRE(!scene.AddBox(Vec3d(1000.0, 300.0, 50.0), BoxExtent, GroundTexture).IsNull());
    REQUIRE(!scene.AddBox(Vec3d(9000.0, 0.0, 0.0), BoxExtent, OtherTexture).IsNull());
    REQUIRE(!scene.AddBox(Vec3d(-9000.0, 0.0, 0.0), BoxExtent).IsNull());
    const Transform before(Quatd::Identity(), Vec3d(7.0, 8.0, 9.0), Vec3d(3.0, 2.0, 1.0));
    const ObjectHandle volume = scene.AddVolume(before);
    REQUIRE(!volume.IsNull());

    const usize undo = scene.History().UndoCount();
    REQUIRE(scene.Set(volume));
    Transform placed = scene.WorldOf(volume);
    CHECK(IsNear(placed.translation, Vec3d(-100.0, -50.0, -20.0)));
    CHECK(IsNear(placed.scale, Vec3d(1200.0, 400.0, 90.0)));
    CHECK(IsSameRotation(placed.rotation, before.rotation));
    CHECK(scene.History().UndoCount() == undo + 1);

    REQUIRE(scene.Set(volume));
    CHECK(scene.History().UndoCount() == undo + 1);

    REQUIRE(scene.History().Undo());
    placed = scene.WorldOf(volume);
    CHECK(placed.translation == before.translation && placed.scale == before.scale);
    REQUIRE(scene.History().Redo());
    CHECK(IsNear(scene.WorldOf(volume).scale, Vec3d(1200.0, 400.0, 90.0)));
}

// 맞출 Actor가 있으면 그 회전을 따르고 그 물체를 모두 덮는다. 세계 상자를 돌려 쓰지 않으므로 꼭
// 맞는다. expandBounds는 모든 방향으로 넓힌다.
TEST(VirtualTextureVolumeBounds_FollowsAlignActor) {
    AssetEnv env;
    FitScene scene(env);
    REQUIRE(scene.ready);
    const Quatd turned = Yaw(30.0);
    const Vec3d center(500.0, -200.0, 40.0);
    const ObjectHandle box = scene.AddBox(center, BoxExtent, {}, turned);
    const ObjectHandle volume =
        scene.AddVolume(Transform(Quatd::Identity(), Vec3d(1.0, 2.0, 3.0), Vec3d::One()));
    REQUIRE(!box.IsNull() && !volume.IsNull() && scene.Align(volume, box));

    REQUIRE(scene.Set(volume));
    Transform placed = scene.WorldOf(volume);
    CHECK(IsSameRotation(placed.rotation, turned));
    CHECK(IsNear(placed.translation, center - turned.RotateVector(BoxExtent)));
    CHECK(IsNear(placed.scale, BoxExtent * 2.0));

    constexpr double Expand = 25.0;
    scene.Change(volume, [](Volume& component) noexcept {
        CHECK(component.SetExpandBounds(static_cast<float>(Expand)));
        CHECK(!component.SetExpandBounds(-1.0f));
    });
    REQUIRE(scene.Set(volume));
    placed = scene.WorldOf(volume);
    CHECK(IsNear(placed.scale, BoxExtent * 2.0 + Vec3d::Splat(Expand * 2.0)));
    CHECK(IsNear(placed.TransformPoint(Vec3d::Splat(0.5)), center));
}

// 돌린 자리에서는 다시 계산한 값이 반올림만큼 다르다. 그래도 이미 맞은 볼륨은 다시 쓰지 않는다.
TEST(VirtualTextureVolumeBounds_TurnedVolumeSettles) {
    for (const double degrees : {30.0, 50.0, 60.0, 70.0, 80.0}) {
        AssetEnv env;
        FitScene scene(env);
        REQUIRE(scene.ready);
        const ObjectHandle box =
            scene.AddBox(Vec3d(500.0, -200.0, 40.0), BoxExtent, GroundTexture, Yaw(degrees));
        const ObjectHandle volume =
            scene.AddVolume(Transform(Yaw(degrees), Vec3d(1.0, 2.0, 3.0), Vec3d::One()));
        REQUIRE(!box.IsNull() && !volume.IsNull());
        const usize undo = scene.History().UndoCount();
        for (int press = 0; press < 4; ++press) {
            REQUIRE(scene.Set(volume));
            CHECK(scene.History().UndoCount() == undo + 1);
        }

        CHECK(IsNear(scene.WorldOf(volume).scale, BoxExtent * 2.0));
    }
}

// 두께가 없는 범위는 위아래로 0.5 cm씩 넓힌다. X나 Y의 길이가 없으면 맞추지 않는다.
TEST(VirtualTextureVolumeBounds_FlatBounds) {
    AssetEnv env;
    FitScene scene(env);
    REQUIRE(scene.ready);
    const ObjectHandle flat =
        scene.AddBox(Vec3d(0.0, 0.0, 10.0), Vec3d(100.0, 100.0, 0.0), GroundTexture);
    const ObjectHandle wall =
        scene.AddBox(Vec3d(0.0, 0.0, 0.0), Vec3d(0.0, 100.0, 100.0), OtherTexture);
    const ObjectHandle volume = scene.AddVolume(Transform());
    const ObjectHandle other = scene.AddVolume(Transform(), OtherTexture);
    REQUIRE(!flat.IsNull() && !wall.IsNull() && !volume.IsNull() && !other.IsNull());

    REQUIRE(scene.Set(volume));
    CHECK(IsNear(scene.WorldOf(volume).translation, Vec3d(-100.0, -100.0, 9.5)));
    CHECK(IsNear(scene.WorldOf(volume).scale, Vec3d(200.0, 200.0, 1.0)));
    CHECK(scene.ProblemOf(other) == VirtualTextureVolumeProblem::ZeroSize);
}

// 맞출 수 없으면 까닭을 주고 아무것도 바꾸지 않는다.
TEST(VirtualTextureVolumeBounds_Problems) {
    AssetEnv env;
    FitScene scene(env);
    REQUIRE(scene.ready);
    const Transform before(Yaw(10.0), Vec3d(1.0, 2.0, 3.0), Vec3d(4.0, 5.0, 6.0));
    const ObjectHandle volume = scene.AddVolume(before);
    const ObjectHandle empty = scene.AddVolume(before, AssetId{});
    REQUIRE(!volume.IsNull() && !empty.IsNull());
    CHECK(scene.ProblemOf(empty) == VirtualTextureVolumeProblem::NoTexture);
    CHECK(scene.ProblemOf(volume) == VirtualTextureVolumeProblem::NothingToCover);
    CHECK(!scene.Set(volume));
    CHECK(scene.WorldOf(volume).translation == before.translation);
    CHECK(scene.WorldOf(volume).scale == before.scale);

    // 읽을 수 없는 메시는 세지 않고 수를 알린다.
    const ObjectHandle mesh = scene.Add<StaticMeshComponent>(Transform());
    CHECK(scene.GetWorld().With<StaticMeshComponent>(
        mesh, [](StaticMeshComponent& component) noexcept -> Result<void> {
            SoftObjectRef<StaticMesh> missing(VirtualTextureEditorAllocator());
            auto assigned = missing.TryAssign(OtherTexture, StringView());
            return assigned ? component.SetStaticMesh(missing) : Move(assigned);
        }));
    REQUIRE(scene.Align(volume, mesh));
    const VirtualTextureVolumeFit unread = scene.Find(volume);
    CHECK(unread.problem == VirtualTextureVolumeProblem::NothingToCover);
    CHECK(unread.unreadMeshes == 1);

    const ObjectHandle box = scene.AddBox(Vec3d::Zero(), BoxExtent);
    REQUIRE(scene.Align(volume, box));
    CHECK(scene.ProblemOf(volume) == VirtualTextureVolumeProblem::None);
    {
        auto unrecorded = scene.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        REQUIRE(scene.GetWorld().DestroyActor(scene.GetWorld().GetOwningActor(box)));
        REQUIRE(scene.GetWorld().Settle());
    }

    CHECK(scene.ProblemOf(volume) == VirtualTextureVolumeProblem::AlignActorMissing);
    CHECK(!VirtualTextureVolumeBounds::Find(scene.GetWorld(), scene.setup.Packages(), box));
}

// 붙은 볼륨은 부모에 상대인 값으로 놓는다. 부모의 배율이 축마다 달라 기울어지면 놓지 않는다.
TEST(VirtualTextureVolumeBounds_ParentedVolume) {
    AssetEnv env;
    FitScene scene(env);
    REQUIRE(scene.ready);
    const Vec3d center(300.0, 100.0, 0.0);
    REQUIRE(!scene.AddBox(center, BoxExtent, GroundTexture).IsNull());
    const ObjectHandle parent = scene.Add<BoxComponent>(
        Transform(Yaw(90.0), Vec3d(50.0, 60.0, 70.0), Vec3d(2.0, 2.0, 2.0)));
    const ObjectHandle volume = scene.AddVolume(Transform());
    REQUIRE(!parent.IsNull() && !volume.IsNull() && scene.Attach(volume, parent));

    REQUIRE(scene.Set(volume));
    const Transform placed = scene.WorldOf(volume);
    CHECK(IsNear(placed.TransformPoint(Vec3d::Splat(0.5)), center));
    CHECK(IsNear(placed.scale, Vec3d(100.0, 200.0, 40.0)));

    {
        auto unrecorded = scene.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        REQUIRE(scene.GetWorld().With<SceneComponent>(parent, [](SceneComponent& at) noexcept {
            return at.SetRelativeTransform(
                Transform(Yaw(0.0), Vec3d::Zero(), Vec3d(4.0, 1.0, 1.0)));
        }));
        REQUIRE(scene.GetWorld().With<SceneComponent>(volume, [](SceneComponent& at) noexcept {
            return at.SetRelativeTransform(Transform(Yaw(30.0), Vec3d::Zero(), Vec3d::One()));
        }));
    }

    CHECK(scene.ProblemOf(volume) == VirtualTextureVolumeProblem::ParentPlacement);

    // 배율이 0인 부모 아래에서는 어떤 상대 값도 원한 자리가 되지 않는다.
    REQUIRE(scene.Place(parent, Transform(Yaw(0.0), Vec3d::Zero(), Vec3d(0.0, 1.0, 1.0))));
    const Transform before = scene.WorldOf(volume);
    CHECK(scene.ProblemOf(volume) == VirtualTextureVolumeProblem::ParentPlacement);
    CHECK(!scene.Set(volume));
    CHECK(scene.WorldOf(volume).scale == before.scale);
}

// 아직 읽지 않은 메시의 크기는 에셋에서 읽는다.
TEST(VirtualTextureVolumeBounds_ReadsMeshBounds) {
    AssetEnv env;
    FitScene scene(env);
    REQUIRE(scene.ready);
    AssetTypeHooks hooks;
    hooks.extension = &MeshBoundsHook;
    hooks.extensionKind = AssetBoundsExtension;
    auto token = scene.setup.level.base.hooks.Register(GeneratedType<StaticMesh>::Id(), hooks);
    REQUIRE(token);
    {
        auto path = ParseLogicalPath(VirtualTextureEditorAllocator(), "/Game/Terrain/SM_Rock");
        auto write = scene.setup.level.base.session.BeginWrite();
        REQUIRE(path && write);
        REQUIRE(
            scene.setup.Packages().Create(path.Value(), GeneratedType<StaticMesh>::Id(), RockMesh));
    }

    const Vec3d location(1000.0, 0.0, 0.0);
    const ObjectHandle mesh = scene.Add<StaticMeshComponent>(
        Transform(Quatd::Identity(), location, Vec3d(2.0, 1.0, 1.0)));
    CHECK(scene.GetWorld().With<StaticMeshComponent>(
        mesh, [](StaticMeshComponent& component) noexcept -> Result<void> {
            SoftObjectRef<StaticMesh> rock(VirtualTextureEditorAllocator());
            auto assigned = rock.TryAssign(RockMesh, StringView());
            return assigned ? component.SetStaticMesh(rock) : Move(assigned);
        }));
    const ObjectHandle volume = scene.AddVolume(Transform());
    REQUIRE(!mesh.IsNull() && !volume.IsNull() && scene.Align(volume, mesh));
    const VirtualTextureVolumeFit fit = scene.Find(volume);
    CHECK(fit.problem == VirtualTextureVolumeProblem::None && fit.unreadMeshes == 0);
    CHECK(IsNear(fit.world.translation, location - Vec3d(20.0, 20.0, 30.0)));
    CHECK(IsNear(fit.world.scale, Vec3d(40.0, 40.0, 60.0)));
}

// 지형의 목록은 proxy가 가진다. 맞출 Actor가 지형이면 texel을 정점에 맞춘다. 값은 에디터 패키지에서
// 읽고, 읽지 못하면 맞추지 않는다. 다 덮지 못하면 알린다.
TEST(VirtualTextureVolumeBounds_Terrain) {
    AssetEnv env;
    FitScene scene(env);
    REQUIRE(scene.ready && scene.AddTerrain(GroundTexture));
    const Optional<Transform> frame = scene.setup.Subsystem().TerrainToWorld(OpsTerrainGuid());
    REQUIRE(frame.HasValue());
    const Vec3d quad = frame->scale;
    const Vec3d origin = frame->translation;
    const ObjectHandle volume = scene.AddVolume(Transform());
    REQUIRE(!volume.IsNull());

    // 목록만으로 지형 전체를 덮는다.
    REQUIRE(scene.Set(volume));
    Transform placed = scene.WorldOf(volume);
    CHECK(IsNear(Vec3d(placed.translation.x, placed.translation.y, 0.0),
                 Vec3d(origin.x, origin.y, 0.0)));
    CHECK(IsNear(Vec3d(placed.scale.x, placed.scale.y, 0.0),
                 Vec3d(quad.x * OpsQuads, quad.y * OpsQuads, 0.0)));

    REQUIRE(scene.Align(volume, scene.setup.spawned.component));
    scene.Change(volume,
                 [](Volume& component) noexcept { component.SetSnapsBoundsToTerrain(true); });
    CHECK(scene.ProblemOf(volume) == VirtualTextureVolumeProblem::TextureUnread);

    constexpr uint32 TileSide = 256;
    REQUIRE(
        scene.MakeTexture(GroundTexture, GroundTexturePath, 1, VirtualTextureTileSize::Texels256));
    VirtualTextureVolumeFit fit = scene.Find(volume);
    REQUIRE(fit.problem == VirtualTextureVolumeProblem::None);
    CHECK(fit.coversBounds && fit.hasTexelPerVertex);
    const double texel = fit.world.scale.x / (2.0 * TileSide);
    CHECK(texel <= quad.x);
    const double first = (origin.x - fit.world.translation.x) / texel - 0.5;
    CHECK(math::Abs(first - math::Round(first)) <= BoundsError);
    const double next = quad.x / texel;
    CHECK(math::Abs(next - math::Round(next)) <= BoundsError);
    REQUIRE(scene.Set(volume));
    placed = scene.WorldOf(volume);
    REQUIRE(scene.Set(volume));
    CHECK(scene.WorldOf(volume).translation == placed.translation);

    // 지형보다 훨씬 넓은 범위는 정점마다 texel을 두면서 덮을 수 없다.
    scene.Change(volume, [&](Volume& component) noexcept {
        CHECK(component.SetExpandBounds(static_cast<float>(quad.x * TileSide * 4.0)));
    });
    fit = scene.Find(volume);
    CHECK(fit.problem == VirtualTextureVolumeProblem::None);
    CHECK(!fit.coversBounds);
}

// 돌리고 늘린 지형과 region이 여럿인 지형이다. region에 맞춰도 지형 전체를 덮고, 정점이 texel의
// 가운데에 온다.
TEST(VirtualTextureVolumeBounds_TurnedTerrainWithRegions) {
    AssetEnv env;
    FitScene scene(env);
    REQUIRE(scene.ready && scene.AddTerrain(GroundTexture));
    REQUIRE(
        scene.MakeTexture(GroundTexture, GroundTexturePath, 1, VirtualTextureTileSize::Texels256));
    ObjectHandle region;
    ObjectHandle regionPart;
    {
        auto unrecorded = scene.History().BeginUnrecorded();
        REQUIRE(unrecorded && scene.setup.SpawnRegion(region, regionPart));
    }

    const Transform placed(Yaw(35.0), Vec3d(1234.5, -987.25, 60.0), Vec3d(100.0, 130.0, 50.0));
    // region의 root는 지형의 원점에서 자기 칸만큼 떨어져 있다.
    const Transform regionPlaced(placed.rotation, placed.TransformPoint(Vec3d(OpsQuads, 0.0, 0.0)),
                                 placed.scale);
    REQUIRE(scene.PlaceActor(scene.setup.spawned.owner, placed));
    REQUIRE(scene.PlaceActor(region, regionPlaced));

    const Optional<Transform> frame = scene.setup.Subsystem().TerrainToWorld(OpsTerrainGuid());
    REQUIRE(frame.HasValue());
    const ObjectHandle volume = scene.AddVolume(Transform());
    REQUIRE(!volume.IsNull() && scene.Align(volume, regionPart));
    constexpr double Quads[] = {OpsQuads * 2.0, OpsQuads};
    const Vec3d corners[] = {Vec3d::Zero(), Vec3d(Quads[0], 0.0, 0.0), Vec3d(0.0, Quads[1], 0.0),
                             Vec3d(Quads[0], Quads[1], 0.0)};
    for (const bool snaps : {false, true}) {
        scene.Change(volume,
                     [&](Volume& component) noexcept { component.SetSnapsBoundsToTerrain(snaps); });
        const VirtualTextureVolumeFit fit = scene.Find(volume);
        REQUIRE(fit.problem == VirtualTextureVolumeProblem::None);
        CHECK(fit.coversBounds && fit.hasTexelPerVertex);
        CHECK(IsSameRotation(fit.world.rotation, frame->rotation));
        Vec3d inside[4];
        for (usize index = 0; index < 4; ++index) {
            auto local = fit.world.TryInverseTransformPoint(frame->TransformPoint(corners[index]));
            REQUIRE(local);
            inside[index] = local.Value();
            CHECK(inside[index].x >= -TurnedError && inside[index].x <= 1.0 + TurnedError);
            CHECK(inside[index].y >= -TurnedError && inside[index].y <= 1.0 + TurnedError);
        }

        if (!snaps) {
            // 맞추지 않으면 지형에 꼭 맞는다.
            CHECK(math::Abs(inside[0].x) <= TurnedError && math::Abs(inside[0].y) <= TurnedError);
            CHECK(math::Abs(inside[3].x - 1.0) <= TurnedError);
            CHECK(math::Abs(inside[3].y - 1.0) <= TurnedError);
            continue;
        }

        // 볼륨의 비가 칸의 비(100 : 130)라 두 축 모두 texel이 512개다. 정점은 texel의 가운데다.
        constexpr double Texels = 512.0;
        const double first[] = {inside[0].x * Texels - 0.5, inside[0].y * Texels - 0.5};
        const double step[] = {(inside[3].x - inside[0].x) * Texels / Quads[0],
                               (inside[3].y - inside[0].y) * Texels / Quads[1]};
        for (int axis = 0; axis < 2; ++axis) {
            CHECK(math::Abs(first[axis] - math::Round(first[axis])) <= BoundsError);
            CHECK(step[axis] >= 1.0 - BoundsError);
            CHECK(math::Abs(step[axis] - math::Round(step[axis])) <= BoundsError);
        }
    }
}

} // namespace rocks::editor::virtual_texture_volume_bounds_tests_file

#endif // ROCKS_WITH_EDITOR_DATA

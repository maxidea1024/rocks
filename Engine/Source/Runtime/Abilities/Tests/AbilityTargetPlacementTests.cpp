#include "AbilityAimTestSupport.h"

#include <AbilitiesTestFixtures/TestPlacedActor.generated.h>
#include <AbilitiesTestFixtures/TestPlacedActor.h>
#include <Abilities/TargetPlacementActor.generated.h>
#include <Abilities/TargetPlacementActor.h>
#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshLoadInfo.h>

// 놓을 물체를 미리 보여 주는 조준이다(Docs/Design/Abilities 7.4절).
namespace rocks::test {

namespace ability_target_placement_tests_file {

namespace {

using abilities_fixture::TestPlacedActor;
using ability_test::FloorTop;
using ability_test::Range;
using ability_test::TargetScene;
using ability_test::Tolerance;

constexpr AssetId Hologram{Guid{0x484f4c4full, 1}};
constexpr AssetId Refusal{Guid{0x484f4c4full, 2}};
constexpr usize SlotCount = 2;

struct PlacementScene : TargetScene {
    PlacementScene() noexcept {
        (void)EmbodyBox();
        floor = Floor();
    }

    template <class Edit>
    ErrorCode Place(const Edit& edit) noexcept {
        return TraceWith<TargetPlacementActor>(
            [&](TargetPlacementActor& actor) noexcept {
                actor.placedClass = ClassRef<Actor>::Of<TestPlacedActor>();
                edit(actor);
            },
            TargetConfirm::Ask);
    }

    TargetPlacementActor& Aimer() noexcept {
        return world.Get<TargetPlacementActor>(aim);
    }

    // 미리보기에서 T인 컴포넌트를 더한 순서로 모은다.
    template <class T>
    Array<ObjectHandle> Parts() noexcept {
        Array<ObjectHandle> parts(world.system);
        for (const ObjectHandle component : world.Get<Actor>(Aimer().Preview()).Components()) {
            if (TheWorld().With<T>(component, [](const T&) noexcept {}).IsOk() &&
                !parts.TryPushBack(component)) {
                platform::Fatal("Test parts could not be collected");
            }
        }

        return parts;
    }

    // component가 놓은 자리에서 offset만큼 떨어졌는지다.
    bool PartAt(ObjectHandle component, const Vec3d& offset) noexcept {
        const Vec3d expected = Vec3d(Range - 1.0, 0.0, FloorTop) + offset;
        return (world.Get<SceneComponent>(component).WorldLocation() - expected).Length() <=
               Tolerance;
    }

    // 놓을 물체 클래스의 살아 있는 Actor 수다.
    uint32 Samples() noexcept {
        uint32 count = 0;
        TheWorld().ForEachActor([&](ObjectHandle actor) noexcept {
            const auto sample =
                TheWorld().With<TestPlacedActor>(actor, [](const TestPlacedActor&) noexcept {});
            count += sample ? 1 : 0;
        });
        return count;
    }

    ObjectHandle floor{};
};

// 메시의 모든 슬롯이 material인지다.
bool IsPainted(const MeshComponent& mesh, AssetId material) noexcept {
    for (usize slot = 0; slot < mesh.NumMaterials(); ++slot) {
        const auto* const used = mesh.OverrideMaterial(static_cast<int32>(slot));
        if (used == nullptr || used->asset != material) {
            return false;
        }
    }

    return mesh.NumMaterials() == SlotCount;
}

} // namespace

TEST(TargetPlacementActor_ShowsWhatWillBePlaced) {
    PlacementScene scene;
    const uint32 awakened = TestPlacedActor::Awakened();
    REQUIRE(scene.Place([](TargetPlacementActor&) noexcept {}) == ErrorCode::None);
    const ObjectHandle shown = scene.Aimer().Preview();
    const Actor& preview = scene.world.Get<Actor>(shown);
    CHECK(preview.Owner() == scene.aim);
    scene.Frame();
    // 놓을 물체의 게임 코드는 돌지 않고, 본뜬 뒤 없앤다.
    CHECK(TestPlacedActor::Awakened() == awakened && scene.Samples() == 0);

    const auto meshes = scene.Parts<StaticMeshComponent>();
    const auto rounds = scene.Parts<InstancedStaticMeshComponent>();
    const auto crews = scene.Parts<SkeletalMeshComponent>();
    // 자리만 있는 것은 미리보기의 루트와 물체의 상자다.
    CHECK(preview.Components().Size() == 6 && crews.Size() == 1);
    REQUIRE(meshes.Size() == 3 && rounds.Size() == 1);
    const StaticMeshComponent& tower = scene.world.Get<StaticMeshComponent>(meshes[0]);
    const StaticMeshComponent& barrel = scene.world.Get<StaticMeshComponent>(meshes[1]);
    for (const ObjectHandle mesh : meshes) {
        const auto& part = scene.world.Get<StaticMeshComponent>(mesh);
        CHECK(part.GetStaticMesh().asset == TestPlacedActor::Mesh);
        CHECK(part.Mobility() == ComponentMobility::Movable);
        CHECK(!part.IsCollisionEnabled());
    }

    // 물체의 크기와 붙은 자리를 지킨다.
    const Vec3d towerAt = TestPlacedActor::TowerOffset * TestPlacedActor::Scale;
    const Vec3d barrelAt = towerAt + TestPlacedActor::BarrelOffset * TestPlacedActor::Scale;
    CHECK(scene.PartAt(meshes[0], towerAt) && scene.PartAt(meshes[1], barrelAt));
    CHECK(barrel.Parent() == meshes[0]);
    CHECK(tower.CastsShadow() && !barrel.CastsShadow());
    REQUIRE(tower.OverrideMaterial(1) != nullptr);
    CHECK(tower.OverrideMaterial(1)->asset == TestPlacedActor::Paint);
    const auto& belt = scene.world.Get<InstancedStaticMeshComponent>(rounds[0]);
    CHECK(scene.PartAt(rounds[0], TestPlacedActor::RoundsOffset * TestPlacedActor::Scale));
    REQUIRE(belt.GetInstanceCount() == 2);
    const auto second = belt.GetInstanceTransform(1);
    REQUIRE(second);
    CHECK(second.Value().translation == TestPlacedActor::SecondRound);
    const auto& crew = scene.world.Get<SkeletalMeshComponent>(crews[0]);
    CHECK(crew.GetSkinnedAsset().asset == TestPlacedActor::Skin && crew.IsHiddenInGame());

    // 조준하는 동안 돌린다. 스스로를 겨누지 않는다.
    scene.Aimer().placedRotation = Rotator<double>(0.0, 90.0, 0.0);
    scene.Frame();
    CHECK(scene.PartAt(meshes[1], Vec3d(-barrelAt.y, barrelAt.x, barrelAt.z)));
    CHECK(scene.Aimer().Aim().actor == scene.floor);
    CHECK(scene.Abilities().Confirm() && scene.Noted("chosen"));
    CHECK(scene.HitNear(Vec3d(Range - 1.0, 0.0, FloorTop)) && scene.IsGone(shown));
}

TEST(TargetPlacementActor_PaintsThePreview) {
    PlacementScene scene;
    REQUIRE(scene.Place([](TargetPlacementActor& actor) noexcept {
        if (!actor.previewMaterial.TryAssign(Hologram, {}) ||
            !actor.blockedMaterial.TryAssign(Refusal, {})) {
            platform::Fatal("Test material could not be set");
        }
    }) == ErrorCode::None);
    // 슬롯의 수는 메시를 읽은 뒤에 안다.
    StaticMeshLoadInfo info(scene.world.system);
    info.materialSlotCount = SlotCount;
    REQUIRE(info.slotMaterials.TryResize(SlotCount) &&
            info.renderSlotMaterials.TryResize(SlotCount));
    const auto meshes = scene.Parts<StaticMeshComponent>();
    REQUIRE(meshes.Size() == 3);
    for (const ObjectHandle mesh : meshes) {
        REQUIRE(scene.world.Get<StaticMeshComponent>(mesh).ApplyLoadedMeshInfo(
            TestPlacedActor::Mesh, info));
    }

    scene.Frame();
    for (const ObjectHandle mesh : meshes) {
        CHECK(IsPainted(scene.world.Get<MeshComponent>(mesh), Hologram));
    }

    // 놓을 수 없는 자리다.
    REQUIRE(scene.TheWorld().DestroyActor(scene.floor));
    scene.Frame();
    for (const ObjectHandle mesh : meshes) {
        CHECK(IsPainted(scene.world.Get<MeshComponent>(mesh), Refusal));
    }

    scene.floor = scene.Floor();
    scene.Frame();
    for (const ObjectHandle mesh : meshes) {
        CHECK(IsPainted(scene.world.Get<MeshComponent>(mesh), Hologram));
    }
}

TEST(TargetPlacementActor_RefusesBadSettings) {
    PlacementScene scene;
    CHECK(scene.Place([](TargetPlacementActor& actor) noexcept { actor.placedClass = {}; }) ==
          ErrorCode::InvalidArgument);
    CHECK(scene.Place([](TargetPlacementActor& actor) noexcept {
        actor.placedRotation.yaw = platform::PlatformMath::QuietNaN<double>();
    }) == ErrorCode::InvalidArgument);
    CHECK(scene.Place([](TargetPlacementActor& actor) noexcept {
        if (!actor.blockedMaterial.TryAssign(Refusal, {})) {
            platform::Fatal("Test material could not be set");
        }
    }) == ErrorCode::InvalidArgument);
    CHECK(scene.Place([](TargetPlacementActor& actor) noexcept { actor.collisionRadius = -1.0; }) ==
          ErrorCode::InvalidArgument);
    scene.Frame();
    CHECK(scene.Samples() == 0);
}

} // namespace ability_target_placement_tests_file

} // namespace rocks::test

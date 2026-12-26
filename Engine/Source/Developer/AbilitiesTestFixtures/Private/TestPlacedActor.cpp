#include <AbilitiesTestFixtures/TestPlacedActor.generated.h>
#include <AbilitiesTestFixtures/TestPlacedActor.h>
#include <Base/InitializerList.h>
#include <Core/Math/Quaternion.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>

namespace rocks::abilities_fixture {

namespace {

uint32 awakened = 0;

Result<void> UseMesh(StaticMeshComponent& mesh, const Transform& at) noexcept {
    SoftObjectRef<StaticMesh> asset(mesh.GetStaticMesh().objectPath.GetAllocator());
    if (auto set = asset.TryAssign(TestPlacedActor::Mesh, {}); !set) {
        return set;
    }

    if (auto set = mesh.SetStaticMesh(asset); !set) {
        return set;
    }

    return mesh.SetRelativeTransform(at);
}

} // namespace

TestPlacedActor::TestPlacedActor(Allocator& allocator) noexcept : Actor(allocator) {
}

TestPlacedActor::~TestPlacedActor() noexcept {
}

Result<void> TestPlacedActor::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    // 클래스 기본의 크기는 놓을 때도 남는다.
    if (auto set = context.With(&TestPlacedActor::body,
                                [](BoxComponent& box) noexcept {
                                    // 움직이지 않는 tower가 붙는다.
                                    box.SetMobility(ComponentMobility::Static);
                                    return box.SetRelativeScale(Vec3d(Scale, Scale, Scale));
                                });
        !set) {
        return set;
    }

    if (auto set = context.With(
            &TestPlacedActor::tower,
            [](StaticMeshComponent& mesh) noexcept {
                SoftObjectRef<MaterialBase> paint(mesh.GetStaticMesh().objectPath.GetAllocator());
                if (auto named = paint.TryAssign(Paint, {}); !named) {
                    return named;
                }

                if (auto painted = mesh.SetMaterial(1, paint); !painted) {
                    return painted;
                }

                mesh.SetMobility(ComponentMobility::Static);
                return UseMesh(mesh, Transform(Quatd::Identity(), TowerOffset, Vec3d::One()));
            });
        !set) {
        return set;
    }

    if (auto set = context.With(&TestPlacedActor::barrel,
                                [](StaticMeshComponent& mesh) noexcept {
                                    mesh.SetCastShadow(false);
                                    return UseMesh(mesh, Transform(Quatd::Identity(), BarrelOffset,
                                                                   Vec3d::One()));
                                });
        !set) {
        return set;
    }

    if (auto set = context.With(
            &TestPlacedActor::rounds,
            [](InstancedStaticMeshComponent& mesh) noexcept {
                for (const Vec3d& place : {FirstRound, SecondRound}) {
                    const auto added =
                        mesh.AddInstance(Transform(Quatd::Identity(), place, Vec3d::One()));
                    if (!added) {
                        return Result<void>::Failure(added.Error());
                    }
                }

                return UseMesh(mesh, Transform(Quatd::Identity(), RoundsOffset, Vec3d::One()));
            });
        !set) {
        return set;
    }

    return context.With(&TestPlacedActor::crew, [](SkeletalMeshComponent& mesh) noexcept {
        SoftObjectRef<SkinnedAsset> asset(mesh.GetSkinnedAsset().objectPath.GetAllocator());
        if (auto named = asset.TryAssign(Skin, {}); !named) {
            return named;
        }

        mesh.SetHiddenInGame(true);
        return mesh.SetSkinnedAsset(asset);
    });
}

Result<void> TestPlacedActor::OnAwake() noexcept {
    ++awakened;
    return Actor::OnAwake();
}

uint32 TestPlacedActor::Awakened() noexcept {
    return awakened;
}

} // namespace rocks::abilities_fixture

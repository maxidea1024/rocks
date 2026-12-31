#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/ComponentAssetBoundsSource.h>
#include <World/Environment/DecalComponent.generated.h>
#include <World/Environment/DecalComponent.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

// 편집기가 볼륨을 물체의 범위에 맞출 때 쓰는 SceneComponent의 두 함수다(Docs/Design/VirtualTexture
// 9.1.1절): 크기까지 맞춘 월드 변환을 상대 변환으로 바꾸기, 다른 좌표계에서 본 경계.
using namespace rocks;
namespace scene_component_world_transform_tests_file {
namespace {

constexpr double TransformError = 1.0e-6;

bool IsNear(const Vec3d& left, const Vec3d& right) noexcept {
    return (left - right).Length() <= TransformError * math::Max(1.0, right.Length());
}

bool IsSameTransform(const Transform& left, const Transform& right) noexcept {
    return IsNear(left.translation, right.translation) && IsNear(left.scale, right.scale) &&
           IsNear(left.rotation.RotateVector(Vec3d::UnitX()),
                  right.rotation.RotateVector(Vec3d::UnitX())) &&
           IsNear(left.rotation.RotateVector(Vec3d::UnitZ()),
                  right.rotation.RotateVector(Vec3d::UnitZ()));
}

// 두 변환이 같은 자리로 옮기는지다. 크기가 0이거나 뒤집힌 축도 견준다.
bool IsSameMatrix(const Mat4d& left, const Mat4d& right) noexcept {
    bool isSame = IsNear(left.GetTranslation(), right.GetTranslation());
    for (int axis = 0; axis < 3; ++axis) {
        isSame = isSame && IsNear(left.GetScaledAxis(axis), right.GetScaledAxis(axis));
    }

    return isSame;
}

// 아는 에셋이 없다.
class NoAssetBounds final : public ComponentAssetBoundsSource {
public:
    bool Find(const AssetId&, ComponentBounds&) noexcept override {
        return false;
    }
};

// 부모 아래에 자식 상자 하나가 있는 World다.
struct TransformWorld {
    TransformWorld() noexcept : types(system), modules(types, system) {
        WorldDesc desc;
        desc.name = "WorldTransform";
        desc.context = {0x574f524c44545246ull, 1};
        if (!RegisterWorldTypes(modules)) {
            return;
        }

        auto created = UniquePtr<World>::TryMake(system, system, types, desc);
        if (!created) {
            return;
        }

        world = Move(created.Value());
        if (!world->Initialize()) {
            return;
        }

        auto actor = world->SpawnActor<Actor>();
        auto top = actor ? world->AddComponent<SceneComponent>(actor.Value())
                         : Result<ObjectHandle>::Failure(actor.Error());
        auto below = actor ? world->AddComponent<BoxComponent>(actor.Value())
                           : Result<ObjectHandle>::Failure(actor.Error());
        if (!top || !below) {
            return;
        }

        parent = top.Value();
        child = below.Value();
        ready =
            world
                ->With<SceneComponent>(
                    child, [&](SceneComponent& scene) noexcept { return scene.AttachTo(parent); })
                .IsOk();
    }

    ~TransformWorld() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    bool Place(ObjectHandle component, const Transform& relative) noexcept {
        return world
            ->With<SceneComponent>(component,
                                   [&](SceneComponent& scene) noexcept {
                                       return scene.SetRelativeTransform(relative);
                                   })
            .IsOk();
    }

    Result<Transform> RelativeFor(const Transform& wanted) noexcept {
        return world->With<SceneComponent>(child, [&](SceneComponent& scene) noexcept {
            return scene.TryRelativeTransformForWorld(wanted);
        });
    }

    Transform ChildWorld() noexcept {
        Transform found;
        CHECK(world->With<SceneComponent>(child, [&](SceneComponent& scene) noexcept {
            found = Transform(scene.WorldQuaternion(), scene.WorldLocation(), scene.WorldScale3D());
        }));
        return found;
    }

    Mat4d ChildMatrix() noexcept {
        Mat4d found = Mat4d::Identity();
        CHECK(world->With<SceneComponent>(
            child, [&](SceneComponent& scene) noexcept { found = scene.WorldMatrix(); }));
        return found;
    }

    SystemAllocator system;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    ObjectHandle parent;
    ObjectHandle child;
    bool ready = false;
};

} // namespace

// 구한 상대 변환을 쓰면 월드의 위치, 회전, 크기가 원한 것과 같다. 부모의 크기가 축마다 같으면
// 회전이 무엇이든, 다르면 회전이 부모와 나란할 때 된다. 크기 0인 축도 지킨다.
TEST(SceneComponentWorldTransform_MatchesScale) {
    TransformWorld scene;
    REQUIRE(scene.ready);
    const Quatd turned = Rotator<double>(20.0, 35.0, -10.0).ToQuaternion();
    const Quatd quarter = Rotator<double>(0.0, 90.0, 0.0).ToQuaternion();
    const Vec3d at(100.0, -40.0, 7.0);
    const Transform uniform(Rotator<double>(0.0, 50.0, 15.0).ToQuaternion(), at, Vec3d::Splat(2.5));
    const Transform stretched(turned, at, Vec3d(4.0, 0.5, 2.0));
    const Transform mirrored(turned, at, Vec3d(-1.0, 1.0, 1.0));
    const struct {
        Transform parent;
        Transform wanted;
    } rows[] = {
        {uniform, Transform(turned, Vec3d(1.0, 2.0, 3.0), Vec3d(300.0, 20.0, 1.0))},
        {uniform, Transform(turned, Vec3d(1.0, 2.0, 3.0), Vec3d(300.0, 0.0, 1.0))},
        {stretched, Transform(turned, Vec3d(-5.0, 0.0, 9.0), Vec3d(10.0, 20.0, 30.0))},
        {stretched, Transform(turned * quarter, Vec3d(-5.0, 0.0, 9.0), Vec3d(10.0, 20.0, 30.0))},
        {mirrored, Transform(turned, Vec3d(-5.0, 0.0, 9.0), Vec3d(10.0, 20.0, 30.0))}};
    for (const auto& row : rows) {
        REQUIRE(scene.Place(scene.parent, row.parent));
        auto relative = scene.RelativeFor(row.wanted);
        REQUIRE(relative);
        REQUIRE(scene.Place(scene.child, relative.Value()));
        // WorldScale3D는 축마다 곱한 값이라 돌린 자식의 크기와 다르다. 행렬을 견준다.
        CHECK(IsSameMatrix(scene.ChildMatrix(), row.wanted.ToMatrix()));
    }
}

// 부모 아래에서 기울어지거나 부모의 크기에 0이 있으면 값을 주지 않는다. 묻는 것만으로는 바뀌지
// 않는다.
TEST(SceneComponentWorldTransform_RefusesShear) {
    TransformWorld scene;
    REQUIRE(scene.ready);
    const Quatd turned = Rotator<double>(0.0, 30.0, 0.0).ToQuaternion();
    const Transform wanted(turned, Vec3d(1.0, 2.0, 3.0), Vec3d(10.0, 20.0, 30.0));
    REQUIRE(scene.Place(scene.parent,
                        Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d(4.0, 1.0, 1.0))));
    const Transform before = scene.ChildWorld();
    auto sheared = scene.RelativeFor(wanted);
    CHECK(!sheared && sheared.Error() == ErrorCode::Unsupported);

    REQUIRE(scene.Place(scene.parent,
                        Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d(0.0, 1.0, 1.0))));
    auto collapsed = scene.RelativeFor(wanted);
    CHECK(!collapsed && collapsed.Error() == ErrorCode::InvalidArgument);

    REQUIRE(scene.Place(scene.parent, Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d::One())));
    const double notNumber = platform::PlatformMath::QuietNaN<double>();
    auto broken = scene.RelativeFor(Transform(turned, Vec3d::Zero(), Vec3d(notNumber, 1.0, 1.0)));
    CHECK(!broken && broken.Error() == ErrorCode::InvalidArgument);
    CHECK(IsSameTransform(scene.ChildWorld(),
                          Transform(before.rotation, before.translation, Vec3d::One())));
}

// 돌린 물체를 그 회전의 좌표계에서 보면 꼭 맞는 상자다. 세계 상자를 돌린 것보다 작다.
TEST(SceneComponentWorldTransform_BoundsUnderFrame) {
    TransformWorld scene;
    REQUIRE(scene.ready);
    const Vec3d extent(100.0, 50.0, 20.0);
    const Transform placed(Rotator<double>(0.0, 45.0, 0.0).ToQuaternion(), Vec3d(300.0, 0.0, 10.0),
                           Vec3d(1.0, 2.0, 1.0));
    REQUIRE(scene.Place(scene.child, placed));
    CHECK(scene.world->With<BoxComponent>(scene.child, [&](BoxComponent& box) noexcept {
        CHECK(box.SetBoxExtent(extent));
        const Transform frame(placed.rotation, placed.translation, Vec3d::One());
        auto toFrame = frame.ToMatrix().TryInverse();
        REQUIRE(toFrame);
        NoAssetBounds source;
        const ComponentBounds seen = box.BoundsUnder(box.WorldMatrix() * toFrame.Value(), source);
        CHECK(IsNear(seen.origin, Vec3d::Zero()));
        CHECK(IsNear(seen.boxExtent, Vec3d(100.0, 100.0, 20.0)));

        const ComponentBounds world = box.BoundsUnder(box.WorldMatrix(), source);
        CHECK(IsNear(world.origin, box.Bounds().origin));
        CHECK(IsNear(world.boxExtent, box.Bounds().boxExtent));
        CHECK(world.boxExtent.x > seen.boxExtent.x);
    }));
}

// 지역 bounds만 답하는 컴포넌트도 다른 자리의 경계를 준다. 지금 자리에서는 Bounds와 같다.
TEST(SceneComponentWorldTransform_CalcBoundsUsesTheLocalBounds) {
    TransformWorld scene;
    REQUIRE(scene.ready);
    const auto actor = scene.world->SpawnActor<Actor>();
    REQUIRE(actor);
    const auto decal = scene.world->AddComponent<DecalComponent>(actor.Value());
    REQUIRE(decal);
    const Transform at(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion(), Vec3d(100.0, 20.0, 5.0),
                       Vec3d(1.0, 1.0, 2.0));
    CHECK(scene.world->With<DecalComponent>(decal.Value(), [&](DecalComponent& value) noexcept {
        CHECK(value.SetDecalSize(Vec3d(10.0, 20.0, 30.0)));
        const ComponentBounds before = value.CalcBounds(at);
        CHECK(IsNear(before.origin, at.translation));
        CHECK(IsNear(before.boxExtent, Vec3d(20.0, 10.0, 60.0)));
        CHECK(value.SetRelativeTransform(at));
        CHECK(value.Bounds().origin == before.origin &&
              value.Bounds().boxExtent == before.boxExtent &&
              value.Bounds().sphereRadius == before.sphereRadius);
    }));
}

} // namespace scene_component_world_transform_tests_file

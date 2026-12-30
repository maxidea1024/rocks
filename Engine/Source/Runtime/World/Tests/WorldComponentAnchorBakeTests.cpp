#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ObjectRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <math.h>
#include <stdio.h>

// Component 앵커 굽기 시험이다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.3절 — prefab Unpack):
// 구우면 월드 행렬이 그대로이고 앵커·frame이 없으며 Transform 통지는 한 번이다. root 아닌
// Component·절대 성분·항등 앵커·shear·되쓰기(RestoreComponentAnchor)를 본다.
namespace world_component_anchor_bake_tests_file {

using rocks::Actor;
using rocks::ComponentAnchorFrame;
using rocks::ErrorCode;
using rocks::Mat4d;
using rocks::ModuleRegistration;
using rocks::ObjectHandle;
using rocks::Quatd;
using rocks::Result;
using rocks::Rotator;
using rocks::SceneComponent;
using rocks::SystemAllocator;
using rocks::Transform;
using rocks::TypeRegistrationToken;
using rocks::TypeRegistry;
using rocks::uint32;
using rocks::UniquePtr;
using rocks::usize;
using rocks::Vec3d;
using rocks::World;
using rocks::WorldDesc;
using rocks::WorldKind;

namespace {

constexpr double BakeTolerance = 1.0e-9;

class BakeActor final : public Actor {
    ROCKS_NATIVE_TYPE(BakeActor, Actor, 0x5b2a4c6e8f0d1e37ull, 0xc4e6a8f0b2d41637ull)

public:
    explicit BakeActor(rocks::Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// Transform 통지 횟수를 세는 SceneComponent다.
class BakeCountingScene final : public SceneComponent {
    ROCKS_NATIVE_TYPE(BakeCountingScene, SceneComponent, 0x7d3f5b1a9c2e4068ull,
                      0x1a3c5e7092b4d6f8ull)

public:
    explicit BakeCountingScene(rocks::Allocator& allocator) noexcept : SceneComponent(allocator) {
    }

    uint32 updateCount = 0;

protected:
    void OnTransformUpdated() noexcept override {
        ++updateCount;
    }
};

struct BakeFixture {
    BakeFixture() noexcept : types(allocator), modules(types, allocator) {
        registered = rocks::RegisterWorldTypes(modules).IsOk() && Register<BakeActor>() &&
                     Register<BakeCountingScene>();
        WorldDesc desc;
        desc.name = "AnchorBake";
        desc.context = {0x42414b45ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = rocks::Move(created.Value());
        }
    }

    ~BakeFixture() {
        world.Reset();
        while (tokenCount != 0) {
            CHECK(types.Unregister(tokens[--tokenCount]).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    template <class T>
    bool Register() noexcept {
        auto token = rocks::RegisterNativeClass<T>(types);
        if (!token || tokenCount == MaxTokens) {
            return false;
        }

        tokens[tokenCount++] = token.Value();
        return true;
    }

    template <class T = BakeCountingScene>
    ObjectHandle AddScene(ObjectHandle actor, const Transform& relative) noexcept {
        auto scene = world->AddComponent<T>(actor);
        if (!scene) {
            return {};
        }

        auto set = world->With<SceneComponent>(scene.Value(), [&](SceneComponent& value) noexcept {
            return value.SetRelativeTransform(relative);
        });
        return set ? scene.Value() : ObjectHandle{};
    }

    Mat4d MatrixOf(ObjectHandle scene) noexcept {
        auto matrix = world->With<SceneComponent>(
            scene, [](SceneComponent& value) noexcept { return value.WorldMatrix(); });
        CHECK(matrix);
        return matrix ? matrix.Value() : Mat4d();
    }

    Transform RelativeOf(ObjectHandle scene) noexcept {
        auto relative = world->With<SceneComponent>(
            scene, [](SceneComponent& value) noexcept { return value.RelativeTransform(); });
        CHECK(relative);
        return relative ? relative.Value() : Transform::Identity();
    }

    uint32 UpdatesOf(ObjectHandle scene) noexcept {
        auto count = world->With<BakeCountingScene>(
            scene, [](BakeCountingScene& value) noexcept { return value.updateCount; });
        return count ? count.Value() : 0;
    }

    bool SetAbsolute(ObjectHandle scene, bool location, bool rotation, bool scale) noexcept {
        return world
            ->With<SceneComponent>(scene,
                                   [&](SceneComponent& value) noexcept {
                                       return value.SetAbsolute(location, rotation, scale);
                                   })
            .IsOk();
    }

    static constexpr uint32 MaxTokens = 4;
    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[MaxTokens];
    uint32 tokenCount = 0;
    bool registered = false;
    UniquePtr<World> world;
};

bool SameMatrix(const Mat4d& left, const Mat4d& right) noexcept {
    for (usize index = 0; index < 16; ++index) {
        if (fabs(left.m[index] - right.m[index]) > BakeTolerance) {
            printf("  matrix[%zu] %.12g, expected %.12g\n", index, left.m[index], right.m[index]);
            return false;
        }
    }

    return true;
}

bool SameBits(const Transform& left, const Transform& right) noexcept {
    return left.rotation == right.rotation && left.translation == right.translation &&
           left.scale == right.scale;
}

Transform BakeAt(double x, double y, double z) noexcept {
    return Transform(Quatd::Identity(), Vec3d(x, y, z), Vec3d::One());
}

// 회전·비균일 scale·이동이 있는 앵커다(축 정렬 회전이라 shear가 없다).
Transform BakeAnchor() noexcept {
    return Transform(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion(), Vec3d(100.0, 0.0, 0.0),
                     Vec3d(2.0, 1.0, 1.0));
}

// 균일 scale 앵커다(절대 성분 시험 — 상대 회전과 합쳐도 TRS로 분해된다).
Transform BakeUniformAnchor() noexcept {
    return Transform(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion(), Vec3d(100.0, 20.0, 0.0),
                     Vec3d(3.0, 3.0, 3.0));
}

Result<ComponentAnchorFrame> BakeFrame(double yaw) noexcept {
    const Transform inner(Rotator<double>(0.0, yaw, 0.0).ToQuaternion(), Vec3d(10.0, 0.0, 0.0),
                          Vec3d::One());
    const Transform outer(Quatd::Identity(), Vec3d(100.0, 0.0, 0.0), Vec3d(2.0, 1.0, 1.0));
    const Transform chain[] = {inner, outer};
    return rocks::MakeComponentAnchorFrame(chain);
}

} // namespace

// 앵커·frame이 있는 root를 구우면 자기와 자식의 월드 행렬이 그대로이고 앵커·frame이 없으며
// Transform 통지는 한 번이다. 되쓰기는 옛 relative·앵커·frame을 되살린다. root 아닌 Component의
// 앵커도 같고, 앵커 없는 Component는 NotFound, 앵커 있는 Component의 되쓰기는 InvalidArgument다.
TEST(World_BakeComponentAnchor) {
    BakeFixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<BakeActor>();
    REQUIRE(actor);
    const Transform rootRelative(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion(),
                                 Vec3d(5.0, 1.0, 2.0), Vec3d(1.5, 1.5, 1.5));
    const ObjectHandle root = fixture.AddScene(actor.Value(), rootRelative);
    const ObjectHandle child = fixture.AddScene(actor.Value(), BakeAt(0.0, 1.0, 0.0));
    const ObjectHandle other = fixture.AddScene(actor.Value(), BakeAt(3.0, 0.0, 0.0));
    REQUIRE(!root.IsNull() && !child.IsNull() && !other.IsNull());
    REQUIRE(world.With<SceneComponent>(
        child, [&](SceneComponent& value) noexcept { return value.AttachTo(root); }));
    auto frame = BakeFrame(90.0);
    REQUIRE(frame);
    REQUIRE(world.SetComponentAnchor(root, BakeAnchor(), frame.Value()));
    REQUIRE(world.SetComponentAnchor(other, BakeAnchor()));
    const Mat4d rootBefore = fixture.MatrixOf(root);
    const Mat4d childBefore = fixture.MatrixOf(child);
    const Mat4d otherBefore = fixture.MatrixOf(other);

    // 계산은 바꾸지 않는다.
    auto computed = world.ComputeComponentAnchorBake(root);
    REQUIRE(computed);
    CHECK(world.GetComponentAnchor(root));
    CHECK(SameBits(fixture.RelativeOf(root), rootRelative));

    const uint32 updates = fixture.UpdatesOf(root);
    auto baked = world.BakeComponentAnchor(root);
    REQUIRE(baked);
    CHECK(SameBits(baked.Value(), computed.Value()));
    CHECK(SameBits(fixture.RelativeOf(root), baked.Value()));
    CHECK(fixture.UpdatesOf(root) == updates + 1);
    CHECK(world.GetComponentAnchor(root).Error() == ErrorCode::NotFound);
    CHECK(world.GetComponentAnchorFrame(root).Error() == ErrorCode::NotFound);
    CHECK(SameMatrix(fixture.MatrixOf(root), rootBefore));
    CHECK(SameMatrix(fixture.MatrixOf(child), childBefore));

    // root 아닌 Component의 앵커도 굽는다.
    REQUIRE(world.BakeComponentAnchor(other));
    CHECK(SameMatrix(fixture.MatrixOf(other), otherBefore));
    CHECK(world.ComputeComponentAnchorBake(other).Error() == ErrorCode::NotFound);
    CHECK(world.BakeComponentAnchor(other).Error() == ErrorCode::NotFound);

    // 되쓰기: 옛 relative·앵커·frame이 돌아오고 월드도 같다.
    const uint32 restoreUpdates = fixture.UpdatesOf(root);
    REQUIRE(world.RestoreComponentAnchor(root, rootRelative, BakeAnchor(), frame.Value()));
    CHECK(fixture.UpdatesOf(root) == restoreUpdates + 1);
    CHECK(SameBits(fixture.RelativeOf(root), rootRelative));
    auto anchor = world.GetComponentAnchor(root);
    REQUIRE(anchor);
    CHECK(SameBits(anchor.Value(), BakeAnchor()));
    auto stored = world.GetComponentAnchorFrame(root);
    REQUIRE(stored);
    CHECK(!stored.Value().identity);
    CHECK(SameMatrix(fixture.MatrixOf(root), rootBefore));
    CHECK(SameMatrix(fixture.MatrixOf(child), childBefore));
    CHECK(world.RestoreComponentAnchor(root, rootRelative, BakeAnchor(), frame.Value()).Error() ==
          ErrorCode::InvalidArgument);

    // 주어진 relative로 굽기(되돌림 — 계산하지 않는다).
    REQUIRE(world.BakeComponentAnchor(root, &baked.Value()));
    CHECK(SameBits(fixture.RelativeOf(root), baked.Value()));
    CHECK(world.GetComponentAnchor(root).Error() == ErrorCode::NotFound);
    Transform invalid;
    invalid.scale = Vec3d(NAN, 1.0, 1.0);
    REQUIRE(world.SetComponentAnchor(root, BakeAnchor()));
    CHECK(world.BakeComponentAnchor(root, &invalid).Error() == ErrorCode::InvalidArgument);
    CHECK(world.GetComponentAnchor(root));

    // Component가 아님·레코드 없음.
    CHECK(world.ComputeComponentAnchorBake(actor.Value()).Error() == ErrorCode::InvalidArgument);
    CHECK(world.BakeComponentAnchor(ObjectHandle{}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(world.Shutdown());
}

// 절대 위치·회전·scale Component는 굽기 뒤에도 월드가 같고(절대 성분은 relative 성분 그대로),
// 항등 앵커·frame은 relative bit를 바꾸지 않는다. shear frame은 Unsupported이고 바뀌지 않는다.
TEST(World_BakeComponentAnchorAbsoluteIdentityShear) {
    BakeFixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<BakeActor>();
    REQUIRE(actor);
    const Transform relative(Rotator<double>(0.0, 45.0, 0.0).ToQuaternion(), Vec3d(7.0, -3.0, 1.0),
                             Vec3d(1.0, 2.0, 1.0));
    const ObjectHandle root = fixture.AddScene(actor.Value(), Transform::Identity());
    REQUIRE(!root.IsNull());
    const bool flags[3][3] = {{true, false, false}, {false, true, false}, {false, false, true}};
    for (const auto& flag : flags) {
        const ObjectHandle scene = fixture.AddScene(actor.Value(), relative);
        REQUIRE(!scene.IsNull());
        REQUIRE(fixture.SetAbsolute(scene, flag[0], flag[1], flag[2]));
        REQUIRE(world.SetComponentAnchor(scene, BakeUniformAnchor()));
        const Mat4d before = fixture.MatrixOf(scene);
        auto baked = world.BakeComponentAnchor(scene);
        REQUIRE(baked);
        CHECK(SameMatrix(fixture.MatrixOf(scene), before));
        if (flag[0]) {
            CHECK(baked.Value().translation == relative.translation);
        }

        if (flag[1]) {
            CHECK(baked.Value().rotation == relative.rotation);
        }

        if (flag[2]) {
            CHECK(baked.Value().scale == relative.scale);
        }
    }

    // 항등 앵커: relative bit가 그대로다.
    const Transform odd(Rotator<double>(0.0, 33.0, 7.0).ToQuaternion(),
                        Vec3d(1.0 / 3.0, 2.0 / 7.0, 0.1), Vec3d(1.1, 0.9, 1.3));
    const ObjectHandle plain = fixture.AddScene(actor.Value(), odd);
    REQUIRE(!plain.IsNull());
    REQUIRE(world.SetComponentAnchor(plain, Transform::Identity()));
    auto same = world.BakeComponentAnchor(plain);
    REQUIRE(same);
    CHECK(SameBits(same.Value(), odd));
    CHECK(SameBits(fixture.RelativeOf(plain), odd));

    // shear frame: 계산·굽기 모두 Unsupported이고 앵커·relative가 그대로다.
    const ObjectHandle tilted = fixture.AddScene(actor.Value(), BakeAt(5.0, 0.0, 0.0));
    REQUIRE(!tilted.IsNull());
    const Transform inner(Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), 0.7).Value(),
                          Vec3d(10.0, 0.0, 0.0), Vec3d::One());
    const Transform outer(Quatd::Identity(), Vec3d(100.0, 0.0, 0.0), Vec3d(2.0, 1.0, 1.0));
    const Transform chain[] = {inner, outer};
    auto shear = rocks::MakeComponentAnchorFrame(chain);
    REQUIRE(shear);
    REQUIRE(world.SetComponentAnchor(tilted, BakeAt(0.0, 0.0, 50.0), shear.Value()));
    const Mat4d sheared = fixture.MatrixOf(tilted);
    const uint32 updates = fixture.UpdatesOf(tilted);
    CHECK(world.ComputeComponentAnchorBake(tilted).Error() == ErrorCode::Unsupported);
    CHECK(world.BakeComponentAnchor(tilted).Error() == ErrorCode::Unsupported);
    CHECK(world.GetComponentAnchor(tilted));
    CHECK(world.GetComponentAnchorFrame(tilted));
    CHECK(SameBits(fixture.RelativeOf(tilted), BakeAt(5.0, 0.0, 0.0)));
    CHECK(SameMatrix(fixture.MatrixOf(tilted), sheared));
    CHECK(fixture.UpdatesOf(tilted) == updates);
    REQUIRE(world.Shutdown());
}

// 굽기 relative 쓰기의 변경 통지 안 관찰자는 최종 월드 행렬을 본다. 그 안에서 앵커를 다시
// 걸면(계약 위반) 굽기는 InvalidArgument이고 새 앵커를 지우지 않는다(표지와 표가 맞다).
TEST(World_BakeComponentAnchorObserverReanchors) {
    BakeFixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<BakeActor>();
    REQUIRE(actor);
    const ObjectHandle scene = fixture.AddScene(actor.Value(), BakeAt(4.0, 0.0, 0.0));
    REQUIRE(!scene.IsNull());
    REQUIRE(world.SetComponentAnchor(scene, BakeAnchor()));

    bool reanchor = false;
    Mat4d seen;
    ErrorCode reanchored = ErrorCode::None;
    auto subscribed = world.Objects().TrySubscribeAll(
        world.Access(), scene,
        rocks::FieldChangeDelegate::CreateLambda([&](ObjectHandle, rocks::Guid) noexcept {
            seen = fixture.MatrixOf(scene);
            if (reanchor) {
                reanchor = false;
                auto put = world.SetComponentAnchor(scene, BakeAt(0.0, 0.0, 9.0));
                reanchored = put ? ErrorCode::None : put.Error();
            }
        }));
    REQUIRE(subscribed);

    // 관찰자는 구운 최종 월드 행렬(굽기 전과 같다)을 본다.
    const Mat4d before = fixture.MatrixOf(scene);
    REQUIRE(world.BakeComponentAnchor(scene));
    CHECK(SameMatrix(seen, before));
    CHECK(SameMatrix(fixture.MatrixOf(scene), before));
    CHECK(world.GetComponentAnchor(scene).Error() == ErrorCode::NotFound);

    // 관찰자가 앵커를 다시 건다.
    REQUIRE(world.SetComponentAnchor(scene, BakeAnchor()));
    reanchor = true;
    CHECK(world.BakeComponentAnchor(scene).Error() == ErrorCode::InvalidArgument);
    CHECK(reanchored == ErrorCode::None);
    auto anchor = world.GetComponentAnchor(scene);
    REQUIRE(anchor);
    CHECK(SameBits(anchor.Value(), BakeAt(0.0, 0.0, 9.0)));
    REQUIRE(world.Shutdown());
}

} // namespace world_component_anchor_bake_tests_file

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <math.h>
#include <stdio.h>

// Component 앵커 시험이다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.6절 PF5d1): 월드 행렬 = 상대
// × 앵커 × 부모 frame, 자식 전파, 회전·scale 합성, 절대 성분, SetWorldLocationAndRotation, 부착이
// 바뀌면 지움, 오류·Mobility, Component 파괴 뒤 정리. 편입 Anchor는 WorldActorAdoptionTests다.
using namespace rocks;
namespace world_component_anchor_tests_file {

namespace {

constexpr double Tolerance = 1.0e-6;

bool Near(double left, double right) noexcept {
    return fabs(left - right) <= Tolerance;
}

bool NearVector(const Vec3d& value, double x, double y, double z) noexcept {
    const bool same = Near(value.x, x) && Near(value.y, y) && Near(value.z, z);
    if (!same) {
        printf("  vector (%g, %g, %g), expected (%g, %g, %g)\n", value.x, value.y, value.z, x, y,
               z);
    }

    return same;
}

class AnchorActor final : public Actor {
    ROCKS_NATIVE_TYPE(AnchorActor, Actor, 0x6a1c3e5f7b9d0284ull, 0xb3d5f7091a2c4e68ull)

public:
    explicit AnchorActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// Transform 통지 횟수를 세는 SceneComponent다.
class AnchorCountingScene final : public SceneComponent {
    ROCKS_NATIVE_TYPE(AnchorCountingScene, SceneComponent, 0x2e4a6c8e0f1b3d57ull,
                      0x9c7e5a3f1d0b8264ull)

public:
    explicit AnchorCountingScene(Allocator& allocator) noexcept : SceneComponent(allocator) {
    }

    uint32 updateCount = 0;

protected:
    void OnTransformUpdated() noexcept override {
        ++updateCount;
    }
};

struct Fixture {
    explicit Fixture(WorldKind kind = WorldKind::Game) noexcept
        : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() && Register<AnchorActor>() &&
                     Register<AnchorCountingScene>();
        WorldDesc desc;
        desc.name = "AnchorTest";
        desc.context = {0x414e4348ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = kind;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~Fixture() {
        world.Reset();
        while (tokenCount != 0) {
            CHECK(types.Unregister(tokens[--tokenCount]).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    template <class T>
    bool Register() noexcept {
        auto token = RegisterNativeClass<T>(types);
        if (!token || tokenCount == MaxTokens) {
            return false;
        }

        tokens[tokenCount++] = token.Value();
        return true;
    }

    template <class T = SceneComponent>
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

    Transform WorldOf(ObjectHandle scene) noexcept {
        auto transform = world->With<SceneComponent>(
            scene, [](SceneComponent& value) noexcept { return value.TryWorldTransform(); });
        return transform ? transform.Value() : Transform::Identity();
    }

    Quatd QuaternionOf(ObjectHandle scene) noexcept {
        auto rotation = world->With<SceneComponent>(
            scene, [](SceneComponent& value) noexcept { return value.WorldQuaternion(); });
        return rotation ? rotation.Value() : Quatd::Identity();
    }

    Vec3d ScaleOf(ObjectHandle scene) noexcept {
        auto scale = world->With<SceneComponent>(
            scene, [](SceneComponent& value) noexcept { return value.WorldScale3D(); });
        return scale ? scale.Value() : Vec3d::One();
    }

    bool Frame() noexcept {
        return world->Tick(1.0 / 60.0).IsOk();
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

// 앵커: (100, 0, 0), yaw 90, scale (2, 1, 1). yaw 90은 +X → +Y, +Y → −X다(UE 왼손 yaw).
Transform AnchorTransform() noexcept {
    return Transform(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion(), Vec3d(100.0, 0.0, 0.0),
                     Vec3d(2.0, 1.0, 1.0));
}

// 균일 scale 앵커다(상대 회전과 합쳐도 TRS로 분해된다 — KeepWorld·SetWorldLocationAndRotation
// 시험).
Transform UniformAnchor() noexcept {
    return Transform(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion(), Vec3d(100.0, 0.0, 0.0),
                     Vec3d(2.0, 2.0, 2.0));
}

Transform At(double x, double y, double z) noexcept {
    return Transform(Quatd::Identity(), Vec3d(x, y, z), Vec3d::One());
}

} // namespace

// 앵커만 있는 root와 그 자식: 월드 = 상대 × 앵커(× 부모 frame), 자식이 따라오고 회전·scale도
// 앵커를 합성한다. 앵커를 두거나 바꾸면 Transform 통지가 간다. 지우면 원래 값이다.
TEST(ComponentAnchor_WorldMatrixAndChildren) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<AnchorActor>();
    REQUIRE(actor);
    const ObjectHandle root =
        fixture.AddScene<AnchorCountingScene>(actor.Value(), At(10.0, 0.0, 0.0));
    const ObjectHandle child = fixture.AddScene(actor.Value(), At(0.0, 5.0, 0.0));
    REQUIRE(!root.IsNull() && !child.IsNull());
    REQUIRE(world.With<SceneComponent>(
        child, [&](SceneComponent& value) noexcept { return value.AttachTo(root); }));
    CHECK(NearVector(fixture.WorldOf(child).translation, 10.0, 5.0, 0.0));
    CHECK(world.GetComponentAnchor(root).Error() == ErrorCode::NotFound);

    auto before = world.With<AnchorCountingScene>(
        root, [](AnchorCountingScene& value) noexcept { return value.updateCount; });
    REQUIRE(before);
    REQUIRE(world.SetComponentAnchor(root, AnchorTransform()));
    auto after = world.With<AnchorCountingScene>(
        root, [](AnchorCountingScene& value) noexcept { return value.updateCount; });
    CHECK(after && after.Value() == before.Value() + 1);
    auto anchor = world.GetComponentAnchor(root);
    REQUIRE(anchor);
    CHECK(anchor.Value().translation == AnchorTransform().translation);
    // root: (10, 0, 0) → scale x2 (20, 0, 0) → yaw 90 (0, 20, 0) → + (100, 0, 0).
    CHECK(NearVector(fixture.WorldOf(root).translation, 100.0, 20.0, 0.0));
    // child: (0, 5, 0) → scale (0, 5, 0) → yaw 90 (−5, 0, 0) → + root.
    CHECK(NearVector(fixture.WorldOf(child).translation, 95.0, 20.0, 0.0));
    CHECK(
        NearVector(fixture.QuaternionOf(child).RotateVector(Vec3d(1.0, 0.0, 0.0)), 0.0, 1.0, 0.0));
    CHECK(NearVector(fixture.ScaleOf(child), 2.0, 1.0, 1.0));
    // relative는 그대로다.
    auto relative = world.With<SceneComponent>(
        root, [](SceneComponent& value) noexcept { return value.RelativeTransform(); });
    CHECK(relative && relative.Value().translation == Vec3d(10.0, 0.0, 0.0));

    // 앵커를 바꾸면 자손이 다시 계산된다.
    REQUIRE(world.SetComponentAnchor(root, At(0.0, 0.0, 50.0)));
    CHECK(NearVector(fixture.WorldOf(child).translation, 10.0, 5.0, 50.0));
    REQUIRE(world.ClearComponentAnchor(root));
    CHECK(world.GetComponentAnchor(root).Error() == ErrorCode::NotFound);
    CHECK(NearVector(fixture.WorldOf(child).translation, 10.0, 5.0, 0.0));
    CHECK(NearVector(fixture.ScaleOf(child), 1.0, 1.0, 1.0));
    // 없는 앵커 지우기는 그대로 성공이다.
    CHECK(world.ClearComponentAnchor(root));
    REQUIRE(world.Shutdown());
}

// 부모와 앵커가 함께인 root: 앵커는 부모 frame 앞이다. 절대 위치는 앵커도 무시한다.
// SetWorldLocationAndRotation은 앵커를 포함한 frame의 역으로 상대 값을 쓴다. 같은 부모로 다시
// 붙이면 앵커를 지키고, 다른 부모 AttachTo·부모 있는 Detach(KeepWorld)는 월드 값을 지키며 앵커를
// 지운다.
TEST(ComponentAnchor_ParentAbsoluteAndAttachment) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<AnchorActor>();
    REQUIRE(actor);
    const ObjectHandle parent = fixture.AddScene(actor.Value(), At(0.0, 0.0, 30.0));
    const ObjectHandle other = fixture.AddScene(actor.Value(), At(-40.0, 0.0, 0.0));
    const ObjectHandle root = fixture.AddScene(actor.Value(), Transform::Identity());
    REQUIRE(!parent.IsNull() && !other.IsNull() && !root.IsNull());
    REQUIRE(world.With<SceneComponent>(
        root, [&](SceneComponent& value) noexcept { return value.AttachTo(parent); }));
    REQUIRE(world.SetComponentAnchor(root, UniformAnchor()));
    CHECK(NearVector(fixture.WorldOf(root).translation, 100.0, 0.0, 30.0));

    REQUIRE(world.With<SceneComponent>(root, [](SceneComponent& value) noexcept {
        return value.SetAbsolute(true, false, false);
    }));
    CHECK(NearVector(fixture.WorldOf(root).translation, 0.0, 0.0, 0.0));
    REQUIRE(world.With<SceneComponent>(root, [](SceneComponent& value) noexcept {
        return value.SetAbsolute(false, false, false);
    }));

    const Quatd yaw30 = Rotator<double>(0.0, 30.0, 0.0).ToQuaternion();
    REQUIRE(world.With<SceneComponent>(root, [&](SceneComponent& value) noexcept {
        return value.SetWorldLocationAndRotation(Vec3d(50.0, 60.0, 70.0), yaw30);
    }));
    CHECK(NearVector(fixture.WorldOf(root).translation, 50.0, 60.0, 70.0));
    const Vec3d forward = fixture.QuaternionOf(root).RotateVector(Vec3d(1.0, 0.0, 0.0));
    CHECK(NearVector(forward, yaw30.RotateVector(Vec3d(1.0, 0.0, 0.0)).x,
                     yaw30.RotateVector(Vec3d(1.0, 0.0, 0.0)).y, 0.0));

    // 같은 부모·socket으로 다시 붙이면(KeepWorld) 부착이 그대로라 앵커를 지키고 월드 위치도 같다.
    REQUIRE(world.With<SceneComponent>(root, [&](SceneComponent& value) noexcept {
        return value.AttachTo(parent, AttachmentRules::KeepWorldTransform());
    }));
    auto kept = world.GetComponentAnchor(root);
    REQUIRE(kept);
    CHECK(NearVector(kept.Value().translation, UniformAnchor().translation.x,
                     UniformAnchor().translation.y, UniformAnchor().translation.z));
    CHECK(NearVector(fixture.WorldOf(root).translation, 50.0, 60.0, 70.0));

    // 다른 부모로 KeepWorld: 월드 위치 그대로, 앵커는 없다.
    REQUIRE(world.With<SceneComponent>(root, [&](SceneComponent& value) noexcept {
        return value.AttachTo(other, AttachmentRules::KeepWorldTransform());
    }));
    CHECK(world.GetComponentAnchor(root).Error() == ErrorCode::NotFound);
    CHECK(NearVector(fixture.WorldOf(root).translation, 50.0, 60.0, 70.0));

    // 부모 있는 Detach(KeepWorld)도 앵커를 지우고 월드 값을 지킨다.
    REQUIRE(world.SetComponentAnchor(root, At(0.0, 0.0, 10.0)));
    CHECK(NearVector(fixture.WorldOf(root).translation, 50.0, 60.0, 80.0));
    REQUIRE(world.With<SceneComponent>(root, [](SceneComponent& value) noexcept {
        return value.Detach(AttachmentRule::KeepWorld);
    }));
    CHECK(world.GetComponentAnchor(root).Error() == ErrorCode::NotFound);
    CHECK(NearVector(fixture.WorldOf(root).translation, 50.0, 60.0, 80.0));
    REQUIRE(world.Shutdown());
}

// 오류: 무효 Transform·SceneComponent 아님·레코드 없음 InvalidArgument, 파괴 대기 Destroyed,
// 시작한 게임 World의 Static InvalidArgument(편집 World는 된다 — 일괄도 하나라도 거부면 아무것도
// 바뀌지 않는다). Component 파괴 정리 뒤 앵커가 없다.
TEST(ComponentAnchor_ErrorsMobilityAndCleanup) {
    for (WorldKind kind : {WorldKind::Game, WorldKind::Editor}) {
        Fixture fixture(kind);
        REQUIRE(fixture.registered);
        World& world = *fixture.world;
        REQUIRE(world.Initialize());
        auto actor = world.SpawnActor<AnchorActor>();
        REQUIRE(actor);
        const ObjectHandle scene = fixture.AddScene(actor.Value(), Transform::Identity());
        REQUIRE(!scene.IsNull());
        Transform invalid;
        invalid.rotation = Quatd(0.0, 0.0, 0.0, 0.0);
        CHECK(world.SetComponentAnchor(scene, invalid).Error() == ErrorCode::InvalidArgument);
        CHECK(world.SetComponentAnchor(actor.Value(), At(1.0, 0.0, 0.0)).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(world.SetComponentAnchor(ObjectHandle{}, At(1.0, 0.0, 0.0)).Error() ==
              ErrorCode::InvalidArgument);

        // Static: 게임 World는 초기화 뒤(Spawn 뒤) 거부, 편집 World는 된다.
        auto staticScene = world.AddComponent<SceneComponent>(actor.Value());
        REQUIRE(staticScene);
        REQUIRE(world.With<SceneComponent>(staticScene.Value(), [](SceneComponent& value) noexcept {
            value.SetMobility(ComponentMobility::Static);
        }));
        auto anchoredStatic = world.SetComponentAnchor(staticScene.Value(), At(1.0, 0.0, 0.0));
        CHECK(kind == WorldKind::Game ? anchoredStatic.Error() == ErrorCode::InvalidArgument
                                      : anchoredStatic.IsOk());

        // 일괄(SetComponentAnchors)은 모두 검사한 뒤 바꾼다: 하나라도 거부되면 앞 component도
        // 바뀌지 않는다.
        const ObjectHandle pair[] = {scene, staticScene.Value()};
        auto batch = world.SetComponentAnchors(pair, At(3.0, 0.0, 0.0));
        if (kind == WorldKind::Game) {
            CHECK(batch.Error() == ErrorCode::InvalidArgument);
            CHECK(world.GetComponentAnchor(scene).Error() == ErrorCode::NotFound);
        } else {
            REQUIRE(batch);
            auto first = world.GetComponentAnchor(scene);
            auto second = world.GetComponentAnchor(staticScene.Value());
            REQUIRE(first && second);
            CHECK(NearVector(first.Value().translation, 3.0, 0.0, 0.0));
            CHECK(NearVector(second.Value().translation, 3.0, 0.0, 0.0));
        }

        REQUIRE(world.SetComponentAnchor(scene, At(1.0, 0.0, 0.0)));
        REQUIRE(world.DestroyComponent(scene));
        CHECK(world.SetComponentAnchor(scene, At(2.0, 0.0, 0.0)).Error() == ErrorCode::Destroyed);
        REQUIRE(fixture.Frame());
        CHECK(world.GetComponentAnchor(scene).Error() == ErrorCode::NotFound);
        REQUIRE(world.Shutdown());
    }
}

// 앵커 frame(Docs/Design/Prefab 15.27절 PF6d2): MakeComponentAnchorFrame은 사슬(안쪽 먼저)의 행렬
// 곱과 성분별 합성을 만든다(빈 사슬·항등만이면 identity, 무효 Transform InvalidArgument). 앵커와
// frame을 두면 월드 행렬 = 상대 × frame × 앵커(shear 그대로), 자식이 따라오고 WorldScale3D·
// WorldQuaternion은 성분별 합성을 쓴다. 앵커만 바꾸면 frame은 남고, ClearComponentAnchor·AttachTo는
// frame도 지운다. 항등 frame을 두면 frame을 지운다. 앵커가 없으면 GetComponentAnchorFrame
// NotFound다.
TEST(ComponentAnchor_FrameMatrixAndLifetime) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());

    // 안쪽: yaw 90·(10, 0, 0), 바깥: scale (2, 1, 1)·(100, 0, 0) — 회전 뒤 비균일 scale(shear 없음
    // — 축 정렬 회전이라 성분별 합성과 행렬이 같다), 둘째 사슬은 0.7 rad 회전이라 shear다.
    const Transform inner(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion(), Vec3d(10.0, 0.0, 0.0),
                          Vec3d::One());
    const Transform outer(Quatd::Identity(), Vec3d(100.0, 0.0, 0.0), Vec3d(2.0, 1.0, 1.0));
    const Transform chain[] = {inner, outer};
    auto frame = MakeComponentAnchorFrame(chain);
    REQUIRE(frame);
    CHECK(!frame.Value().identity);
    auto empty = MakeComponentAnchorFrame({});
    REQUIRE(empty);
    CHECK(empty.Value().identity);
    const Transform identities[] = {Transform::Identity(), Transform::Identity()};
    auto still = MakeComponentAnchorFrame(identities);
    REQUIRE(still);
    CHECK(still.Value().identity);
    Transform invalid;
    invalid.scale = Vec3d(NAN, 1.0, 1.0);
    const Transform broken[] = {inner, invalid};
    CHECK(MakeComponentAnchorFrame(broken).Error() == ErrorCode::InvalidArgument);

    auto actor = world.SpawnActor<AnchorActor>();
    REQUIRE(actor);
    const ObjectHandle root = fixture.AddScene(actor.Value(), At(5.0, 0.0, 0.0));
    const ObjectHandle child = fixture.AddScene(actor.Value(), At(0.0, 1.0, 0.0));
    const ObjectHandle other = fixture.AddScene(actor.Value(), Transform::Identity());
    REQUIRE(!root.IsNull() && !child.IsNull() && !other.IsNull());
    REQUIRE(world.With<SceneComponent>(
        child, [&](SceneComponent& value) noexcept { return value.AttachTo(root); }));
    CHECK(world.GetComponentAnchorFrame(root).Error() == ErrorCode::NotFound);

    REQUIRE(world.SetComponentAnchor(root, At(0.0, 0.0, 50.0), frame.Value()));
    auto anchor = world.GetComponentAnchor(root);
    REQUIRE(anchor);
    CHECK(NearVector(anchor.Value().translation, 0.0, 0.0, 50.0));
    auto stored = world.GetComponentAnchorFrame(root);
    REQUIRE(stored);
    CHECK(!stored.Value().identity);
    // root: (5, 0, 0) → yaw 90 (0, 5, 0) + (10, 0, 0) → scale (20, 5, 0) + (100, 0, 0) → + (0, 0,
    // 50).
    CHECK(NearVector(fixture.WorldOf(root).translation, 120.0, 5.0, 50.0));
    // child: (0, 1, 0) → yaw 90 (−1, 0, 0) → scale (−2, 0, 0) → + root.
    CHECK(NearVector(fixture.WorldOf(child).translation, 118.0, 5.0, 50.0));
    CHECK(NearVector(fixture.ScaleOf(child), 2.0, 1.0, 1.0));
    CHECK(
        NearVector(fixture.QuaternionOf(child).RotateVector(Vec3d(1.0, 0.0, 0.0)), 0.0, 1.0, 0.0));

    // 앵커만 바꾸면 frame은 남는다.
    REQUIRE(world.SetComponentAnchor(root, At(0.0, 0.0, 70.0)));
    CHECK(NearVector(fixture.WorldOf(root).translation, 120.0, 5.0, 70.0));
    CHECK(world.GetComponentAnchorFrame(root));

    // shear frame: 월드 행렬 = 상대 × frame × 앵커 그대로.
    Transform tilted = inner;
    tilted.rotation = Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), 0.7).Value();
    const Transform shearChain[] = {tilted, outer};
    auto shear = MakeComponentAnchorFrame(shearChain);
    REQUIRE(shear);
    REQUIRE(world.SetComponentAnchor(root, At(0.0, 0.0, 50.0), shear.Value()));
    auto exact = world.With<SceneComponent>(root, [&](SceneComponent& value) noexcept {
        const Mat4d expected =
            At(5.0, 0.0, 0.0).ToMatrix() * shear.Value().matrix * At(0.0, 0.0, 50.0).ToMatrix();
        const Mat4d actual = value.WorldMatrix();
        bool same = true;
        for (usize index = 0; index < 16; ++index) {
            same = same && Near(actual.m[index], expected.m[index]);
        }

        return same;
    });
    REQUIRE(exact);
    CHECK(exact.Value());

    // 항등 frame을 두면 frame이 지워진다.
    REQUIRE(world.SetComponentAnchor(root, At(0.0, 0.0, 50.0), ComponentAnchorFrame{}));
    auto plain = world.GetComponentAnchorFrame(root);
    REQUIRE(plain);
    CHECK(plain.Value().identity);
    CHECK(NearVector(fixture.WorldOf(root).translation, 5.0, 0.0, 50.0));

    // ClearComponentAnchor는 frame도 지운다.
    REQUIRE(world.SetComponentAnchor(root, At(0.0, 0.0, 50.0), frame.Value()));
    REQUIRE(world.ClearComponentAnchor(root));
    CHECK(world.GetComponentAnchorFrame(root).Error() == ErrorCode::NotFound);
    CHECK(NearVector(fixture.WorldOf(root).translation, 5.0, 0.0, 0.0));
    REQUIRE(world.SetComponentAnchor(root, At(0.0, 0.0, 50.0)));
    auto cleared = world.GetComponentAnchorFrame(root);
    REQUIRE(cleared);
    CHECK(cleared.Value().identity);

    // AttachTo는 앵커와 frame을 지운다.
    REQUIRE(world.SetComponentAnchor(root, At(0.0, 0.0, 50.0), frame.Value()));
    REQUIRE(world.With<SceneComponent>(
        root, [&](SceneComponent& value) noexcept { return value.AttachTo(other); }));
    CHECK(world.GetComponentAnchorFrame(root).Error() == ErrorCode::NotFound);
    CHECK(NearVector(fixture.WorldOf(root).translation, 5.0, 0.0, 0.0));
    REQUIRE(world.Shutdown());
}

// frame 판 SetComponentAnchor의 실패는 frame을 앞 상태로 둔다: 무효 앵커로 실패하면 있던 frame
// (항등 frame으로 바꾸려던 경우도, 다른 frame으로 바꾸려던 경우도)이 그대로이고, 시작한 게임
// World의 Static은 frame 없이 NotFound 그대로다. frame을 가진 component를 파괴·GC한 뒤 같은 slot을
// 다시 쓴 component에는 frame이 없다.
TEST(ComponentAnchor_FrameRollbackAndSlotReuse) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const Transform inner(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion(), Vec3d(10.0, 0.0, 0.0),
                          Vec3d::One());
    const Transform outer(Quatd::Identity(), Vec3d(100.0, 0.0, 0.0), Vec3d(2.0, 1.0, 1.0));
    const Transform chain[] = {inner, outer};
    auto frame = MakeComponentAnchorFrame(chain);
    REQUIRE(frame);
    const Transform otherChain[] = {outer};
    auto otherFrame = MakeComponentAnchorFrame(otherChain);
    REQUIRE(otherFrame);

    auto actor = world.SpawnActor<AnchorActor>();
    REQUIRE(actor);
    const ObjectHandle scene = fixture.AddScene(actor.Value(), At(5.0, 0.0, 0.0));
    REQUIRE(!scene.IsNull());
    REQUIRE(world.SetComponentAnchor(scene, At(0.0, 0.0, 50.0), frame.Value()));
    const Vec3d anchoredAt = fixture.WorldOf(scene).translation;
    CHECK(NearVector(anchoredAt, 120.0, 5.0, 50.0));

    Transform invalid;
    invalid.rotation = Quatd(0.0, 0.0, 0.0, 0.0);
    CHECK(world.SetComponentAnchor(scene, invalid, ComponentAnchorFrame{}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(world.SetComponentAnchor(scene, invalid, otherFrame.Value()).Error() ==
          ErrorCode::InvalidArgument);
    auto kept = world.GetComponentAnchorFrame(scene);
    REQUIRE(kept);
    CHECK(!kept.Value().identity);
    bool sameMatrix = true;
    for (usize index = 0; index < 16; ++index) {
        sameMatrix = sameMatrix && kept.Value().matrix.m[index] == frame.Value().matrix.m[index];
    }

    CHECK(sameMatrix);
    CHECK(NearVector(fixture.WorldOf(scene).translation, anchoredAt.x, anchoredAt.y, anchoredAt.z));

    // 시작한 게임 World의 Static: 거부되고 frame도 앵커도 없다.
    auto staticScene = world.AddComponent<SceneComponent>(actor.Value());
    REQUIRE(staticScene);
    REQUIRE(world.With<SceneComponent>(staticScene.Value(), [](SceneComponent& value) noexcept {
        value.SetMobility(ComponentMobility::Static);
    }));
    CHECK(world.SetComponentAnchor(staticScene.Value(), At(1.0, 0.0, 0.0), frame.Value()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(world.GetComponentAnchorFrame(staticScene.Value()).Error() == ErrorCode::NotFound);

    // 파괴·GC 뒤 같은 slot을 다시 쓴 component에는 frame이 없다.
    REQUIRE(world.DestroyComponent(scene));
    REQUIRE(fixture.Frame());
    // 전체 수집 뒤 회수 프레임이 slot을 free 목록에 돌려준다.
    world.RequestFullCollection();
    REQUIRE(fixture.Frame());
    REQUIRE(fixture.Frame());
    // slot을 다시 쓸 때까지 component를 더한다(재사용 차례는 registry 몫이라 정하지 않는다).
    constexpr usize MaxReuseAttempts = 256;
    ObjectHandle reused;
    for (usize attempt = 0; attempt < MaxReuseAttempts && reused.IsNull(); ++attempt) {
        const ObjectHandle added = fixture.AddScene(actor.Value(), At(5.0, 0.0, 0.0));
        REQUIRE(!added.IsNull());
        if (added.slot == scene.slot) {
            reused = added;
        }
    }

    REQUIRE(!reused.IsNull());
    CHECK(world.GetComponentAnchorFrame(reused).Error() == ErrorCode::NotFound);
    REQUIRE(world.SetComponentAnchor(reused, At(0.0, 0.0, 50.0)));
    auto fresh = world.GetComponentAnchorFrame(reused);
    REQUIRE(fresh);
    CHECK(fresh.Value().identity);
    CHECK(NearVector(fixture.WorldOf(reused).translation, 5.0, 0.0, 50.0));
    REQUIRE(world.Shutdown());
}

// SetWorldTransform은 위치, 회전, scale을 한 번에 정한다. 월드의 값이 준 것과 같고 통지는 한
// 번이다.
TEST(ComponentAnchor_SetWorldTransformMatchesTheTarget) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<AnchorActor>();
    REQUIRE(actor);
    const Quatd yaw90 = Rotator<double>(0.0, 90.0, 0.0).ToQuaternion();
    const ObjectHandle parent = fixture.AddScene(
        actor.Value(), Transform(yaw90, Vec3d(10.0, 0.0, 0.0), Vec3d(2.0, 4.0, 1.0)));
    const ObjectHandle child =
        fixture.AddScene<AnchorCountingScene>(actor.Value(), Transform::Identity());
    REQUIRE(!parent.IsNull() && !child.IsNull());
    const auto on = [&](auto&& change) noexcept {
        CHECK(world.With<AnchorCountingScene>(child, change));
    };
    // 부모가 없으면 준 값이 곧 상대 값이다.
    const Transform target(yaw90, Vec3d(10.0, 100.0, 0.0), Vec3d(6.0, -8.0, 3.0));
    on([&](AnchorCountingScene& value) noexcept {
        CHECK(value.SetWorldTransform(target));
        CHECK(NearVector(value.RelativeTransform().translation, 10.0, 100.0, 0.0));
        CHECK(NearVector(value.RelativeTransform().scale, 6.0, -8.0, 3.0));
        CHECK(value.AttachTo(parent, AttachmentRules::KeepRelativeTransform()));
    });
    on([&](AnchorCountingScene& value) noexcept {
        const uint32 before = value.updateCount;
        CHECK(value.SetWorldTransform(target));
        CHECK(value.updateCount == before + 1);
        // 부모 frame의 역이다: (0, 100, 0)을 yaw -90으로 (100, 0, 0), 축마다 (2, 4, 1)로 나눈다.
        const Transform relative = value.RelativeTransform();
        CHECK(NearVector(relative.translation, 50.0, 0.0, 0.0));
        CHECK(NearVector(relative.rotation.RotateVector(Vec3d(1.0, 0.0, 0.0)), 1.0, 0.0, 0.0));
        CHECK(NearVector(relative.scale, 3.0, -2.0, 3.0));
        CHECK(NearVector(value.WorldScale3D(), 6.0, -8.0, 3.0));
        CHECK(NearVector(value.WorldLocation(), 10.0, 100.0, 0.0));
        // 절대 scale은 준 값 그대로다.
        CHECK(value.SetAbsolute(false, false, true));
        CHECK(value.SetWorldTransform(target));
        CHECK(NearVector(value.RelativeTransform().scale, 6.0, -8.0, 3.0));
        CHECK(NearVector(value.WorldScale3D(), 6.0, -8.0, 3.0));
        CHECK(value.SetAbsolute(false, false, false));
    });
    // 앵커도 부모 frame에 든다.
    REQUIRE(world.SetComponentAnchor(child, UniformAnchor()));
    on([&](AnchorCountingScene& value) noexcept {
        CHECK(value.SetWorldTransform(target));
        CHECK(NearVector(value.RelativeTransform().scale, 1.5, -1.0, 1.5));
        CHECK(NearVector(value.WorldScale3D(), 6.0, -8.0, 3.0));
        CHECK(NearVector(value.WorldLocation(), 10.0, 100.0, 0.0));
        const Vec3d forward = value.WorldQuaternion().RotateVector(Vec3d(1.0, 0.0, 0.0));
        CHECK(NearVector(forward, 0.0, 1.0, 0.0));
    });
    REQUIRE(world.Shutdown());
}

// 비균일 scale 아래에서 돌아간 자리는 성분마다 맞춘다. 행렬까지 같은 상대 변환은 없다.
TEST(ComponentAnchor_SetWorldTransformAllowsShear) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<AnchorActor>();
    REQUIRE(actor);
    const ObjectHandle parent = fixture.AddScene(
        actor.Value(), Transform(Quatd::Identity(), Vec3d(10.0, 0.0, 0.0), Vec3d(2.0, 4.0, 1.0)));
    const ObjectHandle child =
        fixture.AddScene<AnchorCountingScene>(actor.Value(), Transform::Identity());
    REQUIRE(!parent.IsNull() && !child.IsNull());
    const Transform target(Rotator<double>(0.0, 45.0, 0.0).ToQuaternion(), Vec3d(30.0, 40.0, 5.0),
                           Vec3d(6.0, 8.0, 3.0));
    CHECK(world.With<AnchorCountingScene>(child, [&](AnchorCountingScene& value) noexcept {
        CHECK(value.AttachTo(parent, AttachmentRules::KeepRelativeTransform()));
        const auto exact = value.TryRelativeTransformForWorld(target);
        CHECK(!exact && exact.Error() == ErrorCode::Unsupported);
        CHECK(value.SetWorldTransform(target));
        CHECK(NearVector(value.RelativeTransform().translation, 10.0, 10.0, 5.0));
        CHECK(NearVector(value.RelativeTransform().scale, 3.0, 2.0, 3.0));
        CHECK(NearVector(value.WorldLocation(), 30.0, 40.0, 5.0));
        CHECK(NearVector(value.WorldScale3D(), 6.0, 8.0, 3.0));
        const Vec3d forward = value.WorldQuaternion().RotateVector(Vec3d(1.0, 0.0, 0.0));
        CHECK(NearVector(forward, math::Sqrt(0.5), math::Sqrt(0.5), 0.0));
    }));
    REQUIRE(world.Shutdown());
}

// 정할 수 없는 값이면 아무것도 바뀌지 않는다.
TEST(ComponentAnchor_SetWorldTransformKeepsThePlaceOnFailure) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<AnchorActor>();
    REQUIRE(actor);
    const ObjectHandle parent = fixture.AddScene(actor.Value(), At(10.0, 0.0, 0.0));
    const ObjectHandle child =
        fixture.AddScene<AnchorCountingScene>(actor.Value(), At(1.0, 2.0, 3.0));
    REQUIRE(!parent.IsNull() && !child.IsNull());
    REQUIRE(world.With<SceneComponent>(child, [&](SceneComponent& value) noexcept {
        return value.AttachTo(parent, AttachmentRules::KeepRelativeTransform());
    }));
    const auto refuses = [&](const Transform& target) noexcept {
        CHECK(world.With<AnchorCountingScene>(child, [&](AnchorCountingScene& value) noexcept {
            const uint32 before = value.updateCount;
            const auto placed = value.SetWorldTransform(target);
            CHECK(!placed && placed.Error() == ErrorCode::InvalidArgument);
            CHECK(value.updateCount == before);
            CHECK(value.RelativeTransform().translation == Vec3d(1.0, 2.0, 3.0));
            CHECK(value.RelativeTransform().scale == Vec3d::One());
        }));
    };
    Transform target = At(5.0, 5.0, 5.0);
    target.scale.y = NAN;
    refuses(target);
    refuses(At(INFINITY, 0.0, 0.0));
    target = At(5.0, 5.0, 5.0);
    target.rotation = Quatd(0.0, 0.0, 0.0, 0.0);
    refuses(target);
    // 위치가 절대 값이어도 부모의 scale이 0이면 scale을 정할 수 없다.
    CHECK(world.With<SceneComponent>(child, [](SceneComponent& value) noexcept {
        return value.SetAbsolute(true, false, false);
    }));
    CHECK(world.With<SceneComponent>(parent, [](SceneComponent& value) noexcept {
        return value.SetRelativeScale(Vec3d(1.0, 0.0, 1.0));
    }));
    refuses(At(5.0, 5.0, 5.0));
    CHECK(world.With<SceneComponent>(parent, [](SceneComponent& value) noexcept {
        return value.SetRelativeScale(Vec3d::One());
    }));
    // 시작한 게임의 Static은 움직이지 않는다.
    CHECK(world.With<SceneComponent>(child, [](SceneComponent& value) noexcept {
        value.SetMobility(ComponentMobility::Static);
    }));
    refuses(At(5.0, 5.0, 5.0));
    REQUIRE(world.Shutdown());
}

} // namespace world_component_anchor_tests_file

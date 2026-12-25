#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Movement/IRootMotionProvider.generated.h>
#include <World/Movement/RootMotionMove.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/RootMotionFixture.generated.h>
#include <WorldTestFixtures/RootMotionFixture.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// root motion을 주는 컴포넌트 찾기와 World 공간으로 바꾸기의 시험이다(Docs/Design/
// AnimationComposition 8.3.1절).
namespace rocks::test {
namespace world_root_motion_tests_file {

using world_fixture::RootMotionFixture;

constexpr double Tolerance = 1.0e-4;

bool NearVector(const Vec3d& value, const Vec3d& expected) noexcept {
    return math::Abs(value.x - expected.x) <= Tolerance &&
           math::Abs(value.y - expected.y) <= Tolerance &&
           math::Abs(value.z - expected.z) <= Tolerance;
}

Quatd Yaw(double degrees) noexcept {
    return Rotator<double>(0.0, degrees, 0.0).ToQuaternion();
}

Transform3f Motion(const Vec3& translation, float yawDegrees = 0.0f) noexcept {
    Transform3f motion = Transform3f::Identity();
    motion.translation = translation;
    motion.rotation =
        Quat::FromUnitAxisAngle(Vec3(0.0f, 0.0f, 1.0f), math::DegreesToRadians(yawDegrees));
    return motion;
}

class PlainActor final : public Actor {
    ROCKS_NATIVE_TYPE(PlainActor, Actor, 0x51d3f0a68b7c42e9ull, 0xb60e94c7d12f583aull)

public:
    explicit PlainActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

struct Rig {
    Rig() noexcept : types(allocator), modules(types, allocator) {
        ready = RegisterWorldTypes(modules).IsOk() &&
                generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        auto registered = RegisterNativeClass<PlainActor>(types);
        if (registered) {
            token = registered.Value();
        }

        WorldDesc desc;
        desc.name = "RootMotion";
        desc.context = {0x524f4f54ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        ready = ready && registered.IsOk() && created.IsOk();
        if (!ready) {
            return;
        }

        world = Move(created.Value());
        ready = world->Initialize().IsOk();
        auto spawned = world->SpawnActor<PlainActor>(SpawnParams{});
        ready = ready && spawned.IsOk();
        if (ready) {
            actor = spawned.Value();
        }
    }

    ~Rig() {
        world.Reset();
        CHECK(types.Unregister(token).IsOk());
        CHECK(modules.Unregister().IsOk());
    }

    ObjectHandle Add(bool isPlaying) noexcept {
        auto added = world->AddComponent<RootMotionFixture>(actor);
        if (!added) {
            return {};
        }

        SetPlaying(added.Value(), isPlaying);
        return added.Value();
    }

    void SetPlaying(ObjectHandle component, bool isPlaying) noexcept {
        CHECK(world->With<RootMotionFixture>(
            component, [&](RootMotionFixture& value) noexcept { value.isPlaying = isPlaying; }));
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken token{};
    UniquePtr<World> world;
    ObjectHandle actor;
    bool ready = false;
};

// 재생 중인 것 가운데 목록에서 가장 앞의 것이다. before가 있으면 그보다 앞만 본다.
TEST(WorldRootMotion_FindsProvider) {
    Rig rig;
    REQUIRE(rig.ready);
    World& world = *rig.world;
    CHECK(FindRootMotionProvider(world, rig.actor).IsNull());
    CHECK(FindRootMotionProvider(world, {}).IsNull());
    REQUIRE(world.AddComponent<SceneComponent>(rig.actor));
    const ObjectHandle first = rig.Add(false);
    const ObjectHandle second = rig.Add(true);
    const ObjectHandle third = rig.Add(true);
    REQUIRE(!first.IsNull() && !second.IsNull() && !third.IsNull());
    CHECK(FindRootMotionProvider(world, rig.actor) == second);
    CHECK(FindRootMotionProvider(world, rig.actor, third) == second);
    CHECK(FindRootMotionProvider(world, rig.actor, second).IsNull());
    rig.SetPlaying(first, true);
    CHECK(FindRootMotionProvider(world, rig.actor) == first);
    // 파괴를 기다리는 컴포넌트는 건너뛴다.
    REQUIRE(world.DestroyComponent(first));
    CHECK(FindRootMotionProvider(world, rig.actor) == second);
    CHECK(!AdvanceRootMotion(world, first, 1.0));
}

TEST(WorldRootMotion_Advances) {
    Rig rig;
    REQUIRE(rig.ready);
    World& world = *rig.world;
    const ObjectHandle component = rig.Add(true);
    auto plain = world.AddComponent<SceneComponent>(rig.actor);
    REQUIRE(!component.IsNull() && plain);
    CHECK(world.With<RootMotionFixture>(component, [](RootMotionFixture& value) noexcept {
        value.velocity = Vec3(10.0f, 0.0f, 0.0f);
    }));
    const Optional<Transform3f> motion = AdvanceRootMotion(world, component, 0.5);
    REQUIRE(motion);
    CHECK(motion->translation.x == 5.0f);
    CHECK(!AdvanceRootMotion(world, plain.Value(), 0.5));
    CHECK(!AdvanceRootMotion(world, {}, 0.5));
}

// 손으로 구한 값과 비교한다.
TEST(WorldRootMotion_ConvertsToWorld) {
    const Vec3d actorAt(100.0, 50.0, 0.0);
    // 메시가 Actor의 자리에서 90도 돌아 있다: component +X는 World +Y다.
    const Transform actor(Quatd::Identity(), actorAt, Vec3d::One());
    const Transform turned(Yaw(90.0), actorAt, Vec3d::One());
    RootMotionMove move = ConvertRootMotionToWorld(turned, actor, Motion(Vec3(10.0f, 0.0f, 0.0f)));
    CHECK(NearVector(move.translation, Vec3d(0.0, 10.0, 0.0)));
    CHECK(NearVector(move.rotation.RotateVector(Vec3d(1.0, 0.0, 0.0)), Vec3d(1.0, 0.0, 0.0)));

    // component의 scale이 이동에 곱해진다.
    const Transform scaled(Quatd::Identity(), actorAt, Vec3d(2.0, 2.0, 2.0));
    move = ConvertRootMotionToWorld(scaled, actor, Motion(Vec3(10.0f, 0.0f, 5.0f)));
    CHECK(NearVector(move.translation, Vec3d(20.0, 0.0, 10.0)));

    // 메시가 Actor의 앞 100에 있고 제자리에서 90도 돌면, Actor는 메시를 중심으로 돈다.
    const Transform ahead(Quatd::Identity(), actorAt + Vec3d(100.0, 0.0, 0.0), Vec3d::One());
    move = ConvertRootMotionToWorld(ahead, actor, Motion(Vec3::Zero(), 90.0f));
    CHECK(NearVector(move.translation, Vec3d(100.0, -100.0, 0.0)));
    CHECK(NearVector(move.rotation.RotateVector(Vec3d(1.0, 0.0, 0.0)), Vec3d(0.0, 1.0, 0.0)));

    // 회전은 World 축으로 나온다. 옆으로 누운 메시의 Z축 회전은 World의 다른 축 회전이다.
    const Quatd rolled =
        Quatd::FromUnitAxisAngle(Vec3d(1.0, 0.0, 0.0), math::DegreesToRadians(90.0));
    const Transform lying(rolled, actorAt, Vec3d::One());
    move = ConvertRootMotionToWorld(lying, actor, Motion(Vec3::Zero(), 90.0f));
    const Vec3d axis = rolled.RotateVector(Vec3d(0.0, 0.0, 1.0));
    CHECK(NearVector(move.rotation.RotateVector(axis), axis));
    CHECK(NearVector(move.translation, Vec3d()));
}

} // namespace world_root_motion_tests_file
} // namespace rocks::test

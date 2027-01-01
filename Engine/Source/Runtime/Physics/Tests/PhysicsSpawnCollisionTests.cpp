// 막힌 자리에 만드는 규칙의 시험이다(Docs/Design/PhysicsModule 5.7절): 값마다의 결과, 인자와
// 필드의 순서, 보는 때, 편집 World와 재생성하지 않는 편입, 구간째 만들지 않기. prefab·복제·저장은
// 각 모듈의 시험이 본다. World·컴포넌트 공개 API만 쓴다.
#include "PhysicsBodyFixture.h"

#include <Base/InitializerList.h>
#include <Object/ConstructionContext.h>
#include <World/Level.generated.h>
#include <World/WorldCreationPermit.h>
#include <WorldTestFixtures/SpawnCollisionFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

using namespace rocks;
using world_fixture::SpawnCollisionCrate;
namespace physics_spawn_collision_tests_file {

using namespace physics_test_support;

namespace {

constexpr double CrateHalf = SpawnCollisionCrate::HalfSize;
constexpr double WallHalf = 50.0;
constexpr double WallX = 200.0;
// 벽 앞면의 x다.
constexpr double WallFace = WallX - WallHalf;
constexpr double Tall = 500.0;
constexpr double SpotTolerance = 0.5; // cm
// 상자보다 좁은 틈이 있는 곳이다.
constexpr double GapY = 3000.0;

// 세 자리다. 벽은 모두 있다.
constexpr Vec3d FreePlace(0.0, 0.0, 0.0);
// 벽에 5 cm 들어갔다. 앞으로 나올 수 있다.
constexpr Vec3d WallPlace(WallFace - CrateHalf + 5.0, 0.0, 0.0);
constexpr Vec3d WallExit(WallFace - CrateHalf, 0.0, 0.0);
// 뒤의 벽에 더 깊이 들어갔다. 어디로도 나올 수 없다.
constexpr Vec3d GapPlace(WallFace - 0.7 * CrateHalf, GapY, 0.0);

SpawnParams At(const Vec3d& place,
               SpawnCollisionMethod method = SpawnCollisionMethod::Default) noexcept {
    SpawnParams params = SpawnParams::At(Transform(Quatd::Identity(), place, Vec3d::One()));
    params.spawnCollision = method;
    return params;
}

struct SpawnWorld {
    explicit SpawnWorld(bool playing = true, WorldKind kind = WorldKind::Game) noexcept
        : fixture(true, kind) {
        started = fixture.registered &&
                  generated::WorldTestFixtures::RegisterModuleTypes(fixture.modules).IsOk() &&
                  fixture.world && fixture.world->Initialize() &&
                  (!playing || fixture.world->BeginPlay()) && Wall(Vec3d(WallX, 0.0, 0.0)) &&
                  Wall(Vec3d(WallX, GapY, 0.0)) &&
                  Wall(Vec3d(WallFace - CrateHalf - WallHalf, GapY, 0.0));
    }

    World& Get() noexcept {
        return *fixture.world;
    }

    bool Wall(const Vec3d& center) noexcept {
        return !fixture
                    .SpawnShape<BoxComponent>([&](BoxComponent& wall) noexcept {
                        wall.SetMobility(ComponentMobility::Static);
                        (void)wall.SetBoxExtent(Vec3d(WallHalf, Tall, Tall));
                        (void)wall.SetRelativeLocation(center);
                        (void)wall.SetCollisionResponseToAllChannels(CollisionResponse::Block);
                    })
                    .IsNull();
    }

    Vec3d LocationOf(ObjectHandle actor) noexcept {
        const auto root = Get().With<Actor>(
            actor, [](const Actor& value) noexcept { return value.RootComponent(); });
        CHECK(root);
        return root ? fixture.ComponentPose(root.Value()).translation : Vec3d();
    }

    bool IsAt(ObjectHandle actor, const Vec3d& expected) noexcept {
        return (LocationOf(actor) - expected).Length() < SpotTolerance;
    }

    // 공개하지 않은 상자들이다.
    bool Build(Span<RootRef<Object>> out) noexcept {
        auto permit = Get().BeginExternalCreation();
        if (!permit || out.Size() > MaxBatch) {
            return false;
        }

        auto context = permit.Value().CreateContext(fixture.allocator);
        if (!context) {
            return false;
        }

        ObjectHandle roots[MaxBatch];
        for (usize index = 0; index < out.Size(); ++index) {
            auto actor = context.Value()->Create<Actor>(ObjectTypeIdOf<SpawnCollisionCrate>());
            ObjectHandle parts[MaxClassSubobjects];
            if (!actor || !context.Value()->CreateDeclaredSubobjects(actor.Value(), parts)) {
                return false;
            }

            roots[index] = actor.Value();
        }

        return context.Value()->Commit(Span<const ObjectHandle>(roots, out.Size()), out).IsOk();
    }

    static constexpr usize MaxBatch = 2;
    BodyWorldFixture fixture;
    bool started = false;
};

ActorAdoptGroup GroupAt(const Vec3d& place, SpawnCollisionMethod method,
                        uint32 actors = 1) noexcept {
    ActorAdoptGroup group;
    group.actorCount = actors;
    group.transformMode = ActorAdoptTransform::Bake;
    group.transform = Transform(Quatd::Identity(), place, Vec3d::One());
    group.spawnCollision = method;
    return group;
}

} // namespace

// 값마다 빈자리, 나올 수 있는 자리, 나올 수 없는 자리에 만든다. 인자로 주든 필드로 주든 같다.
// 인자가 이기고 필드는 그대로다.
TEST(PhysicsSpawn_FollowsTheMethod) {
    enum class Outcome : uint8 {
        Stays,
        Moves,
        Fails
    };
    struct Row {
        SpawnCollisionMethod method;
        Outcome wall;
        Outcome gap;
    };
    const Row rows[] = {
        // 필드까지 Default면 AlwaysSpawn이다.
        {SpawnCollisionMethod::Default, Outcome::Stays, Outcome::Stays},
        {SpawnCollisionMethod::AlwaysSpawn, Outcome::Stays, Outcome::Stays},
        {SpawnCollisionMethod::AdjustOrSpawn, Outcome::Moves, Outcome::Stays},
        {SpawnCollisionMethod::AdjustOrFail, Outcome::Moves, Outcome::Fails},
        {SpawnCollisionMethod::FailIfBlocked, Outcome::Fails, Outcome::Fails},
    };
    SpawnWorld world;
    REQUIRE(world.started);
    const uint32 bodies = world.fixture.BodyCount();
    for (const Row& row : rows) {
        for (const bool byParam : {false, true}) {
            if (byParam && row.method == SpawnCollisionMethod::Default) {
                continue;
            }

            const Vec3d places[] = {FreePlace, WallPlace, GapPlace};
            const Outcome outcomes[] = {Outcome::Stays, row.wall, row.gap};
            for (usize index = 0; index < 3; ++index) {
                // 인자와 다른 값을 필드에 둔다.
                const SpawnCollisionMethod field =
                    !byParam ? row.method
                             : (row.method == SpawnCollisionMethod::AlwaysSpawn
                                    ? SpawnCollisionMethod::FailIfBlocked
                                    : SpawnCollisionMethod::AlwaysSpawn);
                auto spawned = world.Get().SpawnActorDeferred<SpawnCollisionCrate>(
                    At(places[index], byParam ? row.method : SpawnCollisionMethod::Default));
                REQUIRE(spawned);
                const ObjectHandle crate = spawned.Value();
                REQUIRE(world.Get().With<Actor>(
                    crate, [&](Actor& actor) noexcept { actor.SetSpawnCollision(field); }));
                const auto finished = world.Get().FinishSpawning(crate);
                if (outcomes[index] == Outcome::Fails) {
                    CHECK(!finished && finished.Error() == ErrorCode::NotFound);
                    CHECK(!world.Get().HasActor(crate) || world.Get().IsPendingDestroy(crate));
                } else {
                    REQUIRE(finished);
                    CHECK(world.IsAt(crate,
                                     outcomes[index] == Outcome::Moves ? WallExit : places[index]));
                    const auto kept = world.Get().With<Actor>(
                        crate, [](const Actor& actor) noexcept { return actor.SpawnCollision(); });
                    CHECK(kept && kept.Value() == field);
                    CHECK(world.Get().DestroyActor(crate));
                }

                world.fixture.Step(1);
                CHECK(!world.Get().HasActor(crate));
                CHECK(world.fixture.BodyCount() == bodies);
            }
        }
    }
}

// 옮긴 뒤의 자리를 OnFrameworkPostAwake가 본다. body도 옮겨졌고 속도는 없다. 만들지 않으면 그
// hook은 불리지 않는다.
TEST(PhysicsSpawn_SettlesBeforePostAwake) {
    // BeginPlay 앞에 만들어도 같다.
    for (const bool playing : {false, true}) {
        SpawnWorld world(playing);
        REQUIRE(world.started);
        const auto crate = world.Get().SpawnActor<SpawnCollisionCrate>(At(WallPlace));
        REQUIRE(crate);
        const auto seen = world.Get().With<SpawnCollisionCrate>(
            crate.Value(), [](const SpawnCollisionCrate& value) noexcept {
                return value.postAwakeCalls == 1 &&
                       (value.postAwakeLocation - WallExit).Length() < SpotTolerance;
            });
        CHECK(seen && seen.Value());
        const auto box = world.Get().With<Actor>(
            crate.Value(), [](const Actor& value) noexcept { return value.RootComponent(); });
        REQUIRE(box);
        const BodyKinematics body = world.fixture.Kinematics(box.Value());
        CHECK((body.location - WallExit).Length() < SpotTolerance);
        CHECK(body.linearVelocity == Vec3d());
    }

    SpawnWorld world;
    REQUIRE(world.started);
    const auto refused = world.Get().SpawnActorDeferred<SpawnCollisionCrate>(At(GapPlace));
    REQUIRE(refused);
    CHECK(!world.Get().FinishSpawning(refused.Value()));
    (void)world.Get().With<SpawnCollisionCrate>(
        refused.Value(),
        [](const SpawnCollisionCrate& value) noexcept { CHECK(value.postAwakeCalls == 0); });
}

// 초기화하는 중이라 Static 루트도 옮긴다.
TEST(PhysicsSpawn_MovesStaticRoots) {
    SpawnWorld world;
    REQUIRE(world.started);
    const auto crate = world.Get().SpawnActorDeferred<SpawnCollisionCrate>(At(WallPlace));
    REQUIRE(crate);
    const auto box = world.Get().With<Actor>(
        crate.Value(), [](const Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(box);
    REQUIRE(Apply<SceneComponent>(world.Get(), box.Value(), [](SceneComponent& root) noexcept {
        root.SetMobility(ComponentMobility::Static);
    }));
    REQUIRE(world.Get().FinishSpawning(crate.Value()));
    CHECK(world.IsAt(crate.Value(), WallExit));
}

// 편집 World는 놓은 자리를 지킨다.
TEST(PhysicsSpawn_EditorWorldKeepsThePlace) {
    SpawnWorld world(false, WorldKind::Editor);
    REQUIRE(world.started);
    for (const SpawnCollisionMethod method :
         {SpawnCollisionMethod::Default, SpawnCollisionMethod::FailIfBlocked}) {
        const auto crate = world.Get().SpawnActor<SpawnCollisionCrate>(At(GapPlace, method));
        REQUIRE(crate);
        CHECK(world.IsAt(crate.Value(), GapPlace));
    }
}

// 맵을 채우는 동안은 클래스의 값을 보지 않고, 직접 준 값만 본다.
TEST(PhysicsSpawn_PopulatingKeepsThePlace) {
    SpawnWorld world(false);
    REQUIRE(world.started);
    world.Get().SetPopulating(true);
    const auto kept = world.Get().SpawnActor<SpawnCollisionCrate>(At(WallPlace));
    REQUIRE(kept);
    CHECK(world.IsAt(kept.Value(), WallPlace));
    REQUIRE(world.Get().DestroyActor(kept.Value()));
    const auto moved = world.Get().SpawnActor<SpawnCollisionCrate>(
        At(WallPlace, SpawnCollisionMethod::AdjustOrFail));
    REQUIRE(moved);
    CHECK(world.IsAt(moved.Value(), WallExit));
    world.Get().SetPopulating(false);
    const auto refused = world.Get().SpawnActor<SpawnCollisionCrate>(At(GapPlace));
    CHECK(!refused && refused.Error() == ErrorCode::NotFound);
}

// 파괴를 요청한 것은 프레임이 끝나기 전에도 막지 않는다. 같은 자리에 바로 바꿔 놓을 수 있다.
TEST(PhysicsSpawn_DestroyedActorsDoNotBlock) {
    SpawnWorld world;
    REQUIRE(world.started);
    const auto old = world.Get().SpawnActor<SpawnCollisionCrate>(At(FreePlace));
    REQUIRE(old);
    const auto blocked = world.Get().SpawnActor<SpawnCollisionCrate>(
        At(FreePlace, SpawnCollisionMethod::FailIfBlocked));
    CHECK(!blocked && blocked.Error() == ErrorCode::NotFound);
    REQUIRE(world.Get().DestroyActor(old.Value()));
    for (const SpawnCollisionMethod method :
         {SpawnCollisionMethod::FailIfBlocked, SpawnCollisionMethod::AdjustOrFail}) {
        const auto replaced = world.Get().SpawnActor<SpawnCollisionCrate>(At(FreePlace, method));
        REQUIRE(replaced);
        CHECK(world.IsAt(replaced.Value(), FreePlace));
        REQUIRE(world.Get().DestroyActor(replaced.Value()));
    }
}

// 편입은 구간이 정한 대로만 본다. 아무것도 주지 않으면 클래스의 값과 관계없이 자리를 지킨다.
TEST(PhysicsSpawn_AdoptionFollowsTheGroup) {
    SpawnWorld world;
    REQUIRE(world.started);
    uint64 next = 1;
    const auto adopt = [&](const ActorAdoptGroup& group, ObjectHandle& actor,
                           ActorAdoptFailure& cause, bool deferred = false) noexcept {
        RootRef<Object> held[1];
        if (!world.Build(held)) {
            return Result<ActorAdoption>::Failure(ErrorCode::NotReady);
        }

        actor = held[0].Handle();
        const Guid ids[] = {Guid{0x5350434full, next++}};
        ActorAdoptOptions options;
        options.entityIds = ids;
        options.groups = Span<const ActorAdoptGroup>(&group, 1);
        options.failureCause = &cause;
        options.deferred = deferred;
        return world.Get().AdoptActors(held, options);
    };
    ObjectHandle crate;
    ActorAdoptFailure cause = ActorAdoptFailure::None;

    ActorAdoptGroup plain = GroupAt(GapPlace, SpawnCollisionMethod::AlwaysSpawn);
    plain.spawnCollision = ActorAdoptGroup{}.spawnCollision;
    auto adopted = adopt(plain, crate, cause);
    REQUIRE(adopted);
    CHECK(adopted.Value().failedGroups == 0 && world.IsAt(crate, GapPlace));
    REQUIRE(world.Get().DestroyActor(crate));
    world.fixture.Step(1);

    // 미룬 편입을 FinishSpawning으로 끝내도 자리를 지킨다(복제로 받은 prefab의 길).
    plain.transformMode = ActorAdoptTransform::None;
    adopted = adopt(plain, crate, cause, true);
    REQUIRE(adopted);
    REQUIRE(
        world.Get().SetSpawnTransform(crate, Transform(Quatd::Identity(), GapPlace, Vec3d::One())));
    REQUIRE(world.Get().FinishSpawning(crate));
    CHECK(world.IsAt(crate, GapPlace));
    REQUIRE(world.Get().DestroyActor(crate));
    world.fixture.Step(1);

    // Default는 클래스의 값(AdjustOrFail)이다.
    adopted = adopt(GroupAt(WallPlace, SpawnCollisionMethod::Default), crate, cause);
    REQUIRE(adopted);
    CHECK(adopted.Value().failedGroups == 0 && world.IsAt(crate, WallExit));
    REQUIRE(world.Get().DestroyActor(crate));
    world.fixture.Step(1);

    adopted = adopt(GroupAt(GapPlace, SpawnCollisionMethod::Default), crate, cause);
    REQUIRE(adopted);
    CHECK(adopted.Value().failedGroups == 1 && cause == ActorAdoptFailure::SpawnBlocked);
    CHECK(world.Get().IsPendingDestroy(crate));
    world.fixture.Step(1);

    // 미룬 편입에는 줄 수 없다.
    adopted = adopt(GroupAt(FreePlace, SpawnCollisionMethod::Default), crate, cause, true);
    CHECK(!adopted && adopted.Error() == ErrorCode::InvalidArgument);
}

// 최상위 루트가 여럿이거나 부모에 붙으면 서로의 배치를 지킨다. 직접 정한 값은 받지 않는다.
TEST(PhysicsSpawn_AdoptionKeepsSharedLayouts) {
    SpawnWorld world;
    REQUIRE(world.started);
    const auto holder = world.Get().SpawnActor<SpawnCollisionCrate>(At(FreePlace));
    REQUIRE(holder);
    const auto parent = world.Get().With<Actor>(
        holder.Value(), [](const Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(parent);
    uint64 next = 100;
    for (const bool attached : {false, true}) {
        for (const SpawnCollisionMethod method :
             {SpawnCollisionMethod::Default, SpawnCollisionMethod::AlwaysSpawn,
              SpawnCollisionMethod::AdjustOrSpawn, SpawnCollisionMethod::AdjustOrFail,
              SpawnCollisionMethod::FailIfBlocked}) {
            const uint32 count = attached ? 1 : 2;
            RootRef<Object> held[SpawnWorld::MaxBatch];
            const Span<RootRef<Object>> actors(held, count);
            REQUIRE(world.Build(actors));
            const ObjectHandle first = held[0].Handle();
            const Guid ids[] = {Guid{0x5350434full, next}, Guid{0x5350434full, next + 1}};
            next += 2;
            ActorAdoptGroup group = GroupAt(GapPlace, method, count);
            group.attachParent = attached ? parent.Value() : ObjectHandle{};
            ActorAdoptOptions options;
            options.entityIds = Span<const Guid>(ids, count);
            options.groups = Span<const ActorAdoptGroup>(&group, 1);
            const auto adopted = world.Get().AdoptActors(actors, options);
            const bool accepted = method == SpawnCollisionMethod::Default ||
                                  method == SpawnCollisionMethod::AlwaysSpawn;
            CHECK(adopted.IsOk() == accepted);
            if (!adopted) {
                CHECK(adopted.Error() == ErrorCode::InvalidArgument);
                continue;
            }

            CHECK(adopted.Value().failedGroups == 0 && world.IsAt(first, GapPlace));
            REQUIRE(world.Get().DestroyActor(first));
            world.fixture.Step(1);
        }
    }
}

} // namespace physics_spawn_collision_tests_file

#include "AbilityTestSupport.h"

#include <AbilitiesTestFixtures/TestAbilityOwnerActor.generated.h>
#include <AbilitiesTestFixtures/TestAbilityOwnerActor.h>
#include <Abilities/FindAbilitySystem.h>
#include <Gameplay/FindTagOwner.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>

// Actor에서 능력 컴포넌트와 태그를 찾고, 능력의 Actor를 정하는 시험이다(Docs/Design/Abilities
// 2.2·2.7절).
namespace rocks::test {

namespace find_ability_system_tests_file {

namespace {

using namespace ability_test;
using abilities_fixture::TestAbilityOwnerActor;

constexpr uint64 OtherContext = 0x4f54484552ull; // "OTHER"

template <class T>
ObjectHandle SpawnA(AbilityScene& scene) noexcept {
    auto actor = scene.world->SpawnActor<T>();
    CHECK(actor);
    return actor ? actor.Value() : ObjectHandle{};
}

} // namespace

TEST(FindAbilitySystem_OnTheActor) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    World& world = *scene.world;
    const ObjectHandle plain = scene.Spawn();
    const ObjectHandle actor = scene.Spawn();
    const ObjectHandle component = scene.Give(actor);
    CHECK(FindAbilitySystem(world, actor) == component);
    CHECK(FindAbilitySystem(world, component) == component);
    CHECK(FindTagOwner(world, actor) == component && FindTagOwner(world, component) == component);
    CHECK(FindAbilitySystem(world, plain).IsNull() && FindTagOwner(world, plain).IsNull());
    CHECK(FindAbilitySystem(world, {}).IsNull() && FindTagOwner(world, {}).IsNull());

    // 곧 파괴될 것은 없는 것이다.
    REQUIRE(world.DestroyActor(actor));
    CHECK(FindAbilitySystem(world, actor).IsNull() && FindTagOwner(world, actor).IsNull());
    REQUIRE(scene.Frame());
    CHECK(FindAbilitySystem(world, actor).IsNull() && FindTagOwner(world, actor).IsNull());
}

// 컴포넌트를 바꿔 끼운 프레임에도 새 것을 찾는다.
TEST(FindAbilitySystem_SkipsDyingComponents) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    World& world = *scene.world;
    const ObjectHandle actor = scene.Spawn();
    const ObjectHandle old = scene.Give(actor);
    REQUIRE(world.DestroyComponent(old));
    CHECK(FindAbilitySystem(world, actor).IsNull() && FindTagOwner(world, actor).IsNull());
    CHECK(FindAbilitySystem(world, old).IsNull() && FindTagOwner(world, old).IsNull());
    const ObjectHandle fresh = scene.Give(actor);
    CHECK(FindAbilitySystem(world, actor) == fresh && FindTagOwner(world, actor) == fresh);
}

// 다른 Registry의 문맥 안에서 불러도 답이 같다. 에셋 객체의 콜백이 그런 곳이다.
TEST(FindAbilitySystem_InsideAnotherContext) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    World& world = *scene.world;
    const ObjectHandle driver = scene.Make();
    const ObjectHandle vehicle = SpawnA<TestAbilityOwnerActor>(scene);
    REQUIRE(!vehicle.IsNull());
    scene.Get<TestAbilityOwnerActor>(vehicle).abilities = driver;
    ObjectRegistry other(scene.system, scene.types, ContextId{OtherContext, 1});
    const ObjectAccessScope scope(other.OwnerAccess());
    CHECK(FindAbilitySystem(world, vehicle) == driver);
    CHECK(FindAbilitySystem(world, driver) == driver && FindTagOwner(world, driver) == driver);
}

// 스스로 아는 Actor가 먼저다. 지금 없다고 답하면 자기에게 붙은 것을 찾지 않는다.
TEST(FindAbilitySystem_ActorThatKnows) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    World& world = *scene.world;
    const ObjectHandle driver = scene.Make();
    const ObjectHandle vehicle = SpawnA<TestAbilityOwnerActor>(scene);
    REQUIRE(!vehicle.IsNull());
    const ObjectHandle own = scene.Give(vehicle);
    CHECK(FindAbilitySystem(world, vehicle).IsNull());
    scene.Get<TestAbilityOwnerActor>(vehicle).abilities = driver;
    CHECK(FindAbilitySystem(world, vehicle) == driver);
    CHECK(FindTagOwner(world, vehicle) == own);
}

// 플레이어의 능력은 PlayerState에 있어 Pawn이 바뀌어도 남는다. Pawn에 붙은 것이 있으면 그쪽이다.
TEST(FindAbilitySystem_OnThePlayerState) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    World& world = *scene.world;
    const ObjectHandle controller = SpawnA<PlayerController>(scene);
    const ObjectHandle first = SpawnA<Pawn>(scene);
    const ObjectHandle second = SpawnA<Pawn>(scene);
    REQUIRE(!controller.IsNull() && !first.IsNull() && !second.IsNull());
    const ObjectHandle playerState = scene.Get<PlayerController>(controller).PlayerStateHandle();
    REQUIRE(!playerState.IsNull());
    const auto possess = [&](ObjectHandle pawn) noexcept {
        return world
            .With<PlayerController>(
                controller, [&](PlayerController& value) noexcept { return value.Possess(pawn); })
            .IsOk();
    };
    REQUIRE(possess(first));
    CHECK(FindAbilitySystem(world, first).IsNull() && FindTagOwner(world, first).IsNull());
    const ObjectHandle component = scene.Give(playerState);
    CHECK(FindAbilitySystem(world, first) == component && FindTagOwner(world, first) == component);
    CHECK(FindAbilitySystem(world, second).IsNull());

    REQUIRE(possess(second));
    CHECK(FindAbilitySystem(world, first).IsNull());
    CHECK(FindAbilitySystem(world, second) == component);
    const ObjectHandle own = scene.Give(second);
    CHECK(FindAbilitySystem(world, second) == own && FindTagOwner(world, second) == own);
}

struct HandlePair {
    ObjectHandle from;
    ObjectHandle to;
};

// Actor를 다시 만들면(편집기의 재생성) 능력의 Actor도 새 것을 가리킨다.
TEST(AbilitySystem_ActorsFollowRegeneration) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const ObjectHandle owner = scene.Spawn();
    const ObjectHandle avatar = scene.Spawn();
    const ObjectHandle fresh = scene.Spawn();
    AbilitySystemComponent& abilities = scene.Abilities(scene.Give(scene.Spawn()));
    REQUIRE(abilities.SetActors(owner, avatar));
    const auto remap = [](void* user, ObjectHandle old) noexcept {
        const HandlePair& pair = *static_cast<const HandlePair*>(user);
        return old == pair.from ? pair.to : old;
    };
    HandlePair avatars{avatar, fresh};
    REQUIRE(scene.world->RemapRegeneratedHandles(remap, &avatars));
    CHECK(abilities.OwnerActor() == owner && abilities.AvatarActor() == fresh);
    HandlePair owners{owner, fresh};
    REQUIRE(scene.world->RemapRegeneratedHandles(remap, &owners));
    CHECK(abilities.OwnerActor() == fresh);
}

TEST(AbilitySystem_Actors) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const ObjectHandle owner = scene.Spawn();
    const ObjectHandle avatar = scene.Spawn();
    const ObjectHandle component = scene.Give(owner);
    AbilitySystemComponent& abilities = scene.Abilities(component);
    CHECK(abilities.OwnerActor() == owner && abilities.AvatarActor() == owner);
    CHECK(abilities.AbilitySystemHandle() == component);
    REQUIRE(abilities.SetActors({}, avatar));
    CHECK(abilities.OwnerActor() == owner && abilities.AvatarActor() == avatar);

    // 사라진 몸 대신 다른 Actor로 답하지 않는다.
    REQUIRE(scene.world->DestroyActor(avatar));
    CHECK(abilities.AvatarActor().IsNull());
    CHECK(scene.Frame() && abilities.AvatarActor().IsNull());
    REQUIRE(abilities.SetActors({}, {}));
    CHECK(abilities.AvatarActor() == owner);
}

} // namespace find_ability_system_tests_file

} // namespace rocks::test

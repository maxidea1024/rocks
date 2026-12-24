#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 객체 단위 권한 시험이다(Docs/Design/EngineRuntime 44.9절). 클라이언트 World에서는 복제로 받지
// 않았고 복제 클래스가 섞이지 않은 묶음만 참이다.
namespace rocks::test::world_authority_tests_file {

using world_fixture::DerivedReplicatedActor;
using world_fixture::ReplicatedActor;
using world_fixture::ReplicatedComponent;
using world_fixture::ReplicatedPartActor;

namespace {

constexpr double AuthorityStep = 1.0 / 60.0;

class PlainComponent final : public Component {
    ROCKS_NATIVE_TYPE(PlainComponent, Component, 0x3f81ac5de7204b96ull, 0x91d27c064ef3a85bull)

public:
    using Component::Component;
};

struct AuthorityWorld {
    explicit AuthorityWorld(bool authority) noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        if (registered) {
            auto plain = RegisterNativeClass<PlainComponent>(types);
            registered = plain.IsOk();
            if (registered) {
                token = plain.Value();
            }
        }

        WorldDesc desc;
        desc.name = "Authority";
        desc.context = {0x417574686f726974ull, 1};
        desc.timeStep = {AuthorityStep, 0.25, 8};
        desc.hasAuthority = authority;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~AuthorityWorld() {
        if (world) {
            CHECK(world->Shutdown().IsOk());
        }

        world.Reset();
        if (registered) {
            CHECK(types.Unregister(token).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    bool Ready() noexcept {
        return registered && world && world->Initialize().IsOk() && world->BeginPlay().IsOk();
    }

    bool ActorAuthority(ObjectHandle actor) noexcept {
        auto answer = world->With<Actor>(
            actor, [](const Actor& value) noexcept { return value.HasAuthority(); });
        CHECK(answer);
        CHECK(answer && answer.Value() == world->HasActorAuthority(actor));
        return answer && answer.Value();
    }

    bool ComponentAuthority(ObjectHandle component) noexcept {
        auto answer = world->With<Component>(
            component, [](const Component& value) noexcept { return value.HasAuthority(); });
        CHECK(answer);
        return answer && answer.Value();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken token = {};
    bool registered = false;
    UniquePtr<World> world;
};

} // namespace

TEST(WorldAuthority_AuthorityWorldsOwnEveryActor) {
    AuthorityWorld fixture(true);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto plain = world.SpawnActor<Actor>();
    auto replicated = world.SpawnActor<ReplicatedActor>();
    REQUIRE(plain && replicated);
    CHECK(fixture.ActorAuthority(plain.Value()));
    CHECK(fixture.ActorAuthority(replicated.Value()));
    // 서버에서는 받았다는 표시가 답을 바꾸지 않는다.
    REQUIRE(world.MarkActorReceived(plain.Value()));
    CHECK(fixture.ActorAuthority(plain.Value()));
    CHECK(world.HasActorAuthority(ObjectHandle{}));
}

TEST(WorldAuthority_ReplicatedClassesDoNotCountTheEngineFields) {
    AuthorityWorld fixture(true);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto plain = world.SpawnActor<Actor>();
    auto replicated = world.SpawnActor<ReplicatedActor>();
    auto derived = world.SpawnActor<DerivedReplicatedActor>();
    REQUIRE(plain && replicated && derived);
    auto plainPart = world.AddComponent<PlainComponent>(plain.Value());
    auto replicatedPart = world.AddComponent<ReplicatedComponent>(plain.Value());
    REQUIRE(plainPart && replicatedPart);
    // Actor와 Component 자신의 복제 필드(소유자, 켜짐 등)는 모두가 가지므로 세지 않는다.
    CHECK(!world.IsReplicatedClass(plain.Value()));
    CHECK(!world.IsReplicatedClass(plainPart.Value()));
    CHECK(world.IsReplicatedClass(replicated.Value()));
    CHECK(world.IsReplicatedClass(derived.Value()));
    CHECK(world.IsReplicatedClass(replicatedPart.Value()));
    CHECK(!world.IsReplicatedClass(ObjectHandle{}));
}

TEST(WorldAuthority_ClientsOwnOnlyLocalBundles) {
    AuthorityWorld fixture(false);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto local = world.SpawnActor<Actor>();
    auto replicated = world.SpawnActor<ReplicatedActor>();
    auto derived = world.SpawnActor<DerivedReplicatedActor>();
    REQUIRE(local && replicated && derived);
    auto part = world.AddComponent<PlainComponent>(local.Value());
    REQUIRE(part);
    CHECK(fixture.ActorAuthority(local.Value()) && fixture.ComponentAuthority(part.Value()));
    // 클라이언트가 스스로 만들어도 복제 클래스면 거짓이다.
    CHECK(!fixture.ActorAuthority(replicated.Value()));
    CHECK(!fixture.ActorAuthority(derived.Value()));
    CHECK(!world.HasActorAuthority(ObjectHandle{}));

    // 복제 component를 붙이는 순간 묶음 전체가 거짓이 되고, 떼면 돌아온다.
    auto first = world.AddComponent<ReplicatedComponent>(local.Value());
    auto second = world.AddComponent<ReplicatedComponent>(local.Value());
    REQUIRE(first && second);
    CHECK(!fixture.ActorAuthority(local.Value()) && !fixture.ComponentAuthority(part.Value()));
    CHECK(!fixture.ComponentAuthority(first.Value()));
    REQUIRE(world.DestroyComponent(first.Value()));
    REQUIRE(world.Tick(AuthorityStep));
    CHECK(!fixture.ActorAuthority(local.Value()));
    // World API 밖에서 파괴돼도 같다.
    REQUIRE(world.Objects().RequestDestroy(world.Access(), second.Value()));
    REQUIRE(world.Tick(AuthorityStep));
    REQUIRE(world.Tick(AuthorityStep));
    CHECK(fixture.ActorAuthority(local.Value()) && fixture.ComponentAuthority(part.Value()));

    // 끝내지 않은 component도 붙는 순간부터 센다.
    auto deferred = world.AddComponentDeferred<ReplicatedComponent>(local.Value());
    REQUIRE(deferred);
    CHECK(!fixture.ActorAuthority(local.Value()));
}

TEST(WorldAuthority_DeclaredReplicatedPartsCountFromTheStart) {
    AuthorityWorld fixture(false);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto actor = world.SpawnActorDeferred<ReplicatedPartActor>();
    REQUIRE(actor);
    CHECK(!world.HasActorAuthority(actor.Value()) && !world.IsReplicatedClass(actor.Value()));
    REQUIRE(world.FinishSpawning(actor.Value()));
    CHECK(!fixture.ActorAuthority(actor.Value()));
}

TEST(WorldAuthority_ReceivedActorsNeverHaveIt) {
    AuthorityWorld fixture(false);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto received = world.SpawnActorDeferred<Actor>();
    REQUIRE(received);
    CHECK(world.HasActorAuthority(received.Value()));
    REQUIRE(world.MarkActorReceived(received.Value()));
    CHECK(!world.HasActorAuthority(received.Value()));
    REQUIRE(world.FinishSpawning(received.Value()));
    auto part = world.AddComponent<PlainComponent>(received.Value());
    REQUIRE(part);
    CHECK(!fixture.ActorAuthority(received.Value()) && !fixture.ComponentAuthority(part.Value()));
    CHECK(world.MarkActorReceived(ObjectHandle{}).Error() == ErrorCode::StaleHandle);
}

TEST(WorldAuthority_CleanupHooksSeeTheSameAnswer) {
    AuthorityWorld fixture(false);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    static uint32 asked = 0;
    static uint32 owned = 0;
    asked = owned = 0;
    const auto ask = [](ReplicatedComponent& component) noexcept {
        ++asked;
        owned += component.HasAuthority() ? 1 : 0;
        owned += component.GetWorld().HasActorAuthority(component.GetOwner()) ? 1 : 0;
    };
    // Actor와 함께 없어질 때와 component만 없어질 때다. 먼저 정리된 다른 component가 답을 바꾸지
    // 않는다.
    auto whole = world.SpawnActor<Actor>();
    auto single = world.SpawnActor<Actor>();
    REQUIRE(whole && single);
    auto first = world.AddComponent<ReplicatedComponent>(whole.Value());
    auto second = world.AddComponent<ReplicatedComponent>(whole.Value());
    auto part = world.AddComponent<ReplicatedComponent>(single.Value());
    REQUIRE(first && second && part);
    for (const ObjectHandle component : {first.Value(), second.Value(), part.Value()}) {
        REQUIRE(world.With<ReplicatedComponent>(
            component, [&](ReplicatedComponent& value) noexcept { value.onDestroy = ask; }));
    }

    REQUIRE(world.DestroyActor(whole.Value()));
    REQUIRE(world.DestroyComponent(part.Value()));
    REQUIRE(world.Tick(AuthorityStep));
    CHECK(asked == 3 && owned == 0);
    CHECK(fixture.ActorAuthority(single.Value()));
}

} // namespace rocks::test::world_authority_tests_file

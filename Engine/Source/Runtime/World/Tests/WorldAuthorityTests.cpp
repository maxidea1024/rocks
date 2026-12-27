#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Environment/DecalComponent.generated.h>
#include <World/Environment/DecalComponent.h>
#include <World/Movement/ProjectileMovementComponent.generated.h>
#include <World/Movement/ProjectileMovementComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <World/WorldSettingsValues.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>
#include <WorldTestFixtures/RpcActorFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 객체 단위 권한 시험이다(Docs/Design/EngineRuntime 44.9절). 클라이언트 World에서는 복제로 받지
// 않았고 복제 클래스가 섞이지 않은 묶음만 참이다.
namespace rocks::test::world_authority_tests_file {

using world_fixture::DerivedReplicatedActor;
using world_fixture::ReplicatedActor;
using world_fixture::ReplicatedComponent;
using world_fixture::ReplicatedItem;
using world_fixture::ReplicatedPartActor;
using world_fixture::RpcActor;
using world_fixture::RpcComponent;

namespace {

constexpr double AuthorityStep = 1.0 / 60.0;

class PlainComponent final : public Component {
    ROCKS_NATIVE_TYPE(PlainComponent, Component, 0x3f81ac5de7204b96ull, 0x91d27c064ef3a85bull)

public:
    using Component::Component;
};

// 클래스 기본값이 0.05초 수명인 Actor다.
class ShortLivedActor final : public Actor {
    ROCKS_NATIVE_TYPE(ShortLivedActor, Actor, 0x5be20c94f1a7386dull, 0xa83e6f19c02d57b4ull)

public:
    explicit ShortLivedActor(Allocator& allocator) noexcept : Actor(allocator) {
        CHECK(SetLifeSpan(0.05));
    }
};

struct AuthorityWorld {
    explicit AuthorityWorld(bool authority) noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        if (registered) {
            auto plain = RegisterNativeClass<PlainComponent>(types);
            auto brief = RegisterNativeClass<ShortLivedActor>(types);
            registered = plain && brief;
            if (registered) {
                token = plain.Value();
                shortLived = brief.Value();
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
            CHECK(types.Unregister(shortLived).IsOk());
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

    // root가 location에 있는 Actor다. 받은 것이면 서버가 살려 둔다.
    ObjectHandle Place(const Vec3d& location, bool received) noexcept {
        auto actor = world->SpawnActorDeferred<Actor>();
        CHECK(actor);
        CHECK(!received || world->MarkActorReceived(actor.Value()).IsOk());
        CHECK(world->FinishSpawning(actor.Value()));
        auto root = world->AddComponent<SceneComponent>(actor.Value());
        CHECK(root);
        CHECK(world->With<Actor>(actor.Value(), [&](Actor& value) noexcept {
            return value.SetRootComponent(root.Value());
        }));
        CHECK(world->With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
            return scene.SetRelativeLocation(location);
        }));
        return actor.Value();
    }

    bool IsLive(ObjectHandle actor) const noexcept {
        return world->HasActor(actor) && !world->IsPendingDestroy(actor);
    }

    bool Frames(uint32 count) noexcept {
        bool complete = true;
        for (uint32 frame = 0; frame < count; ++frame) {
            complete = world->Tick(AuthorityStep).IsOk() && complete;
        }

        return complete;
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
    TypeRegistrationToken shortLived = {};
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

// RPC도 두 쪽이 함께 가진 객체라야 닿는다(Docs/Design/GameNetworking 8.13절).
TEST(WorldAuthority_RpcsAloneMakeAReplicatedClass) {
    AuthorityWorld fixture(false);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto actor = world.SpawnActor<RpcActor>();
    auto plain = world.SpawnActor<Actor>();
    REQUIRE(actor && plain);
    CHECK(world.IsReplicatedClass(actor.Value()) && !fixture.ActorAuthority(actor.Value()));
    CHECK(fixture.ActorAuthority(plain.Value()));
    auto part = world.AddComponent<RpcComponent>(plain.Value());
    REQUIRE(part);
    CHECK(world.IsReplicatedClass(part.Value()) && !world.IsReplicatedClass(plain.Value()));
    CHECK(!fixture.ActorAuthority(plain.Value()) && !fixture.ComponentAuthority(part.Value()));
}

// 복제하는 쪽이 붙지 않은 World에서는 역할이 RPC의 갈래를 정한다(8.11절).
TEST(WorldAuthority_TheRoleDecidesWhereRpcsRun) {
    AuthorityWorld fixture(true);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto actor = world.SpawnActor<RpcActor>();
    REQUIRE(actor);
    // 방향마다 하나씩 부르고 본문이 돈 것을 bit로 준다: Server, OwnerClient, AllClients.
    const auto ran = [&]() noexcept {
        auto bits = world.With<RpcActor>(actor.Value(), [](RpcActor& value) noexcept {
            value.uses = value.tells = value.flashes = 0;
            value.SendUse(1);
            value.SendTell(2);
            value.SendFlash();
            CHECK((value.uses <= 1 && value.tells <= 1 && value.flashes <= 1));
            return value.uses | value.tells << 1 | value.flashes << 2;
        });
        CHECK(bits);
        return bits ? bits.Value() : 0U;
    };
    const uint64 before = world.Objects().DroppedRpcs();
    // 혼자 하는 게임은 서버이면서 하나뿐인 클라이언트다.
    CHECK(ran() == 7U);
    world.SetDedicatedServer(true);
    CHECK(ran() == 1U);
    CHECK(world.Objects().DroppedRpcs() == before + 2);
    // 접속하지 않은 클라이언트는 어느 것도 돌리지 않는다. 전용 서버 표시는 뜻이 없다.
    world.SetHasAuthority(false);
    CHECK(ran() == 0U);
    world.SetDedicatedServer(false);
    CHECK(ran() == 0U);
    CHECK(world.Objects().DroppedRpcs() == before + 8);
    world.SetHasAuthority(true);
    CHECK(ran() == 7U);
}

// 만들 때 정한 역할도 같다.
TEST(WorldAuthority_WorldsStartWithTheirRpcRole) {
    AuthorityWorld fixture(false);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto actor = world.SpawnActor<RpcActor>();
    REQUIRE(actor);
    CHECK(world.With<RpcActor>(actor.Value(), [](RpcActor& value) noexcept {
        value.SendUse(1);
        value.SendFlash();
        CHECK((value.uses == 0 && value.flashes == 0));
    }));
    CHECK(world.Objects().DroppedRpcs() == 2);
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

namespace {

constexpr double AuthorityKillZ = -100.0;
const Vec3d BelowKillZ(0.0, 0.0, -500.0);
const Vec3d OutsideTheWorld(HalfWorldMax + 100000.0, 0.0, 0.0);

} // namespace

// 떨어지거나 벗어나도 서버가 살려 둔 Actor는 이쪽이 없애지 않는다. 놓으면 이쪽 규칙을 따른다.
TEST(WorldAuthority_BoundsWaitForTheServer) {
    AuthorityWorld fixture(false);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.WithWorldSettings<WorldSettings>([](WorldSettings& settings) noexcept {
        settings.killZ = AuthorityKillZ;
        settings.enableWorldBoundsChecks = true;
    }));
    world.RefreshWorldSettingsValues();
    const auto check = [&](ObjectHandle actor) noexcept {
        auto still = world.With<Actor>(
            actor, [](Actor& value) noexcept { return value.CheckStillInWorld(); });
        CHECK(still);
        return still && still.Value();
    };
    for (const Vec3d& location : {BelowKillZ, OutsideTheWorld}) {
        const ObjectHandle local = fixture.Place(location, false);
        const ObjectHandle held = fixture.Place(location, true);
        CHECK((!world.IsActorHeldByServer(local) && world.IsActorHeldByServer(held)));
        CHECK((!check(local) && !fixture.IsLive(local)));
        CHECK((check(held) && fixture.IsLive(held) && !world.IsActorHiddenInGame(held)));
        REQUIRE(world.ReleaseReceivedActor(held));
        CHECK((world.IsActorReceived(held) && !world.IsActorHeldByServer(held)));
        CHECK((!check(held) && !fixture.IsLive(held)));
    }

    // 스스로 재는 이동도 같다.
    for (const Vec3d& location : {BelowKillZ, OutsideTheWorld}) {
        const ObjectHandle local = fixture.Place(location, false);
        const ObjectHandle held = fixture.Place(location, true);
        for (const ObjectHandle actor : {local, held}) {
            REQUIRE(world.AddComponent<ProjectileMovementComponent>(actor));
        }

        REQUIRE(fixture.Frames(4));
        CHECK((!fixture.IsLive(local) && fixture.IsLive(held)));
        REQUIRE(world.ReleaseReceivedActor(held));
        REQUIRE(fixture.Frames(4));
        CHECK(!fixture.IsLive(held));
    }
}

// 다 흐려진 데칼은 없어지지만 서버가 살려 둔 Actor는 남는다.
TEST(WorldAuthority_FadedDecalsLeaveTheActorToTheServer) {
    AuthorityWorld fixture(false);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const ObjectHandle local = fixture.Place(Vec3d(), false);
    const ObjectHandle held = fixture.Place(Vec3d(), true);
    const ObjectHandle released = fixture.Place(Vec3d(), true);
    REQUIRE(world.ReleaseReceivedActor(released));
    ObjectHandle decals[3];
    uint32 index = 0;
    for (const ObjectHandle actor : {local, held, released}) {
        auto decal = world.AddComponent<DecalComponent>(actor);
        REQUIRE(decal);
        REQUIRE(world.With<DecalComponent>(decal.Value(), [](DecalComponent& value) noexcept {
            return value.SetFadeOut(0.0f, 0.05f);
        }));
        decals[index++] = decal.Value();
    }

    REQUIRE(fixture.Frames(10));
    CHECK((!fixture.IsLive(local) && fixture.IsLive(held) && !fixture.IsLive(released)));
    for (const ObjectHandle decal : decals) {
        CHECK(!world.GetComponentState(decal));
    }
}

// 엔진이 할 일을 마친 component를 없앨 때도 서버에서 받은 것은 남긴다. 복제 클래스인지가 아니라
// 받았다고 적었는지로 가른다.
TEST(WorldAuthority_FinishedComponentsWaitForTheServer) {
    AuthorityWorld fixture(false);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const ObjectHandle local = fixture.Place(Vec3d(), false);
    const ObjectHandle held = fixture.Place(Vec3d(), true);
    const ObjectHandle released = fixture.Place(Vec3d(), true);
    REQUIRE(world.ReleaseReceivedActor(released));
    for (const ObjectHandle actor : {local, held, released}) {
        auto replicated = world.AddComponent<ReplicatedComponent>(actor);
        auto plain = world.AddComponent<DecalComponent>(actor);
        auto receivedClass = world.AddComponent<ReplicatedComponent>(actor);
        auto receivedPlain = world.AddComponent<DecalComponent>(actor);
        REQUIRE((replicated && plain && receivedClass && receivedPlain));
        const ObjectHandle received[] = {receivedClass.Value(), receivedPlain.Value()};
        const ObjectHandle own[] = {replicated.Value(), plain.Value()};
        for (const ObjectHandle component : received) {
            CHECK(world.SetComponentReceived(component, true).IsOk() == (actor != local));
        }

        for (usize index = 0; index < 2; ++index) {
            CHECK(world.DestroyFinishedComponent(received[index]));
            CHECK(world.DestroyFinishedComponent(own[index]));
        }

        REQUIRE(fixture.Frames(1));
        for (usize index = 0; index < 2; ++index) {
            CHECK(world.GetComponentState(received[index]).IsOk() == (actor == held));
            CHECK(!world.GetComponentState(own[index]));
        }

        // 이제 이쪽 것이라고 적으면 없앤다.
        if (actor == held) {
            CHECK(world.SetComponentReceived(received[0], false));
            CHECK(world.DestroyFinishedComponent(received[0]));
            REQUIRE(fixture.Frames(1));
            CHECK(!world.GetComponentState(received[0]));
        }

        CHECK(fixture.IsLive(actor));
    }

    CHECK(!world.DestroyFinishedComponent(ObjectHandle{}));
}

// 클래스 기본값의 수명도 서버가 놓을 때부터 센다.
TEST(WorldAuthority_DefaultLifeSpansWaitForTheServer) {
    AuthorityWorld fixture(false);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto local = world.SpawnActor<ShortLivedActor>();
    auto held = world.SpawnActorDeferred<ShortLivedActor>();
    REQUIRE((local && held));
    REQUIRE(world.MarkActorReceived(held.Value()));
    REQUIRE(world.FinishSpawning(held.Value()));
    REQUIRE(fixture.Frames(10));
    CHECK((!fixture.IsLive(local.Value()) && fixture.IsLive(held.Value())));
    REQUIRE(world.ReleaseReceivedActor(held.Value()));
    REQUIRE(fixture.Frames(1));
    CHECK(fixture.IsLive(held.Value()));
    REQUIRE(fixture.Frames(10));
    CHECK(!fixture.IsLive(held.Value()));
}

// 생성을 마치지 못한 것만 실패다. 게임이 hook 안에서 없앤 것은 오류를 돌려줘도 실패가 아니다.
TEST(WorldAuthority_FailedActorsAreToldApart) {
    struct Case {
        bool destroys;
        ErrorCode error;
        bool failed;
    };

    for (const Case& given :
         {Case{false, ErrorCode::None, false}, Case{false, ErrorCode::Unsupported, true},
          Case{false, ErrorCode::Destroyed, true}, Case{true, ErrorCode::None, false},
          Case{true, ErrorCode::Unsupported, false}, Case{true, ErrorCode::Destroyed, false}}) {
        AuthorityWorld fixture(true);
        REQUIRE(fixture.Ready());
        World& world = *fixture.world;
        auto actor = world.SpawnActorDeferred<ReplicatedActor>();
        auto owner = world.SpawnActor<Actor>();
        REQUIRE((actor && owner));
        Case asked = given;
        ReplicatedActor::SetAwakeHook(
            [](ReplicatedActor& value, void* user) noexcept {
                const Case& wanted = *static_cast<const Case*>(user);
                CHECK((!wanted.destroys || value.Destroy().IsOk()));
                return wanted.error == ErrorCode::None ? Result<void>::Success()
                                                       : Result<void>::Failure(wanted.error);
            },
            &asked);
        ReplicatedComponent::SetStartHook(
            [](ReplicatedComponent& value, bool awake, void* user) noexcept {
                const Case& wanted = *static_cast<const Case*>(user);
                CHECK((!awake || !wanted.destroys ||
                       value.GetWorld().DestroyComponent(value.Handle()).IsOk()));
                return !awake || wanted.error == ErrorCode::None
                           ? Result<void>::Success()
                           : Result<void>::Failure(wanted.error);
            },
            &asked);
        (void)world.FinishSpawning(actor.Value());
        auto part = world.AddComponentDeferred<ReplicatedComponent>(owner.Value());
        CHECK(part);
        (void)world.FinishAddingComponent(part.Value());
        ReplicatedActor::SetAwakeHook(nullptr, nullptr);
        ReplicatedComponent::SetStartHook(nullptr, nullptr);
        const bool lives = !given.destroys && given.error == ErrorCode::None;
        CHECK(fixture.IsLive(actor.Value()) == lives);
        CHECK(world.DidActorFail(actor.Value()) == given.failed);
        CHECK(world.DidComponentFail(part.Value()) == given.failed);
        CHECK((fixture.IsLive(owner.Value()) && !world.DidActorFail(owner.Value())));
        // 정리가 끝나면 어느 쪽도 아니다.
        REQUIRE(fixture.Frames(3));
        CHECK((!world.DidActorFail(actor.Value()) && !world.DidComponentFail(part.Value())));
        CHECK(!world.DidActorFail(ObjectHandle{}));
    }
}

// Actor와 함께 받은 객체는 살아 있는 받은 Actor 아래에만 생긴다.
TEST(WorldAuthority_ReceivedObjectsNeedALiveActor) {
    AuthorityWorld fixture(false);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const TypeId item = ObjectTypeIdOf<ReplicatedItem>();
    const ObjectHandle actor = fixture.Place(Vec3d(), true);
    auto first = world.NewNetObject(actor, item);
    auto second = world.NewNetObject(actor, item);
    REQUIRE((first && second && first.Value() != second.Value()));
    CHECK((world.HoldsNetObject(actor, first.Value()) &&
           world.HoldsNetObject(actor, second.Value())));
    CHECK(world.DropNetObject(actor, first.Value()));
    CHECK(!world.DropNetObject(actor, first.Value()));
    CHECK((!world.HoldsNetObject(actor, first.Value()) &&
           world.HoldsNetObject(actor, second.Value())));

    CHECK(world.NewNetObject(ObjectHandle{}, item).Error() == ErrorCode::StaleHandle);
    // World의 장부에 들어야 하는 것은 만들지 않는다.
    for (const TypeId type : {ObjectTypeIdOf<Actor>(), ObjectTypeIdOf<ReplicatedActor>(),
                              ObjectTypeIdOf<Component>(), ObjectTypeIdOf<SceneComponent>()}) {
        CHECK(world.NewNetObject(actor, type).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(world.NewNetObject(actor, TypeId{1, 2}).Error() == ErrorCode::NotFound);
    REQUIRE(world.DestroyActor(actor));
    CHECK(world.NewNetObject(actor, item).Error() == ErrorCode::Destroyed);
    REQUIRE(fixture.Frames(3));
    CHECK(world.NewNetObject(actor, item).Error() == ErrorCode::StaleHandle);
    CHECK(!world.DropNetObject(actor, second.Value()));
}

} // namespace rocks::test::world_authority_tests_file

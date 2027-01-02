#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Engine/Engine.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/Player.generated.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <Gameplay/RpcContext.h>
#include <Object/RpcSend.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/RpcActorFixture.generated.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// 도는 RPC의 문맥 시험이다(Docs/Design/GameNetworking 8.12절). 네트워크 없이 돈다. 네트워크로 온
// 호출은 받는 쪽이 하듯 문맥을 직접 세운다.
using namespace rocks;
namespace rpc_context_tests_file {

using world_fixture::RpcActor;
using world_fixture::RpcComponent;
using world_fixture::RpcItem;

namespace {

Result<void> RegisterRpcTypes(TypeRegistry& types) noexcept {
    if (auto actor = GeneratedType<RpcActor>::Register(types); !actor) {
        return Result<void>::Failure(actor.Error());
    }

    if (auto part = GeneratedType<RpcComponent>::Register(types); !part) {
        return Result<void>::Failure(part.Error());
    }

    auto item = GeneratedType<RpcItem>::Register(types);
    return item ? Result<void>::Success() : Result<void>::Failure(item.Error());
}

// 본문 안에서 읽은 문맥이다.
struct Seen {
    static void Hook(Object&, void* user) noexcept {
        static_cast<Seen*>(user)->Read();
    }

    void Read() noexcept {
        const Optional<RpcContext> context = RpcContext::Current();
        ++count;
        found = context.HasValue();
        if (found) {
            caller = context->Caller();
            connection = context->ConnectionId();
            fromNetwork = context->IsFromNetwork();
            serverTick = context->ServerTick();
        }
    }

    uint32 count = 0;
    bool found = false;
    ObjectHandle caller;
    uint32 connection = 0;
    bool fromNetwork = false;
    uint64 serverTick = 0;
};

// 혼자 하는 게임이다. 시작하면서 로그인한 플레이어와 그 PlayerController가 있다.
struct Fixture {
    Fixture() noexcept {
        game.timeStep = {1.0 / 60.0, 0.25, 8};
        game.netMode = NetMode::Standalone;
        game.defaultMap.name = "Arena";
        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = 1.0 / 60.0;
        config.registerTypes = &RegisterRpcTypes;
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
        REQUIRE(madeClient);
        client = Move(madeClient.Value());
        config.client = client.Get();
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        REQUIRE(madeEngine);
        engine = Move(madeEngine.Value());
        REQUIRE(engine->Initialize(config));
        auto current = client->WithInstance([this](GameInstance& instance) noexcept {
            world = instance.CurrentWorld();
            player = instance.LocalPlayerAt(0);
            auto linked = instance.WithPlayer(
                player, [](Player& value) noexcept { return value.PlayerControllerHandle(); });
            controller = linked ? linked.Value() : ObjectHandle{};
        });
        REQUIRE(current);
        REQUIRE((world != nullptr && !player.IsNull() && !controller.IsNull()));
        world_fixture::SetRpcHook(&Seen::Hook, &seen);
    }

    ~Fixture() {
        world_fixture::SetRpcHook(nullptr, nullptr);
        if (engine) {
            CHECK(engine->Shutdown().IsOk());
        }

        engine.Reset();
        client.Reset();
    }

    ObjectHandle Spawn(ObjectHandle owner) noexcept {
        auto actor = world->SpawnActor<RpcActor>();
        CHECK(actor);
        CHECK(world->With<Actor>(actor.Value(),
                                 [owner](Actor& value) noexcept { return value.SetOwner(owner); }));
        return actor.Value();
    }

    // Server RPC를 보내고 본문이 본 부른 사람이다.
    ObjectHandle UseCaller(ObjectHandle actor) noexcept {
        const uint32 before = seen.count;
        seen.found = false;
        CHECK(world->With<RpcActor>(actor, [](RpcActor& value) noexcept { value.SendUse(3); }));
        CHECK((seen.count == before + 1 && seen.found));
        CHECK(!RpcContext::Current().HasValue());
        return seen.caller;
    }

    SystemAllocator allocator;
    GameInstanceConfig game;
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
    World* world = nullptr;
    ObjectHandle player;
    ObjectHandle controller;
    Seen seen;
};

} // namespace

TEST(RpcContext_LocalServerRpcsNameTheOwningPlayer) {
    Fixture fixture;
    World& world = *fixture.world;
    CHECK(!RpcContext::Current().HasValue());
    const ObjectHandle owned = fixture.Spawn(fixture.controller);
    CHECK(fixture.UseCaller(owned) == fixture.player);
    CHECK((!fixture.seen.fromNetwork && fixture.seen.connection == 0));
    CHECK(fixture.seen.serverTick == 0); // 네트워크를 열지 않았다
    CHECK(fixture.UseCaller(fixture.Spawn(owned)) == fixture.player);
    CHECK(fixture.UseCaller(fixture.Spawn({})).IsNull());

    // 소유자를 바꾸면 다음 호출부터 따른다.
    CHECK(world.With<Actor>(owned, [](Actor& value) noexcept { return value.SetOwner({}); }));
    CHECK(fixture.UseCaller(owned).IsNull());
}

// component와 그 안의 객체는 그것을 가진 Actor의 소유자를 따른다.
TEST(RpcContext_PartsFollowTheirActor) {
    Fixture fixture;
    World& world = *fixture.world;
    const ObjectHandle owned = fixture.Spawn(fixture.controller);
    auto part = world.AddComponent<RpcComponent>(owned);
    REQUIRE(part);
    CHECK(world.With<RpcComponent>(part.Value(),
                                   [](RpcComponent& value) noexcept { value.SendPress(); }));
    CHECK((fixture.seen.count == 1 && fixture.seen.found));
    CHECK(fixture.seen.caller == fixture.player);
    for (const ObjectHandle outer : {owned, part.Value()}) {
        auto item = world.Objects().NewObject<RpcItem>(world.Access(), ObjectTypeIdOf<RpcItem>(),
                                                       outer, "Item");
        REQUIRE(item);
        fixture.seen = {};
        CHECK(world.With<RpcItem>(item.Value().Handle(),
                                  [](RpcItem& value) noexcept { value.SendDrop(); }));
        CHECK((fixture.seen.count == 1 && fixture.seen.caller == fixture.player));
    }

    // 아무 Actor에도 들지 않은 객체다.
    auto loose =
        world.Objects().NewObject<RpcItem>(world.Access(), ObjectTypeIdOf<RpcItem>(), {}, "Loose");
    REQUIRE(loose);
    fixture.seen = {};
    CHECK(world.With<RpcItem>(loose.Value().Handle(),
                              [](RpcItem& value) noexcept { value.SendDrop(); }));
    CHECK((fixture.seen.count == 1 && fixture.seen.found && fixture.seen.caller.IsNull()));
}

// 클라이언트로 가는 RPC는 서버가 부른 것이라 부른 플레이어가 없다.
TEST(RpcContext_ClientRpcsHaveNoCaller) {
    Fixture fixture;
    const ObjectHandle owned = fixture.Spawn(fixture.controller);
    CHECK(fixture.world->With<RpcActor>(owned, [&](RpcActor& value) noexcept {
        value.SendTell(1);
        CHECK((fixture.seen.count == 1 && fixture.seen.found && fixture.seen.caller.IsNull()));
        value.SendFlash();
        CHECK((fixture.seen.count == 2 && fixture.seen.found && fixture.seen.caller.IsNull()));
        // 보내는 함수를 거치지 않으면 보통의 함수 호출이다.
        value.Use(1);
        CHECK((fixture.seen.count == 3 && !fixture.seen.found));
    }));
}

// 끝나는 Actor의 마지막 요청도 누구의 것인지 안다.
TEST(RpcContext_EndingActorsKnowTheirPlayer) {
    Fixture fixture;
    World& world = *fixture.world;
    const ObjectHandle owned = fixture.Spawn(fixture.controller);
    CHECK(
        world.With<RpcActor>(owned, [](RpcActor& value) noexcept { value.usesOnDestroy = true; }));
    REQUIRE(world.DestroyActor(owned));
    CHECK(fixture.engine->RunFrame());
    CHECK((fixture.seen.count == 1 && fixture.seen.found));
    CHECK((fixture.seen.caller == fixture.player && !fixture.seen.fromNetwork));
}

TEST(RpcContext_LongAndCircularOwnersEnd) {
    Fixture fixture;
    World& world = *fixture.world;
    // 소유자를 64개까지 거슬러 본다. 보내는 쪽의 소유 연결과 같은 한도다.
    ObjectHandle last = fixture.controller;
    for (uint32 owners = 1; owners <= 64; ++owners) {
        last = fixture.Spawn(last);
    }

    CHECK(fixture.UseCaller(last) == fixture.player);
    CHECK(fixture.UseCaller(fixture.Spawn(last)).IsNull());

    // SetOwner는 고리를 거절하지만, 받는 쪽은 소유자가 하나씩 도착해 잠시 고리일 수 있다. 받을
    // 때처럼 필드에 바로 쓴다.
    const ObjectHandle first = fixture.Spawn({});
    const ObjectHandle second = fixture.Spawn(first);
    auto type = world.Objects().AcquireType(world.Access(), first);
    REQUIRE(type);
    usize ownerField = type.Value().Schema().fields.Size();
    for (uint32 number = 0; number < type.Value().NetFieldCount(); ++number) {
        const usize index = type.Value().NetFieldAt(number);
        const FieldSchema& field = type.Value().Schema().fields[index];
        if (StringView(field.toolName.Data(), field.toolName.Size()) == StringView("owner")) {
            ownerField = index;
        }
    }

    REQUIRE(ownerField != type.Value().Schema().fields.Size());
    const auto write = [&](ObjectHandle owner) noexcept {
        CHECK(world.With<Actor>(first, [&](Actor& value) noexcept {
            const uint8* storage = type.Value().FieldOps(ownerField)->storage(value).Data();
            *reinterpret_cast<WeakObjectRef<Actor>*>(const_cast<uint8*>(storage)) =
                WeakObjectRef<Actor>(owner);
        }));
    };
    write(second);
    CHECK(fixture.UseCaller(first).IsNull());
    write({});
}

// 네트워크로 온 호출은 소유 사슬이 아니라 보낸 접속을 답한다.
TEST(RpcContext_NetworkCallsNameTheConnection) {
    Fixture fixture;
    World& world = *fixture.world;
    const ObjectHandle owned = fixture.Spawn(fixture.controller);
    const ObjectHandle sender{.registry = 9, .slot = 8, .generation = 7};
    detail::RpcCall call;
    call.registry = &world.Objects();
    call.object = owned;
    call.serverTick = 1234;
    call.time = {.tick = 1230, .fraction = 0.5F, .viewTick = 1220, .viewFraction = 0.25F};
    call.fromNetwork = true;
    call.connection = 5;
    call.caller = sender;
    CHECK(world.With<RpcActor>(owned, [&](RpcActor& value) noexcept {
        const detail::RpcScope scope(call);
        value.Use(1);
        CHECK((fixture.seen.found && fixture.seen.fromNetwork));
        CHECK(RpcContext::Current()->Time() == call.time);
        CHECK((fixture.seen.caller == sender && fixture.seen.connection == 5));
        CHECK(fixture.seen.serverTick == 1234);
        // 본문이 부른 RPC는 이쪽이 부른 것이다. 끝나면 바깥 것으로 돌아온다.
        value.SendUse(1);
        CHECK((!fixture.seen.fromNetwork && fixture.seen.caller == fixture.player));
        value.Use(1);
        CHECK((fixture.seen.fromNetwork && fixture.seen.caller == sender));
    }));
    CHECK(!RpcContext::Current().HasValue());
}

} // namespace rpc_context_tests_file

#include "../Private/ReceivedPlayTestAccess.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Engine/Engine.h>
#include <Gameplay/Components/ControllerComponent.generated.h>
#include <Gameplay/Components/ControllerComponent.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Player.generated.h>
#include <Gameplay/PlayerController.generated.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// 접속한 게임이 받은 PlayerController와 LocalPlayer를 잇는
// 시험이다(Docs/Design/GameNetworking 6.66절). 네트워크 없이 돈다. 받는 때와 순서는
// NetClientStartTests가 본다.
using namespace rocks;
namespace received_player_link_tests_file {

namespace {

using detail::ReceivedPlayTestAccess;

using JoinHook = void (*)(GameInstance& game, World& world) noexcept;
using ReceiveHook = void (*)(World& world, ObjectHandle controller) noexcept;

// 알림을 센다. Fixture가 비운다.
struct JoinLog {
    uint32 received = 0;
    uint32 joined = 0;
    ObjectHandle receivedBy;
    ObjectHandle joinedBy;
    ReceiveHook onReceive = nullptr;
    JoinHook onJoin = nullptr;
    // onJoin은 이 Subsystem의 것만 부른다.
    uint32 hookedSubsystem = 0;
    uint32 joinedAt[2] = {};
};

JoinLog joinLog;

class ReceiveProbe final : public ControllerComponent {
    ROCKS_NATIVE_TYPE(ReceiveProbe, ControllerComponent, 0x6d2f90b1c84e7a35ull,
                      0x9be3570d1fa2c684ull)

public:
    explicit ReceiveProbe(Allocator& allocator) noexcept : ControllerComponent(allocator) {
    }

    void OnReceivedPlayer() noexcept override {
        ++joinLog.received;
        joinLog.receivedBy = ControllerHandle();
        CHECK(IsLocalController());
        if (joinLog.onReceive != nullptr) {
            joinLog.onReceive(GetWorld(), ControllerHandle());
        }
    }
};

template <uint32 Index>
class JoinSubsystem final : public GameInstanceSubsystem {
public:
    void OnPlayerJoined(GameInstance& game, World& world,
                        ObjectHandle controller) noexcept override {
        // 둘째는 첫째 다음이다.
        joinLog.joined += Index == 0 ? 1 : 0;
        ++joinLog.joinedAt[Index];
        joinLog.joinedBy = controller;
        if (joinLog.onJoin != nullptr && joinLog.hookedSubsystem == Index) {
            joinLog.onJoin(game, world);
        }
    }
};

const GameInstanceSubsystemType subsystems[] = {
    MakeSubsystemType<GameInstanceSubsystem, JoinSubsystem<0>>("JoinSubsystem"),
    MakeSubsystemType<GameInstanceSubsystem, JoinSubsystem<1>>("LaterJoinSubsystem")};

Result<void> RegisterProbe(TypeRegistry& types) noexcept {
    auto probe = RegisterNativeClass<ReceiveProbe>(types);
    return probe ? Result<void>::Success() : Result<void>::Failure(probe.Error());
}

struct Fixture {
    explicit Fixture(NetMode mode = NetMode::Client) noexcept {
        joinLog = {};
        game.timeStep = {1.0 / 60.0, 0.25, 8};
        game.netMode = mode;
        game.defaultMap.name = "Arena";
        game.subsystems = subsystems;
        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = 1.0 / 60.0;
        config.registerTypes = &RegisterProbe;
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
        REQUIRE(madeClient);
        client = Move(madeClient.Value());
        config.client = client.Get();
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        REQUIRE(madeEngine);
        engine = Move(madeEngine.Value());
        REQUIRE(engine->Initialize(config));
        joinLog = {}; // 권한이 있는 World는 시작하면서 로그인했다
        if (mode == NetMode::Client) {
            Current().GetSubsystem<GameplayWorldSubsystem>()->RequestReplicatedBeginPlay();
            REQUIRE(engine->RunFrame());
            REQUIRE(Current().State() == WorldState::Playing);
        }
    }

    ~Fixture() {
        joinLog = {};
        if (engine) {
            CHECK(engine->Shutdown().IsOk());
        }

        engine.Reset();
        client.Reset();
    }

    template <class Function>
    auto With(Function&& function) noexcept {
        return client->WithInstance(static_cast<Function&&>(function));
    }

    World& Current() noexcept {
        auto world = With([](GameInstance& instance) noexcept {
            return reinterpret_cast<uptr>(instance.CurrentWorld());
        });
        CHECK(world && world.Value() != 0);
        return *reinterpret_cast<World*>(world.Value());
    }

    ErrorCode Link() noexcept {
        World& world = Current();
        return With([&world](GameInstance& instance) noexcept {
                   return instance.LinkReceivedPlayer(world);
               })
            .Error();
    }

    // 서버가 이 번호로 보낸 것처럼 PlayerController를 만들고 시작시킨다.
    ObjectHandle Receive(uint32 serial) noexcept {
        World& world = Current();
        auto controller = world.SpawnActor<PlayerController>();
        const bool made = controller && world.AddComponent<ReceiveProbe>(controller.Value()) &&
                          world.With<PlayerController>(
                              controller.Value(), [serial](PlayerController& value) noexcept {
                                  ReceivedPlayTestAccess::SetSerial(value, serial);
                              });
        CHECK((made && engine->RunFrame()));
        return made ? controller.Value() : ObjectHandle{};
    }

    ObjectHandle Local() noexcept {
        auto player =
            With([](GameInstance& instance) noexcept { return instance.LocalPlayerAt(0); });
        return player ? player.Value() : ObjectHandle{};
    }

    // LocalPlayer가 이어진 PlayerController다.
    ObjectHandle Linked() noexcept {
        const ObjectHandle local = Local();
        auto linked = With([local](GameInstance& instance) noexcept {
            return instance.WithPlayer(
                local, [](Player& value) noexcept { return value.PlayerControllerHandle(); });
        });
        return linked ? linked.Value() : ObjectHandle{};
    }

    ObjectHandle PlayerOf(ObjectHandle controller) noexcept {
        auto player = Current().With<PlayerController>(
            controller, [](PlayerController& value) noexcept { return value.PlayerHandle(); });
        CHECK(player);
        return player ? player.Value() : ObjectHandle{};
    }

    bool RemoveLocal() noexcept {
        const ObjectHandle local = Local();
        return With([local](GameInstance& instance) noexcept {
                   return instance.RemoveLocalPlayer(local);
               })
            .IsOk();
    }

    SystemAllocator allocator;
    GameInstanceConfig game;
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
};

} // namespace

// 둘을 서로 잇고 참가를 한 번 알린다. 다시 불러도 그대로다. 새것이 오면 그것과 잇되 참가는 다시
// 알리지 않는다.
TEST(ReceivedPlayerLink_LinksTheNewestController) {
    Fixture fixture;
    CHECK(fixture.Link() == ErrorCode::NotReady);
    CHECK((joinLog.joined == 0 && fixture.Linked().IsNull()));
    const ObjectHandle first = fixture.Receive(1);
    REQUIRE(fixture.Link() == ErrorCode::None);
    CHECK((fixture.Linked() == first && fixture.PlayerOf(first) == fixture.Local()));
    CHECK((joinLog.received == 1 && joinLog.receivedBy == first));
    CHECK((joinLog.joined == 1 && joinLog.joinedBy == first));
    for (uint32 frame = 0; frame < 3; ++frame) {
        REQUIRE(fixture.engine->RunFrame());
        CHECK(fixture.Link() == ErrorCode::None);
    }

    CHECK((joinLog.received == 1 && joinLog.joined == 1));

    const ObjectHandle second = fixture.Receive(2);
    REQUIRE(fixture.Link() == ErrorCode::None);
    CHECK((fixture.Linked() == second && fixture.PlayerOf(second) == fixture.Local()));
    CHECK(fixture.PlayerOf(first).IsNull());
    CHECK((joinLog.received == 2 && joinLog.receivedBy == second && joinLog.joined == 1));

    // 앞의 것으로 되돌아가지 않는다.
    REQUIRE(fixture.Current().DestroyActor(second));
    CHECK(fixture.Link() == ErrorCode::NotReady);
    REQUIRE(fixture.engine->RunFrame());
    CHECK((fixture.Link() == ErrorCode::NotReady && fixture.PlayerOf(first).IsNull()));
}

// 권한이 있는 World의 플레이어는 LoginPlayer가 잇는다. 이을 사람이 없으면 그렇다고 한다.
TEST(ReceivedPlayerLink_RefusesOtherWorldsAndMissingPlayers) {
    for (const NetMode mode : {NetMode::Standalone, NetMode::DedicatedServer}) {
        Fixture fixture(mode);
        CHECK(fixture.Link() == ErrorCode::InvalidArgument);
    }

    Fixture fixture;
    const ObjectHandle controller = fixture.Receive(1);
    REQUIRE(fixture.RemoveLocal());
    CHECK(fixture.Link() == ErrorCode::NotFound);
    CHECK((joinLog.joined == 0 && fixture.PlayerOf(controller).IsNull()));
}

// 접속은 세션이 끝낸다. LocalPlayer를 빼면 연결만 떼고, 서버의 PlayerController는 그대로 둔다.
TEST(ReceivedPlayerLink_OnlyTheServerRemovesTheController) {
    Fixture fixture;
    const auto logout = [&fixture]() noexcept {
        const ObjectHandle local = fixture.Local();
        return fixture
            .With([local](GameInstance& instance) noexcept { return instance.LogoutPlayer(local); })
            .Error();
    };
    CHECK(logout() == ErrorCode::None); // 아직 이어지지 않았다
    const ObjectHandle controller = fixture.Receive(1);
    REQUIRE(fixture.Link() == ErrorCode::None);
    CHECK((logout() == ErrorCode::PermissionDenied && fixture.Linked() == controller));
    REQUIRE(fixture.RemoveLocal());
    REQUIRE(fixture.engine->RunFrame());
    CHECK((fixture.Current().HasActor(controller) && fixture.PlayerOf(controller).IsNull()));
    CHECK(fixture.Link() == ErrorCode::NotFound);
}

// 참가를 알리는 동안 다시 이으면 Busy다. 그 안에서 이을 사람을 빼면 이어진 것으로 치지 않는다.
TEST(ReceivedPlayerLink_JoinHooksMayChangeThePlayer) {
    Fixture fixture;
    joinLog.onJoin = [](GameInstance& game, World& world) noexcept {
        CHECK(game.LinkReceivedPlayer(world).Error() == ErrorCode::Busy);
    };
    (void)fixture.Receive(1);
    CHECK((fixture.Link() == ErrorCode::None && joinLog.joined == 1));

    Fixture leaving;
    joinLog.onJoin = [](GameInstance& game, World&) noexcept {
        CHECK(game.RemoveLocalPlayer(game.LocalPlayerAt(0)));
    };
    const ObjectHandle controller = leaving.Receive(1);
    CHECK((leaving.Link() == ErrorCode::NotReady && joinLog.joined == 1));
    CHECK((leaving.Link() == ErrorCode::NotFound && leaving.PlayerOf(controller).IsNull()));
}

// 알림이 끝까지 가지 못했으면 남은 Subsystem은 다음에 이은 PlayerController로 받는다. 빠지는
// 것도, 두 번 받는 것도 없다.
TEST(ReceivedPlayerLink_InterruptedJoinsAreFinishedLater) {
    enum class Where : uint8 {
        Component,
        FirstSubsystem,
        LastSubsystem
    };
    for (const Where where : {Where::Component, Where::FirstSubsystem, Where::LastSubsystem}) {
        Fixture fixture;
        if (where == Where::Component) {
            joinLog.onReceive = [](World& world, ObjectHandle controller) noexcept {
                CHECK(world.DestroyActor(controller));
            };
        } else {
            joinLog.hookedSubsystem = where == Where::FirstSubsystem ? 0 : 1;
            joinLog.onJoin = [](GameInstance&, World& world) noexcept {
                CHECK(world.DestroyActor(joinLog.joinedBy));
            };
        }

        (void)fixture.Receive(1);
        CHECK((fixture.Link() == ErrorCode::NotReady && joinLog.received == 1));
        CHECK(joinLog.joinedAt[0] == (where == Where::Component ? 0u : 1u));
        CHECK(joinLog.joinedAt[1] == (where == Where::LastSubsystem ? 1u : 0u));
        joinLog.onReceive = nullptr;
        joinLog.onJoin = nullptr;
        REQUIRE(fixture.engine->RunFrame());
        CHECK(fixture.Link() == ErrorCode::NotReady);

        const ObjectHandle second = fixture.Receive(2);
        CHECK((fixture.Link() == ErrorCode::None && fixture.Linked() == second));
        CHECK((joinLog.received == 2 && joinLog.receivedBy == second));
        CHECK((joinLog.joinedAt[0] == 1 && joinLog.joinedAt[1] == 1));
        CHECK((joinLog.joinedBy == second) == (where != Where::LastSubsystem));
    }
}

// 셀을 읽을 자리는 서버가 정한다.
TEST(ReceivedPlayerLink_StreamingOriginComesFromTheServer) {
    Fixture fixture;
    const ObjectHandle controller = fixture.Receive(1);
    REQUIRE(fixture.Link() == ErrorCode::None);
    CHECK(
        fixture.Current().With<PlayerController>(controller, [](PlayerController& value) noexcept {
            CHECK(value.SetStreamingOrigin(Vec3d(1.0, 2.0, 3.0)).Error() ==
                  ErrorCode::InvalidArgument);
            CHECK(!value.HasStreamingOrigin());
        }));
}

} // namespace received_player_link_tests_file

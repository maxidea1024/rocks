#include "PlayerLogin.h"

#include <Input/InputSettings.h>
#include <Config/CVarCommand.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Optional.h>
#include <Core/ScopeExit.h>
#include <Engine/ClassAssetHolder.h>
#include <Engine/EngineBlockingSection.h>
#include <Engine/PendingClassSource.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/GameInstanceSubsystemCatalog.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/GameState.generated.h>
#include <Gameplay/GameState.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/NetStepSubsystem.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/Player.generated.h>
#include <Gameplay/LocalPlayerSubsystemCatalog.h>
#include <InputActions/ActionNameDictionaryBuilder.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelLoader.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Object/ClassRef.h>
#include <Platform/File.h>
#include <Platform/Fatal.h>
#include <World/DiagnosticText.h>
#include <World/Streaming/WorldStreamingMode.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <World/WorldSubsystemCatalog.h>
#include <World/WorldLog.h>

// GameInstance·GameInstanceClient다(Docs/Design/EngineRuntime 18절).
namespace rocks {

namespace {

// 서버는 원격 플레이어가 어디에 있어도 되게 셀을 모두 읽는다(UE 서버 스트리밍의 기본값 —
// Docs/Design/WorldStreaming 4.9절).
WorldStreamingMode StreamingModeOf(NetMode mode) noexcept {
    switch (mode) {
    case NetMode::DedicatedServer:
        return WorldStreamingMode::AllCellsWithoutClientOnly;
    case NetMode::Standalone:
    case NetMode::Client:
        break;
    }

    return WorldStreamingMode::BySources;
}

// OpenWorld 실패를 단계 이름과 함께 한 번 기록한다.
void LogOpenFailure(StringView map, const char* stage, ErrorCode error) noexcept {
    Log::Error(LogGameplay, "OpenWorld {Map} failed during {Stage}: {Error}", map, stage,
               ErrorCodeName(error));
}

// 액션 이름 사전을 원천 폴더로 빌드한다(Docs/Design/InputActions 8.5절). 원천 오류는 목록을
// 로그에 남기고 InvalidArgument다.
Result<void> BuildActionNameDictionary(Allocator& allocator, const GameInstanceConfig& config,
                                       input::ActionNameDictionary& out) noexcept {
    input::ActionNameDictionaryBuilder builder(allocator);
    platform::FileSystem& files = config.actionNameFiles != nullptr
                                      ? *config.actionNameFiles
                                      : platform::PhysicalFileSystem();
    uint32 fileCount = 0;
    for (const StringView directory : config.actionNameDirectories) {
        uint32 added = 0;
        if (auto read = builder.TryAddDirectory(files, directory, &added); !read) {
            return read;
        }

        fileCount += added;
    }

    StringBuilder<1024> report(allocator);
    if (auto built = builder.TryBuild(out, report); !built) {
        if (built.Error() == ErrorCode::InvalidArgument) {
            Log::Error(LogGameplay, "The action name sources have errors:\n{Report}",
                       report.View());
        } else {
            Log::Error(LogGameplay, "The action name dictionary could not be built: {Error}",
                       ErrorCodeName(built.Error()));
        }

        return built;
    }

    Log::Info(LogGameplay, "Action name dictionary: {Actions} actions from {Files} files",
              out.Count(), fileCount);
    return Result<void>::Success();
}

Result<void> RunDumpFramework(cvar::CommandContext& context) noexcept;

constinit cvar::ConsoleCommand GameDumpFrameworkCommand =
    cvar::Command<&RunDumpFramework>("game.dumpframework")
        .Help("Print the gameplay framework: game instance, local players, controllers, pawns, "
              "director and game state");

Result<void> RunDumpFramework(cvar::CommandContext& context) noexcept {
    GameInstanceClient* client = context.Target<GameInstanceClient>();
    if (client == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    String text(context.GetAllocator());
    if (auto dumped = client->DumpFramework(text); !dumped) {
        return dumped;
    }

    Log::Info(LogGameplay, "{Dump}", text.View());
    return context.Write(text.View());
}

// "타입#slot" 이름표다.
void AppendLabel(World& world, ObjectHandle object, FixedStringBuilder& out) noexcept {
    if (object.IsNull()) {
        (void)out.TryAppend("none");
        return;
    }

    auto named = world.With<Object>(object, [&](Object& value) noexcept {
        const TypeLease type = value.GetType();
        (void)out.TryAppendFormat("{}#{}", type.Name(), object.slot);
    });
    if (!named) {
        (void)out.TryAppendFormat("stale#{}", object.slot);
    }
}

} // namespace

GameInstance::GameInstance(Allocator& allocator) noexcept
    : localPlayers_(allocator), remotePlayers_(allocator), pendingName_(allocator),
      pendingOptions_(allocator) {
}

GameInstance::~GameInstance() noexcept = default;

Result<ObjectHandle> GameInstance::CreateLocalPlayer(int32 controllerId,
                                                     bool spawnPlayerController) noexcept {
    // 전용 서버에는 LocalPlayer가 없다(UE GameInstance.cpp:854–861).
    if (IsDedicatedServer()) {
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    ObjectRegistry& objects = engine_->Objects();
    ObjectAccessScope scope(objects.OwnerAccess());
    for (ObjectHandle existing : localPlayers_.View()) {
        auto same = WithLocalPlayer(existing, [controllerId](LocalPlayer& player) noexcept {
            return player.controllerId_ == controllerId;
        });
        if (same && same.Value()) {
            return Result<ObjectHandle>::Failure(ErrorCode::AlreadyExists);
        }
    }

    const TypeId type = services_->localPlayerType != TypeId{} ? services_->localPlayerType
                                                               : ObjectTypeIdOf<LocalPlayer>();
    auto created = objects.NewObject<LocalPlayer>(objects.OwnerAccess(), type);
    if (!created) {
        return Result<ObjectHandle>::Failure(created.Error());
    }

    // 생성 루트는 목록 간선이 생길 때까지만 쥔다(함수 끝에 놓는다 — 실패하면 엔진 Registry GC가
    // 회수한다).
    RootRef<LocalPlayer> root = Move(created.Value());
    const ObjectHandle handle = root.Handle();
    const ObjectHandle owner = Handle();
    const uint32 index = LocalPlayerCount();
    // UE AddLocalPlayer처럼 목록에 먼저 넣고 Subsystem을 초기화한다(UE PlayerAdded —
    // LocalPlayer.cpp:262).
    if (auto added = objects.AddReference(objects.OwnerAccess(), owner, localPlayers_, handle);
        !added) {
        return Result<ObjectHandle>::Failure(added.Error());
    }

    const Span<const LocalPlayerSubsystemType> types(services_->localPlayerSubsystems.Data(),
                                                     services_->localPlayerSubsystems.Size());
    auto initialized = WithLocalPlayer(handle, [&](LocalPlayer& player) noexcept {
        player.owner_ = owner;
        player.engine_ = engine_;
        player.controllerId_ = controllerId;
        player.index_ = index;
        // 실패하면 묶음이 이미 초기화한 것을 되돌린다.
        return player.subsystems_.Initialize(types, player);
    });
    if (!initialized) {
        auto removed =
            objects.RemoveReferenceAt(objects.OwnerAccess(), owner, localPlayers_, index);
        (void)removed;
        return Result<ObjectHandle>::Failure(initialized.Error());
    }

    // 게임 중 추가면 바로 PlayerController를 만든다(UE SpawnPlayActor). 실패하면 LocalPlayer도
    // 되돌린다(UE RemoveLocalPlayer).
    if (spawnPlayerController && currentWorld_ != nullptr &&
        currentWorld_->State() == WorldState::Playing) {
        bool left = false;
        auto logged = LoginPlayer(*currentWorld_, handle, left);
        if (!logged || left) {
            // hook이 이미 지웠으면 NotFound다.
            auto removed = RemoveLocalPlayer(handle);
            (void)removed;
            return Result<ObjectHandle>::Failure(logged ? ErrorCode::Cancelled : logged.Error());
        }
    }

    return Result<ObjectHandle>::Success(handle);
}

Result<void> GameInstance::SetLocalPlayerInput(ObjectHandle player,
                                               const input::InputState* input) noexcept {
    ObjectHandle controller;
    bool found = false;
    for (ObjectHandle existing : localPlayers_.View()) {
        found = found || existing == player;
    }

    if (!found) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto set = WithLocalPlayer(player, [&](LocalPlayer& local) noexcept {
        local.input_ = input;
        controller = local.playerController_;
    });
    if (!set) {
        return set;
    }

    if (currentWorld_ != nullptr && !controller.IsNull() && currentWorld_->HasActor(controller)) {
        auto changed = currentWorld_->With<PlayerController>(
            controller, [input](PlayerController& value) noexcept { value.SetInputSource(input); });
        (void)changed;
    }

    return Result<void>::Success();
}

Result<void> GameInstance::SetLocalPlayerView(ObjectHandle player,
                                              const PlayerSceneView& view) noexcept {
    const bool valid = view.IsValid();
    auto cleared = ClearLocalPlayerView(player);
    if (!cleared) {
        return cleared;
    }

    if (!valid) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return WithLocalPlayer(player, [&view](LocalPlayer& local) noexcept {
        local.sceneView_ = view;
        local.hasSceneView_ = true;
    });
}

Result<void> GameInstance::ClearLocalPlayerView(ObjectHandle player) noexcept {
    bool found = false;
    for (ObjectHandle existing : localPlayers_.View()) {
        found = found || existing == player;
    }

    if (!found) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return WithLocalPlayer(player,
                           [](LocalPlayer& local) noexcept { local.hasSceneView_ = false; });
}

Result<void> GameInstance::SetGameScreen(const GameScreenState& screen) noexcept {
    const bool placed = screen.mousePosition.HasValue();
    const Vec2 mouse = placed ? screen.mousePosition.Value() : Vec2();
    if (screen.size.x < 0 || screen.size.y < 0 || !math::IsFinite(mouse.x) ||
        !math::IsFinite(mouse.y)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    gameScreen_ = screen;
    if (currentWorld_ == nullptr) {
        return Result<void>::Success();
    }

    for (ObjectHandle player : localPlayers_.View()) {
        ObjectHandle controller;
        (void)WithLocalPlayer(player, [&controller](LocalPlayer& local) noexcept {
            controller = local.playerController_;
        });
        if (!controller.IsNull() && currentWorld_->HasActor(controller)) {
            (void)currentWorld_->With<PlayerController>(
                controller,
                [&screen](PlayerController& value) noexcept { value.SetGameScreen(screen); });
        }
    }

    return Result<void>::Success();
}

Result<void> GameInstance::SetNetMode(NetMode mode) noexcept {
    const auto switchable = [](NetMode value) noexcept {
        return value == NetMode::Standalone || value == NetMode::Client;
    };
    if (!switchable(mode) || !switchable(netMode_)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (modeFixed_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    netMode_ = mode;
    return Result<void>::Success();
}

Result<MapDesc> GameInstance::FindMap(StringView name) const noexcept {
    if (config_->resolveMap != nullptr) {
        return config_->resolveMap(name, config_->resolveMapContext);
    }

    return !name.IsEmpty() && name == config_->defaultMap.name
               ? Result<MapDesc>::Success(config_->defaultMap)
               : Result<MapDesc>::Failure(ErrorCode::NotFound);
}

Result<void> GameInstance::LoginPlayer(ObjectHandle player) noexcept {
    auto exists = WithPlayer(player, [](Player&) noexcept {});
    if (!exists) {
        return exists;
    }

    if (currentWorld_ == nullptr || currentWorld_->State() != WorldState::Playing) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto* gameplay = currentWorld_->GetSubsystem<GameplayWorldSubsystem>();
    if (gameplay == nullptr || gameplay->Director().IsNull()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    bool left = false;
    auto logged = LoginPlayer(*currentWorld_, player, left);
    return logged && left ? Result<void>::Failure(ErrorCode::Cancelled) : Move(logged);
}

Result<bool> GameInstance::JoinSpectator(ObjectHandle player, const Vec3d& location,
                                         const Rotator<double>& rotation) noexcept {
    auto controller = WithLocalPlayer(
        player, [](LocalPlayer& value) noexcept { return value.PlayerControllerHandle(); });
    if (!controller) {
        return Result<bool>::Failure(controller.Error());
    }

    if (currentWorld_ == nullptr || currentWorld_->State() != WorldState::Playing) {
        return Result<bool>::Failure(ErrorCode::NotReady);
    }

    auto* gameplay = currentWorld_->GetSubsystem<GameplayWorldSubsystem>();
    if (gameplay == nullptr || gameplay->Director().IsNull()) {
        return Result<bool>::Failure(ErrorCode::NotReady);
    }

    ++loginDepth_;
    auto joined = currentWorld_->With<GameDirector>(
        gameplay->Director(), [&controller, &location, &rotation](GameDirector& director) noexcept {
            if (!director.MustSpectate(controller.Value())) {
                return false;
            }

            director.StartSpectatorAt(controller.Value(), location, rotation);
            return true;
        });
    --loginDepth_;
    return joined;
}

Result<void> GameInstance::NotifyPlayerStarted(ObjectHandle player) noexcept {
    auto controller =
        WithPlayer(player, [](Player& value) noexcept { return value.playerController_; });
    if (!controller) {
        return Result<void>::Failure(controller.Error());
    }

    World* const world = currentWorld_;
    auto* gameplay = world != nullptr ? world->GetSubsystem<GameplayWorldSubsystem>() : nullptr;
    if (gameplay == nullptr || !world->HasAuthority() ||
        !IsLoggedIn(*world, player, controller.Value())) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    ++loginDepth_;
    auto told = world->With<GameDirector>(
        gameplay->Director(), [started = controller.Value()](GameDirector& value) noexcept {
            value.OnPlayerStarted(started);
        });
    --loginDepth_;
    return told ? Result<void>::Success() : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> GameInstance::LogoutPlayer(ObjectHandle player) noexcept {
    // 끊어도 NetHost가 다시 잇는다. 접속은 세션이 끝낸다.
    if (currentWorld_ != nullptr && !currentWorld_->HasAuthority()) {
        auto linked = WithPlayer(
            player, [](Player& value) noexcept { return !value.playerController_.IsNull(); });
        if (!linked || linked.Value()) {
            return Result<void>::Failure(linked ? ErrorCode::PermissionDenied : linked.Error());
        }
    }

    return DetachPlayer(player);
}

Result<void> GameInstance::DetachPlayer(ObjectHandle player) noexcept {
    ObjectHandle controller;
    ObjectHandle leaving;
    auto unlinked = WithPlayer(player, [&controller, &leaving](Player& value) noexcept {
        if (value.loggingIn_) {
            // 로그인 hook 안이다. 로그인이 끝나는 자리에서 내보낸다.
            value.leaveRequested_ = true;
            leaving = value.playerController_;
            return;
        }

        controller = value.playerController_;
        value.playerController_ = {};
        value.playerState_ = {};
    });
    if (!unlinked) {
        return unlinked;
    }

    if (currentWorld_ != nullptr && !leaving.IsNull()) {
        // 아직 알림을 받지 않은 컴포넌트는 떠나는 플레이어를 만나지 않는다.
        (void)currentWorld_->With<PlayerController>(
            leaving, [](PlayerController& value) noexcept { value.playerLeaving_ = true; });
    }

    if (currentWorld_ == nullptr || controller.IsNull() || !currentWorld_->HasActor(controller)) {
        return Result<void>::Success();
    }

    return RemovePlayerController(*currentWorld_, controller);
}

Result<void> GameInstance::RemovePlayerController(World& world, ObjectHandle controller) noexcept {
    // 끊긴 PlayerController는 Pawn도 지운다(UE RemoveLocalPlayer·PawnLeavingGame — 20.5절). 파괴는
    // 프레임 끝이지만 Logout과 PlayerState 간직은 지금 한다 — 같은 프레임에 다시 들어와도 잇는다.
    auto cleared = world.With<PlayerController>(controller, [](PlayerController& value) noexcept {
        value.ClearPlayer();
        value.LeaveGame(false);
    });
    (void)cleared;
    // 권한이 없는 World의 것은 서버가 없앤다.
    return world.HasAuthority() ? world.DestroyActor(controller) : Result<void>::Success();
}

void GameInstance::PruneRemotePlayers() noexcept {
    usize index = 0;
    while (index < remotePlayers_.Size()) {
        auto linked = WithPlayer(remotePlayers_[index], [](Player& value) noexcept {
            return !value.playerController_.IsNull();
        });
        if (linked && linked.Value()) {
            ++index;
            continue;
        }

        auto removed = remotePlayers_.TryRemoveAt(index);
        (void)removed;
    }
}

void GameInstance::ForgetPlayerControllers() noexcept {
    const auto forget = [](Player& value) noexcept {
        value.playerController_ = {};
        value.playerState_ = {};
    };
    for (ObjectHandle player : localPlayers_.View()) {
        auto cleared = WithPlayer(player, forget);
        (void)cleared;
        // 화면의 시점은 떠나는 World의 것이다. 새 World를 그리면 다시 받는다.
        (void)ClearLocalPlayerView(player);
    }

    for (ObjectHandle player : remotePlayers_) {
        auto cleared = WithPlayer(player, forget);
        (void)cleared;
    }

    remotePlayers_.Clear();
}

Result<void> GameInstance::LoginPlayer(World& world, ObjectHandle player, bool& left) noexcept {
    left = false;
    auto* gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    if (gameplay == nullptr || gameplay->Director().IsNull()) {
        return Result<void>::Success();
    }

    ObjectHandle leaving;
    auto started = WithPlayer(player, [&](Player& value) noexcept -> Result<void> {
        if (value.loggingIn_) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        auto state = world.GetActorState(value.playerController_);
        if (state && state.Value() != ActorState::PendingDestroy) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }

        leaving = state ? value.playerController_ : ObjectHandle{};
        value.playerController_ = {};
        value.playerState_ = {};
        value.loggingIn_ = true;
        value.leaveRequested_ = false;
        return Result<void>::Success();
    });
    if (!started) {
        return started;
    }

    if (!leaving.IsNull()) {
        // 게임이 직접 파괴한 PlayerController의 정리가 아직이다. PlayerState를 이을 수 있게 먼저
        // 내보낸다.
        auto removed = RemovePlayerController(world, leaving);
        (void)removed;
    }

    ObjectHandle controller;
    ++loginDepth_;
    auto logged = RunLogin(world, gameplay->Director(), player, controller);
    --loginDepth_;

    // hook이 LocalPlayer를 지웠으면 Player가 없을 수 있다.
    bool stays = false;
    auto finished = WithPlayer(player, [&stays](Player& value) noexcept {
        stays = !value.leaveRequested_;
        value.loggingIn_ = false;
        value.leaveRequested_ = false;
    });
    if (!logged) {
        return logged;
    }

    if (!finished || !stays) {
        left = true;
        if (finished) {
            return LogoutPlayer(player);
        }

        return world.HasActor(controller) ? RemovePlayerController(world, controller)
                                          : Result<void>::Success();
    }

    // PostLogin이 PlayerController를 파괴했다.
    auto state = world.GetActorState(controller);
    left = !state || state.Value() == ActorState::PendingDestroy;
    return Result<void>::Success();
}

Result<void> GameInstance::RunLogin(World& world, ObjectHandle director, ObjectHandle player,
                                    ObjectHandle& created) noexcept {
    bool local = false;
    String accountId(engine_->GetAllocator());
    String displayName(engine_->GetAllocator());
    // hook이 Player의 값을 바꾸거나 Player를 놓아도 되게 복사해 쓴다.
    auto joined = WithPlayer(player, [&](Player& value) noexcept -> Result<void> {
        local = value.IsLocal();
        const PlayerJoinInfo info = value.JoinInfo();
        if (auto copied = accountId.TryAssign(info.accountId); !copied) {
            return copied;
        }

        return displayName.TryAssign(info.displayName);
    });
    if (joined && !local) {
        PruneRemotePlayers();
        joined = remotePlayers_.TryPushBack(player);
    }

    if (!joined) {
        return joined;
    }

    // 21.2절 8–9단계: Login → 잇기(양방향) → PostLogin(→ RestartPlayer → Possess). 간직해 둔
    // PlayerState가 있으면 그 PlayerController가 잇는다(44.5절).
    detail::PlayerLogin login;
    login.player = player;
    login.accountId = accountId.View();
    login.remote = !local;
    auto controller = world.With<GameDirector>(director, [&](GameDirector& value) noexcept {
        // hook이 다른 사람을 로그인시킬 수 있다.
        detail::PlayerLogin* const outer = value.login_;
        value.login_ = &login;
        auto made = value.Login(player);
        value.login_ = outer;
        if (!made) {
            value.AbandonLogin(login);
        }

        return made;
    });
    if (!controller) {
        return Result<void>::Failure(controller.Error());
    }

    created = controller.Value();
    ObjectHandle playerState;
    auto linked = AttachPlayer(world, player, created);
    if (linked) {
        linked = world.With<PlayerController>(created, [&](PlayerController& value) noexcept {
            playerState = value.PlayerStateHandle();
        });
    }

    if (linked && !playerState.IsNull()) {
        linked = world.With<PlayerState>(playerState, [&](PlayerState& value) noexcept {
            if (auto copied = value.SetAccountId(accountId.View()); !copied) {
                return copied;
            }

            return displayName.IsEmpty() ? Result<void>::Success()
                                         : value.SetPlayerName(displayName.View());
        });
    }

    if (linked) {
        uint32 serial = 0;
        linked = WithPlayer(player, [&](Player& value) noexcept {
            value.playerController_ = controller.Value();
            value.playerState_ = playerState;
            serial = ++value.controllerSerial_;
        });
        (void)world.With<PlayerController>(
            created, [serial](PlayerController& value) noexcept { value.SetPlayerSerial(serial); });
    }

    if (!linked) {
        // 로그인하지 못한 PlayerController를 남기지 않는다.
        login.controller = created;
        auto abandoned = world.With<GameDirector>(
            director, [&login](GameDirector& value) noexcept { value.AbandonLogin(login); });
        (void)abandoned;
        auto destroyed = world.DestroyActor(created);
        (void)destroyed;
        return linked;
    }

    // PostLogin이 Pawn을 만들기 전이다(UE ReceivedPlayer도 SetPlayer 안이다).
    uint32 nextSubsystem = 0;
    NotifyPlayerJoined(world, player, created, nextSubsystem);
    if (currentWorld_ != &world) {
        return Result<void>::Failure(ErrorCode::Cancelled);
    }

    auto entered = world.With<GameDirector>(
        director, [created](GameDirector& value) noexcept { value.PostLogin(created); });
    // 이 기기의 플레이어는 기다릴 것이 없다.
    if (entered && local && IsLoggedIn(world, player, created)) {
        (void)world.With<GameDirector>(
            director, [created](GameDirector& value) noexcept { value.OnPlayerStarted(created); });
    }

    return entered;
}

Result<void> GameInstance::AttachPlayer(World& world, ObjectHandle player,
                                        ObjectHandle controller) noexcept {
    bool local = false;
    auto read = WithPlayer(player, [&](Player& value) noexcept { local = value.IsLocal(); });
    const input::InputState* input = nullptr;
    uint32 gamepad = 0;
    input::InputUserSettings* settings = nullptr;
    if (read && local) {
        read = WithLocalPlayer(player, [&](LocalPlayer& value) noexcept {
            input = value.input_;
            settings = &value.inputSettings_;
            // 패드 번호는 ControllerId다(음수는 0 — Docs/Design/InputActions 5.1절).
            gamepad = value.ControllerId() > 0 ? static_cast<uint32>(value.ControllerId()) : 0;
        });
    }

    if (!read) {
        return read;
    }

    return world.With<PlayerController>(controller, [&](PlayerController& value) noexcept {
        if (local) {
            value.SetPlayer(player, input, gamepad, settings);
            value.SetGameScreen(gameScreen_);
        } else {
            value.SetRemotePlayer(player);
        }
    });
}

void GameInstance::NotifyPlayerJoined(World& world, ObjectHandle player, ObjectHandle controller,
                                      uint32& nextSubsystem) noexcept {
    (void)world.With<PlayerController>(
        controller, [](PlayerController& value) noexcept { value.NotifyReceivedPlayer(); });
    // 앞의 hook이 플레이어를 내보냈거나 World를 없앴으면 알릴 것이 없다.
    while (nextSubsystem < services_->subsystems.Count() && IsLoggedIn(world, player, controller)) {
        services_->subsystems.At(nextSubsystem++)->OnPlayerJoined(*this, world, controller);
    }
}

Result<void> GameInstance::LinkReceivedPlayer(World& world) noexcept {
    auto* gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    if (currentWorld_ != &world || world.HasAuthority() || gameplay == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (loginDepth_ != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (localPlayers_.View().IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 고르는 동안 옛것이 놓는 hook이 돌 수 있다.
    ++loginDepth_;
    gameplay->ChooseReceivedController();
    const ObjectHandle controller = gameplay->ReceivedPlayerController();
    const auto players = localPlayers_.View();
    const ObjectHandle player = players.IsEmpty() ? ObjectHandle{} : players[0];
    ObjectHandle playerState;
    ObjectHandle holder;
    auto linked = world.With<PlayerController>(controller, [&](PlayerController& value) noexcept {
        playerState = value.PlayerStateHandle();
        holder = value.player_;
    });
    bool known = false;
    if (linked) {
        linked = WithPlayer(player, [&](Player& value) noexcept {
            known = value.playerController_ == controller && holder == player;
            value.playerState_ = known ? playerState : value.playerState_;
        });
    }

    if (linked && !known) {
        linked = AttachPlayer(world, player, controller);
        if (linked) {
            linked = WithPlayer(player, [&](Player& value) noexcept {
                value.playerController_ = controller;
                value.playerState_ = playerState;
            });
        }

        if (linked) {
            // 새것에 붙은 컴포넌트는 언제나 처음 받는다. 이미 시작했으면 스스로 받을 때가 지났다.
            uint32 nextSubsystem = gameplay->nextJoinedSubsystem_;
            NotifyPlayerJoined(world, player, controller, nextSubsystem);
            if (currentWorld_ == &world) {
                gameplay->nextJoinedSubsystem_ = nextSubsystem;
            }
        }

        if (linked && IsLoggedIn(world, player, controller)) {
            linked = world.With<PlayerController>(
                controller, [](PlayerController& value) noexcept { value.BeginReplicatedPlay(); });
        }
    }

    --loginDepth_;
    // hook이 둘 가운데 하나를 없앴으면 다음에 다시 잇는다.
    return linked && IsLoggedIn(world, player, controller)
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::NotReady);
}

bool GameInstance::IsLoggedIn(World& world, ObjectHandle player,
                              ObjectHandle playerController) noexcept {
    // 없어진 World는 읽지 않는다.
    if (currentWorld_ != &world || world.IsDestroyRequested(playerController)) {
        return false;
    }

    const auto linked = world.With<PlayerController>(
        playerController, [player](const PlayerController& value) noexcept {
            return value.player_ == player && !value.playerLeaving_;
        });
    return linked && linked.Value();
}

void GameInstance::CleanupPlayers(World& world) noexcept {
    // 21.3절: Pawn을 먼저, 그다음 PlayerController를 대기에 넣는다(UE LoadMap — UnrealEngine.cpp
    // :16245–16250). EndPlay가 넣은 순서대로 정리하므로 Logout이 PlayerController EndPlay 전에
    // 돈다.
    ForgetPlayerControllers();
    auto* gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    if (gameplay == nullptr) {
        return;
    }

    gameplay->closing_ = true;
    // 목록은 정리 hook이 고칠 수 있어 index로 다시 읽는다. World Tick 밖의 파괴는 대기에만 들어가
    // 목록을 바꾸지 않는다(EndPlay가 정리한다).
    for (usize index = 0; index < gameplay->Controllers().Size(); ++index) {
        const ObjectHandle controller = gameplay->Controllers()[index];
        ObjectHandle pawnHandle;
        auto read = world.With<PlayerController>(
            controller, [&](PlayerController& value) noexcept { pawnHandle = value.PawnHandle(); });
        if (!read) {
            // AI Controller는 World EndPlay가 정리한다.
            continue;
        }

        if (!pawnHandle.IsNull()) {
            auto placed = world.With<Pawn>(
                pawnHandle, [](Pawn& value) noexcept { return value.IsPlacedInWorld(); });
            if (placed && !placed.Value()) {
                auto destroyed = world.DestroyActor(pawnHandle);
                (void)destroyed;
            }
        }

        auto destroyed = world.DestroyActor(controller);
        (void)destroyed;
    }
}

void GameInstance::CloseSubsystems(World& world, usize count) noexcept {
    const bool wasOpening = opening_;
    opening_ = true;
    for (usize index = count; index > 0; --index) {
        services_->subsystems.At(index - 1)->OnWorldClosing(*this, world);
    }

    opening_ = wasOpening;
}

Result<void> GameInstance::AttachSubsystems(World& world, const MapDesc& map) noexcept {
    // 게임 World만이다(44.12절 — 편집·미리보기·비활성 World는 부르지 않는다).
    if (world.Kind() != WorldKind::Game && world.Kind() != WorldKind::Tryout) {
        return Result<void>::Success();
    }

    for (usize index = 0; index < services_->subsystems.Count(); ++index) {
        if (auto opened = services_->subsystems.At(index)->OnWorldOpening(*this, world, map);
            !opened) {
            CloseSubsystems(world, index);
            return opened;
        }
    }

    attachedWorld_ = &world;
    return Result<void>::Success();
}

void GameInstance::NotifyWorldEnding(World& world) noexcept {
    // 호스트가 먼저다. 플레이어와 Actor가 모두 남아 있을 때 World에서 쥔 것을 놓는다.
    engine_->AnnounceWorldEnding(world);
    if (attachedWorld_ != &world) {
        return;
    }

    const bool wasOpening = opening_;
    opening_ = true;
    // hook이 World를 파괴하면 붙은 World가 비고 world 참조는 더 쓸 수 없다.
    for (usize index = services_->subsystems.Count(); index > 0 && attachedWorld_ != nullptr;
         --index) {
        services_->subsystems.At(index - 1)->OnWorldEnding(*this, world);
    }

    opening_ = wasOpening;
}

void GameInstance::DetachSubsystems(World& world) noexcept {
    if (attachedWorld_ != &world) {
        return;
    }

    attachedWorld_ = nullptr;
    CloseSubsystems(world, services_->subsystems.Count());
}

void GameInstance::TickSubsystems() noexcept {
    for (usize index = 0; index < services_->subsystems.Count(); ++index) {
        services_->subsystems.At(index)->OnInstanceTick(*this);
    }
}

void GameInstance::RunReplicatedBeginPlay() noexcept {
    World* const world = currentWorld_;
    auto* gameplay = world != nullptr ? world->GetSubsystem<GameplayWorldSubsystem>() : nullptr;
    if (gameplay == nullptr ||
        gameplay->replicatedBeginPlay_ != ReplicatedBeginPlayState::Requested) {
        return;
    }

    // 시작 hook 안의 OpenWorld가 시작 중인 World를 지우지 않게 여는 중으로 둔다.
    opening_ = true;
    // 플레이어 둘레의 셀이 들어온 채로 시작한다(OpenWorldNow와 같다 — Docs/Design/WorldStreaming
    // 4.7.3절).
    const char* stage = "Streaming";
    auto begun = world->BlockTillStreamed(StreamingBlockScope::AllCells);
    if (begun) {
        stage = "ReplicatedBeginPlay";
        begun = world->BeginPlay();
    }

    opening_ = false;
    gameplay->replicatedBeginPlay_ =
        begun ? ReplicatedBeginPlayState::Started : ReplicatedBeginPlayState::Failed;
    if (!begun) {
        LogOpenFailure(world->Name(), stage, begun.Error());
    }
}

Result<void> GameInstance::RemoveLocalPlayer(ObjectHandle player) noexcept {
    const Span<const ObjectHandle> players = localPlayers_.View();
    for (usize index = 0; index < players.Size(); ++index) {
        if (players[index] == player) {
            return RemoveLocalPlayerAt(index);
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> GameInstance::RemoveLocalPlayerAt(usize index) noexcept {
    // UE PlayerRemoved(LocalPlayer.cpp:270)처럼 목록에서 빼기 전에 Subsystem을 정리한다. 정리
    // 중에도 목록·Index는 그대로다.
    ObjectRegistry& objects = engine_->Objects();
    ObjectAccessScope scope(objects.OwnerAccess());
    auto loggedOut = DetachPlayer(localPlayers_.View()[index]);
    (void)loggedOut;

    auto removed = WithLocalPlayer(localPlayers_.View()[index], [](LocalPlayer& player) noexcept {
        player.subsystems_.Deinitialize(player);
    });
    // 간선을 끊으면 LocalPlayer는 엔진 Registry GC가 회수한다. 순서를 지킨다(Index 규칙).
    auto erased = objects.RemoveReferenceAt(objects.OwnerAccess(), Handle(), localPlayers_, index);
    if (!erased) {
        return erased;
    }

    // 뒤 LocalPlayer의 로컬 번호를 앞당긴다.
    const Span<const ObjectHandle> players = localPlayers_.View();
    for (usize later = index; later < players.Size(); ++later) {
        auto renumbered = WithLocalPlayer(players[later], [later](LocalPlayer& player) noexcept {
            player.index_ = static_cast<uint32>(later);
        });
        (void)renumbered;
    }

    return removed;
}

void GameInstance::RemoveAllLocalPlayers() noexcept {
    // 나중에 추가한 것부터 지운다(UE Shutdown — GameInstance.cpp:154–160).
    while (LocalPlayerCount() != 0) {
        const uint32 before = LocalPlayerCount();
        auto removed = RemoveLocalPlayerAt(before - 1);
        (void)removed;
        // 간선을 끊지 못하는 것은 Registry 불변식 위반이다(종료가 멈춘다).
        if (LocalPlayerCount() == before) {
            platform::Fatal("GameInstance could not remove a local player during shutdown");
        }
    }
}

OuterSubsystemLookup GameInstance::SubsystemLookup() const noexcept {
    OuterSubsystemLookup lookup;
    // context는 client가 소유한 묶음이다(GameInstance 객체를 빌리지 않는다 — client는 Engine보다
    // 오래 살므로 World Shutdown까지 유효하다).
    lookup.context = services_;
    lookup.find = [](const void* context, SubsystemKey key) noexcept -> void* {
        // 계층 순서(16.3절·16.7절): GameInstance Subsystem → GameInstance 계약 키(액션 이름 사전) →
        // Engine(EngineSubsystem과 그 계약 키). Subsystem은 각 계층의 Base 포인터를 돌려주고 타입
        // 도우미(GetGameInstanceSubsystem·GetEngineSubsystem)가 되돌린다. 계약 키는 그 키 타입
        // 포인터다(사전은 const로 읽는다). 키는 타입마다 하나라 다른 계층과 겹치지 않는다.
        const auto& services = *static_cast<const detail::GameInstanceServices*>(context);
        if (services.visible) {
            if (GameInstanceSubsystem* found = services.subsystems.Find(key)) {
                return found;
            }

            if (key == SubsystemKeyOf<input::ActionNameDictionary>()) {
                return const_cast<input::ActionNameDictionary*>(&services.actionNames);
            }
        }

        return services.engine->FindOuterObject(key);
    };
    return lookup;
}

Result<void> GameInstance::OpenWorld(const MapDesc& map) noexcept {
    if (opening_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (map.name.IsEmpty() || engine_->State() != EngineState::Running) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 준비한 Level을 편입할 populate가 없으면 열 수 없다(18.5절 — 이전 World를 건드리기 전에 거부).
    if (map.prepare != nullptr && map.populate == nullptr) {
        Log::Error(LogGameplay, "MapDesc {Map} has prepare but no populate to adopt the level",
                   map.name);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 프레임 안(World Tick·loop hook)이나 로그인 hook 안(그 World를 쓰는 중이다)이면 다음
    // OnEngineTick으로 미룬다. OnEngineTick 안과 프레임 밖에서는 바로 연다(World 전환은 프레임
    // 사이에서만 — 18.5절).
    if ((engine_->IsInFrame() && !inEngineTick_) || loginDepth_ != 0) {
        // 둘 다 복사한 뒤에만 바꾼다(앞 요청과 섞이지 않게).
        String name(pendingName_.GetAllocator());
        String options(pendingOptions_.GetAllocator());
        auto copied = name.TryAssign(map.name);
        if (copied) {
            copied = options.TryAssign(map.options);
        }

        if (!copied) {
            return copied;
        }

        pendingName_ = Move(name);
        pendingOptions_ = Move(options);

        if (hasPendingOpen_) {
            Log::Warning(LogGameplay, "OpenWorld {Map} replaces an earlier pending request",
                         map.name);
        }

        pendingMap_ = map;
        pendingMap_.name = pendingName_.View();
        pendingMap_.options = pendingOptions_.View();
        hasPendingOpen_ = true;
        return Result<void>::Success();
    }

    // 바로 여는 요청이 앞서 미룬 요청을 대신한다(마지막 요청만 남는다).
    hasPendingOpen_ = false;
    return OpenWorldNow(map);
}

Result<void> GameInstance::RunPendingOpen() noexcept {
    if (!hasPendingOpen_) {
        return Result<void>::Success();
    }

    hasPendingOpen_ = false;
    // OpenWorldNow 안의 정리 hook이 새 요청을 남길 수 있어 복사해서 쓴다.
    String name(pendingName_.GetAllocator());
    String options(pendingOptions_.GetAllocator());
    auto copied = name.TryAssign(pendingName_.View());
    if (copied) {
        copied = options.TryAssign(pendingOptions_.View());
    }

    if (!copied) {
        LogOpenFailure(pendingName_.View(), "Request", copied.Error());
        return copied;
    }

    MapDesc map = pendingMap_;
    map.name = name.View();
    map.options = options.View();
    return OpenWorldNow(map);
}

uint32 GameInstance::RemapPlayers(void* owner, ActorRegenerationRemap remap, void* user) noexcept {
    GameInstance& instance = *static_cast<GameInstance*>(owner);
    uint32 changed = 0;
    uint32 unvisited = 0;
    ErrorCode firstError = ErrorCode::None;
    const auto visit = [&](ObjectHandle player) noexcept {
        auto moved = instance.RemapPlayer(player, remap, user);
        if (moved) {
            changed += moved.Value();
        } else if (unvisited++ == 0) {
            firstError = moved.Error();
        }
    };
    for (ObjectHandle player : instance.localPlayers_.View()) {
        auto owned = instance.WithLocalPlayer(player, [&](LocalPlayer& local) noexcept {
            return RemapRegenerationHandle(local.owner_, remap, user);
        });
        changed += owned ? owned.Value() : 0;
        visit(player);
    }

    for (ObjectHandle player : instance.remotePlayers_) {
        visit(player);
    }

    // 새 PlayerState·GameState·PlayerController가 가져가지 못한 값(만들지 못한 객체의 것)을 버린다.
    if (instance.currentWorld_ != nullptr) {
        if (auto* gameplay = instance.currentWorld_->GetSubsystem<GameplayWorldSubsystem>()) {
            gameplay->regeneratedStates_.Clear();
            gameplay->regeneratedGameState_ = {};
            gameplay->regeneratedControllers_.Clear();
        }
    }

    // 빌리지 못한 Player는 옛 객체를 가리킬 수 있다(World 장부 순회와 같은 규칙 — c5d2-D4).
    if (unvisited != 0) {
        Log::Warning(LogGameplay,
                     "Regeneration could not visit {Count} players to move their native handles; "
                     "those handles may still point at ended objects ({Error})",
                     unvisited, ErrorCodeName(firstError));
    }

    return changed;
}

Result<uint32> GameInstance::RemapPlayer(ObjectHandle player, ActorRegenerationRemap remap,
                                         void* user) noexcept {
    ObjectHandle controller;
    ObjectHandle playerState;
    uint32 serial = 0;
    uint32 controllerMoved = 0;
    World* const world = currentWorld_;
    // 받은 PlayerController의 번호는 서버의 것이다. 비워 두면 LinkReceivedPlayer가 다시 잇는다.
    const bool received = world != nullptr && !world->HasAuthority();
    auto moved = WithPlayer(player, [&](Player& value) noexcept {
        controllerMoved = RemapRegenerationHandle(value.playerController_, remap, user);
        const uint32 stateMoved = RemapRegenerationHandle(value.playerState_, remap, user);
        if (controllerMoved != 0 && received) {
            value.playerController_ = {};
        } else if (controllerMoved != 0) {
            serial = ++value.controllerSerial_;
        }

        controller = value.playerController_;
        playerState = value.playerState_;
        return controllerMoved + stateMoved;
    });
    if (!moved || controllerMoved == 0 || received) {
        return moved;
    }

    // 새 PlayerController는 새로 만든 객체라 Player 쪽 칸(입력 원천 등)이 비었다 — LoginPlayer처럼
    // 다시 잇는다(UE APlayerController::Player는 반사 참조라 새 객체에 옮는다). PlayerState는
    // 그대로 살아 있고 새 PlayerController의 PostAwake가 잇는다.
    Result<void> linked = world != nullptr ? AttachPlayer(*world, player, controller)
                                           : Result<void>::Failure(ErrorCode::NotReady);
    if (linked) {
        linked = world->With<PlayerController>(controller, [&](PlayerController& value) noexcept {
            value.SetPlayerSerial(serial);
            if (world->HasActor(playerState)) {
                value.SetPlayerState(playerState);
            }
        });
    }

    if (!linked) {
        Log::Warning(LogGameplay,
                     "A player could not link its regenerated player controller ({Error}); the "
                     "controller has no player",
                     ErrorCodeName(linked.Error()));
    }

    return moved;
}

void GameInstance::AttachRegenerationListener(World& world) noexcept {
    if (auto added = world.AddRegenerationHandleListener(&RemapPlayers, this); !added) {
        Log::Warning(LogGameplay,
                     "Game instance could not register its players for regeneration ({Error}); "
                     "their player controller handles will not follow regenerated objects",
                     ErrorCodeName(added.Error()));
    }
}

void GameInstance::DetachRegenerationListener(World& world) noexcept {
    if (auto removed = world.RemoveRegenerationHandleListener(&RemapPlayers, this);
        !removed && removed.Error() != ErrorCode::NotFound) {
        Log::Warning(LogGameplay,
                     "Game instance could not remove its regeneration listener ({Error})",
                     ErrorCodeName(removed.Error()));
    }
}

void GameInstance::CloseCurrentWorld(EndPlayReason reason) noexcept {
    if (currentWorld_ == nullptr) {
        return;
    }

    World* previous = currentWorld_;
    NotifyWorldEnding(*previous);
    if (currentWorld_ != previous) {
        // hook이 World를 파괴했다(OnWorldDestroyed가 비우고 닫았다).
        return;
    }

    currentWorld_ = nullptr;
    DetachRegenerationListener(*previous);
    // 21.3절 정리 → EndPlay(대기 순서대로 Pawn → PlayerController → 나머지 → OnWorldEndPlay).
    // 파괴는 World Tick 밖이므로 즉시다(Engine::DestroyWorld 규칙).
    CleanupPlayers(*previous);
    auto ended = previous->EndPlay(reason);
    (void)ended;
    DetachSubsystems(*previous);
    auto destroyed = engine_->DestroyWorld(previous, reason);
    // Busy(외부 보유권)면 Engine이 다음 프레임부터 다시 시도하고 기록한다.
    (void)destroyed;
}

Result<void> GameInstance::OpenWorldNow(const MapDesc& map) noexcept {
    opening_ = true;
    auto finished = MakeScopeExit([this]() noexcept {
        opening_ = false;
        modeFixed_ = false;
    });
    Log::Info(LogGameplay, "Opening world {Map}", map.name);
    CloseCurrentWorld(EndPlayReason::LevelTransition);

    WorldCreateDesc desc;
    desc.name = map.name;
    desc.timeStep = config_->timeStep;
    // 설정 목록 + GameplayWorldSubsystem(client 소유 — World가 Shutdown까지 Span을 쥔다).
    desc.subsystems = Span<const WorldSubsystemType>(services_->worldSubsystems.Data(),
                                                     services_->worldSubsystems.Size());
    desc.kind = map.kind;
    desc.outerSubsystems = SubsystemLookup();
    desc.beginPlay = false;
    // 여기서부터 새 World의 모드가 정해진다(옛 World를 닫는 hook까지는 SetNetMode가 듣는다).
    // WorldSubsystem의 Initialize도 이 값들을 보게 만들 때 넘긴다(44.9절).
    modeFixed_ = true;
    desc.hasAuthority = netMode_ != NetMode::Client;
    desc.streamingMode = StreamingModeOf(netMode_);
    desc.isDedicatedServer = IsDedicatedServer();
    auto created = engine_->CreateWorld(desc);
    if (!created) {
        LogOpenFailure(map.name, "CreateWorld", created.Error());
        return Result<void>::Failure(created.Error());
    }

    World* world = created.Value();
    // prepare가 준비한 맵 Level이다(18.5절 2a). 실패 정리는 World보다 먼저 놓아 주 예약을 푼다
    // (PreparedLevel은 World 파괴 전에 놓는다 — 편입 전 객체는 GC가 회수한다).
    Optional<PreparedLevel> prepared;
    // prepared의 Level이다(populate 뒤 주 Level로 편입됐는지 본다).
    ObjectHandle preparedLevel;
    auto fail = [&](const char* stage, ErrorCode error) noexcept {
        LogOpenFailure(map.name, stage, error);
        DetachSubsystems(*world);
        prepared.Reset();
        auto destroyed = engine_->DestroyWorld(world, EndPlayReason::Quit);
        (void)destroyed;
        return Result<void>::Failure(error);
    };

    // 클라이언트의 게임 World는 서버의 시작을 기다린다(RunReplicatedBeginPlay — 44.6절).
    const bool waitsForServer = netMode_ == NetMode::Client &&
                                (map.kind == WorldKind::Game || map.kind == WorldKind::Tryout);
    // GameplayWorldSubsystem은 Preview·Inactive World에는 없다.
    auto* gameplay = world->GetSubsystem<GameplayWorldSubsystem>();
    if (gameplay != nullptr) {
        gameplay->waitsForServer_ = waitsForServer;
    }

    // 전용 서버는 화면을 그리지 않아 구운 조명을 읽지 않는다(Docs/Design/Ignis 14.17.6절).
    if (auto* loader = world->GetSubsystem<LevelLoader>()) {
        loader->SetLoadLighting(!IsDedicatedServer());
    }

    // Subsystem이 World에 붙는다(네트워크 — 44.4절).
    if (auto attached = AttachSubsystems(*world, map); !attached) {
        return fail("NetworkAttach", attached.Error());
    }

    // 맵 Level을 편입 전에 준비해 주 예약한다(21.2절 5a단계 — Director 선택이 맵의 WorldSettings를
    // 본다, WorldSettings 4.4절).
    if (map.prepare != nullptr) {
        // 바깥(Engine Registry — WithInstance) 접근 scope가 남지 않게 새 World 문맥으로 부른다
        // (18.5절 — 본문 해석·준비가 그 World의 객체를 빌린다).
        // 실행 중 맵 이동은 프레임 안(OnEngineTick)에서 여므로 동기 구간을 열어 준비의 동기 로드를
        // 허락한다(Docs/Design/WorldStreaming 4.7.2절). 편입·Login·BeginPlay는 구간 밖이다.
        auto made = [&]() noexcept {
            EngineBlockingSection blocking(*engine_, "OpenWorld.Prepare");
            ObjectAccessScope access(world->Access());
            return map.prepare(*world, map.prepareContext);
        }();
        if (!made) {
            return fail("Prepare", made.Error());
        }

        // 검사 전에 옮겨 둔다 — 거부해도 fail이 World 정리 전에 놓는다(PreparedLevel이 World 정리
        // 동안 남으면 그 Level root가 파괴를 막는다).
        prepared.Emplace(Move(made.Value()));
        if (!prepared->IsValid() || !prepared->IsMain()) {
            Log::Error(LogGameplay, "MapDesc {Map} prepare did not return a prepared main level",
                       map.name);
            return fail("Prepare", ErrorCode::InvalidArgument);
        }

        preparedLevel = prepared->Level();
        if (auto reserved = world->ReserveMainLevel(preparedLevel); !reserved) {
            return fail("Prepare", reserved.Error());
        }
    }

    // prepare 없이 populate가 주 Level을 편입하면 그 directorOverride는 쓰이지 않는다(18.5절 —
    // 아래 Warning). 비교할 수 있게 Director 선택 때의 주 Level을 적어 둔다.
    const ObjectHandle mainBefore = world->MainLevel();

    // GameDirector는 배치 Actor보다 먼저다(21.2절 6단계).
    const char* stage = "Director";
    if (auto directed = SpawnDirector(*world, map, stage); !directed) {
        return fail(stage, directed.Error());
    }

    if (map.populate != nullptr) {
        // 이 동안 Spawn한 Pawn은 배치다(20.8절).
        world->SetPopulating(true);
        auto populated = [&]() noexcept {
            ObjectAccessScope access(world->Access());
            return map.populate(*world, prepared.HasValue() ? &*prepared : nullptr,
                                map.populateContext);
        }();
        world->SetPopulating(false);
        if (!populated) {
            return fail("Populate", populated.Error());
        }
    }

    // 준비한 Level은 populate가 주 Level로 편입해야 한다(조용히 넘어가지 않는다 — 18.5절). 빈
    // prepared만으로는 모자란다 — 옮기기만 했거나 편입 실패를 버린 populate도 비운다.
    if (prepared.HasValue() && (prepared->IsValid() || world->MainLevel() != preparedLevel)) {
        Log::Error(LogGameplay, "MapDesc {Map} populate did not adopt the prepared level",
                   map.name);
        return fail("Populate", ErrorCode::InvalidArgument);
    }

    prepared.Reset();
    // Director를 맵 값 없이 골랐고(여는 쪽 지정 없음) populate가 주 Level을 새로 편입했을 때만이다.
    const bool directed = gameplay != nullptr && !gameplay->Director().IsNull();
    if (map.prepare == nullptr && directed && map.directorType == TypeId{} &&
        !world->MainLevel().IsNull() && world->MainLevel() != mainBefore) {
        auto unused = world->WithWorldSettings<WorldSettings>(
            [](WorldSettings& settings) noexcept { return !settings.directorOverride.IsNull(); });
        if (unused && unused.Value()) {
            Log::Warning(LogGameplay,
                         "MapDesc {Map} adopted a main level without prepare; its "
                         "directorOverride was not used",
                         map.name);
        }
    }

    // 21.2절 8–9단계: LocalPlayer마다 Login(Director가 있을 때만). 사용자 hook이 LocalPlayer를
    // 더하거나 뺄 수 있으므로 handle을 복사해 돌고, 그 동안 현재 World로 둬 RemoveLocalPlayer가
    // PlayerController를 지우게 한다. 실패하면 현재 World와 PlayerController 연결을 되돌린다.
    currentWorld_ = world;
    AttachRegenerationListener(*world);
    auto unwind = [&](const char* failedStage, ErrorCode error) noexcept {
        // StartPlay가 World를 시작한 뒤 실패했으면 보통 닫기와 같은 순서로 끝낸다(44.12절).
        const bool playing = currentWorld_ == world && world->State() == WorldState::Playing;
        if (playing) {
            NotifyWorldEnding(*world);
        }

        if (currentWorld_ != world) {
            // hook이 World를 파괴했다(OnWorldDestroyed가 비우고 닫았다).
            LogOpenFailure(map.name, failedStage, error);
            return Result<void>::Failure(error);
        }

        if (playing) {
            CleanupPlayers(*world);
            auto ended = world->EndPlay(EndPlayReason::Quit);
            (void)ended;
        }

        currentWorld_ = nullptr;
        DetachRegenerationListener(*world);
        ForgetPlayerControllers();
        return fail(failedStage, error);
    };
    Array<ObjectHandle> players(engine_->GetAllocator());
    if (auto copied = players.TryReserve(LocalPlayerCount()); !copied) {
        return unwind("Login", copied.Error());
    }

    for (ObjectHandle player : localPlayers_.View()) {
        auto pushed = players.TryPushBack(player);
        (void)pushed;
    }

    for (ObjectHandle player : players) {
        bool present = false;
        for (ObjectHandle current : localPlayers_.View()) {
            present = present || current == player;
        }

        if (!present) {
            continue;
        }

        // hook이 내보낸 LocalPlayer는 PlayerController 없이 둔다.
        bool left = false;
        if (auto logged = LoginPlayer(*world, player, left); !logged) {
            return unwind("Login", logged.Error());
        }
    }

    // 편집·비활성 World는 시작하지 않는다(16.4절).
    // 서버의 시작을 기다리는 클라이언트는 RunReplicatedBeginPlay가 셀을 기다리고 시작한다(44.12절).
    if (map.kind != WorldKind::Editor && map.kind != WorldKind::Inactive && !waitsForServer) {
        // 플레이어 둘레의 셀이 들어온 채로 시작한다(UE AGameMode::StartPlay 앞의
        // BlockTillLevelStreamingCompleted — Docs/Design/WorldStreaming 4.7.3절).
        if (auto streamed = world->BlockTillStreamed(StreamingBlockScope::AllCells); !streamed) {
            return unwind("Streaming", streamed.Error());
        }

        if (auto begun = world->BeginPlay(); !begun) {
            return unwind("BeginPlay", begun.Error());
        }
    }

    Log::Info(LogGameplay, "Opened world {Map}", map.name);
    return Result<void>::Success();
}

Result<void> GameInstance::SpawnDirector(World& world, const MapDesc& map,
                                         const char*& stage) noexcept {
    // 19.3절: Game·Tryout World이고 Client가 아닐 때만 만든다(UE SetGameMode — 서버·standalone).
    if ((map.kind != WorldKind::Game && map.kind != WorldKind::Tryout) ||
        netMode_ == NetMode::Client) {
        return Result<void>::Success();
    }

    // 타입 우선순위(19.3절 — UE CreateGameModeForURL): 여는 쪽 지정 → 유효 WorldSettings
    // directorOverride → 프로젝트 기본이고, 거기서 정했을 때만 GameInstance override를 거친다.
    // 셋 다 비면 GameDirector이고 override를 부르지 않는다.
    stage = "Director";
    TypeId type = map.directorType;
    if (type == TypeId{}) {
        auto mapType = world.WithWorldSettings<WorldSettings>(
            [](WorldSettings& settings) noexcept { return settings.directorOverride.Id(); });
        if (!mapType) {
            return Result<void>::Failure(mapType.Error());
        }

        type = mapType.Value();
    }

    if (type == TypeId{}) {
        type = services_->defaultDirectorType;
    }

    type = type != TypeId{} ? OverrideDirectorType(type) : ObjectTypeIdOf<GameDirector>();
    auto derived = engine_->Types().IsA(type, ObjectTypeIdOf<GameDirector>());
    if (!derived || !derived.Value()) {
        Log::Error(LogGameplay,
                   "OpenWorld {Map} chose a director type that is not a GameDirector ({Code})",
                   map.name, DiagInvalidDirectorType);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 스크립트 Director가 함수에서 쓰는 에셋은 어느 패키지의 의존도 아니다. 만들기 전에 올린다
    // (Docs/Design/ScriptRuntime/54-EI11.ko.md 54.8절).
    if (auto* holder = static_cast<ClassAssetHolder*>(
            engine_->FindOuterObject(SubsystemKeyOf<ClassAssetHolder>()))) {
        stage = "DirectorAssets";
        if (auto held = holder->HoldDirectorAssets(type); !held) {
            return held;
        }

        stage = "Director";
    }

    auto spawned = world.SpawnActorDeferred(type);
    if (!spawned) {
        return Result<void>::Failure(spawned.Error());
    }

    // options를 먼저 보관하고 FinishSpawning 전에 InitGame(UE InitGame — GameState는 아직 없다).
    stage = "InitGame";
    auto initialized =
        world.With<GameDirector>(spawned.Value(), [&](GameDirector& director) noexcept {
            if (auto copied = director.options_.TryAssign(map.options); !copied) {
                return copied;
            }

            return director.InitGame(map.name, director.Options());
        });
    if (!initialized) {
        return initialized;
    }

    stage = "FinishSpawning";
    return world.FinishSpawning(spawned.Value());
}

namespace {

// 설정 클래스 하나(TypeId 칸 type·이름 칸 name — 40장 ERD133)를 정한다. 이름이 비면 type 그대로,
// 둘 다 차 있으면 InvalidArgument, 이름은 base 아래 클래스로 해석한다(`none`은 빈 값 — 기본
// 클래스). 등록되지 않은 이름은 pending(World를 열 때 등록될 스크립트 클래스 — ScriptRuntime 54.8절
// 11c-D4, 없으면 null)에 묻는다. 실패는 Error 로그 한 줄(칸·값·이유)과 그 오류다(ERD134 — 기본
// 클래스로 대신하지 않는다).
Result<TypeId> ResolveConfigClass(TypeRegistry& types, TypeId type, StringView name, TypeId base,
                                  const char* field, const PendingClassSource* pending) noexcept {
    if (name.IsEmpty()) {
        return Result<TypeId>::Success(type);
    }

    if (type != TypeId{}) {
        Log::Error(LogGameplay,
                   "GameInstanceConfig sets both the {Field} TypeId and class name ('{Name}'); "
                   "set only one",
                   field, name);
        return Result<TypeId>::Failure(ErrorCode::InvalidArgument);
    }

    ClassReferenceTextFailure why = ClassReferenceTextFailure::None;
    auto parsed = ParseClassReferenceText(types, name, base, &why);
    if (!parsed && why == ClassReferenceTextFailure::UnknownClass && pending != nullptr) {
        parsed = pending->FindPendingClass(name, base, why);
    }

    if (!parsed) {
        Log::Error(LogGameplay,
                   "The {Field} class '{Name}' could not be resolved: {Reason} ({Error})", field,
                   name, ClassReferenceTextFailureReason(why), ErrorCodeName(parsed.Error()));
    }

    return parsed;
}

// 세 설정 클래스를 정해 services에 둔다(GameInstance 생성 전 — 실패하면 아무것도 만들지 않았다).
// GameInstance와 LocalPlayer는 World보다 먼저 만들므로 등록된 클래스여야 한다.
Result<void> ResolveConfigClasses(Engine& engine, const GameInstanceConfig& config,
                                  detail::GameInstanceServices& services) noexcept {
    TypeRegistry& types = engine.Types();
    auto instance = ResolveConfigClass(types, config.gameInstanceType, config.gameInstanceClass,
                                       ObjectTypeIdOf<GameInstance>(), "gameInstance", nullptr);
    if (!instance) {
        return Result<void>::Failure(instance.Error());
    }

    auto player = ResolveConfigClass(types, config.localPlayerType, config.localPlayerClass,
                                     ObjectTypeIdOf<LocalPlayer>(), "localPlayer", nullptr);
    if (!player) {
        return Result<void>::Failure(player.Error());
    }

    auto director =
        ResolveConfigClass(types, config.defaultDirectorType, config.defaultDirectorClass,
                           ObjectTypeIdOf<GameDirector>(), "defaultDirector",
                           static_cast<const PendingClassSource*>(
                               engine.FindOuterObject(SubsystemKeyOf<PendingClassSource>())));
    if (!director) {
        return Result<void>::Failure(director.Error());
    }

    services.gameInstanceType = instance.Value();
    services.localPlayerType = player.Value();
    services.defaultDirectorType = director.Value();
    return Result<void>::Success();
}

// 엔진 모듈 로더가 올린 catalog다(40장 ERD135 — 없으면 Error 로그와 NotFound).
template <class Catalog>
Result<const Catalog*> FindModuleCatalog(Engine& engine) noexcept {
    ModuleLoader* modules = engine.Modules();
    const Catalog* catalog = modules != nullptr ? modules->Services().Find<Catalog>() : nullptr;
    if (catalog == nullptr) {
        Log::Error(LogGameplay,
                   "GameInstanceConfig::moduleSubsystems is set but the engine module loader "
                   "offers no {Kind} subsystem catalog",
                   Catalog::KindName);
        return Result<const Catalog*>::Failure(ErrorCode::NotFound);
    }

    return Result<const Catalog*>::Success(catalog);
}

// 설정 목록 listed 뒤에 catalog 목록을 붙여 out에 둔다(catalog가 null이면 설정 목록만). catalog
// 항목이 설정 목록과 키가 겹치면 Error 로그와 InvalidArgument다(조용히 하나로 합치지 않는다).
template <class Catalog>
Result<void> MergeModuleSubsystems(Span<const typename Catalog::Type> listed,
                                   const Catalog* catalog,
                                   Array<typename Catalog::Type>& out) noexcept {
    out.Clear();
    if (auto appended = out.TryAppend(listed); !appended) {
        return appended;
    }

    if (catalog == nullptr) {
        return Result<void>::Success();
    }

    if (auto collected = catalog->Collect(out); !collected) {
        return collected;
    }

    for (usize index = listed.Size(); index < out.Size(); ++index) {
        for (const auto& type : listed) {
            if (type.key == out[index].key) {
                Log::Error(LogGameplay,
                           "The {Kind} subsystem {Subsystem} is listed in GameInstanceConfig and "
                           "also offered by module {Owner}",
                           Catalog::KindName, out[index].name, catalog->OwnerOf(out[index].key));
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    return Result<void>::Success();
}

// catalog가 준 항목 list[begin, end)의 필수 의존이 list에 있는지 본다. 없으면 모든 묶음 초기화가
// 선언 오류로 실패하므로 시작 때 Error 로그(항목·owner)와 InvalidArgument로 막는다.
template <class Catalog>
Result<void> CheckOfferedDependencies(const Array<typename Catalog::Type>& list, usize begin,
                                      usize end, const Catalog& catalog) noexcept {
    for (usize index = begin; index < end; ++index) {
        for (SubsystemKey dependency : list[index].dependencies) {
            bool found = false;
            for (const auto& candidate : list) {
                found = found || candidate.key == dependency;
            }

            if (!found) {
                Log::Error(LogGameplay,
                           "The {Kind} subsystem {Subsystem} offered by module {Owner} requires a "
                           "subsystem that is neither listed in GameInstanceConfig nor offered by "
                           "a module",
                           Catalog::KindName, list[index].name, catalog.OwnerOf(list[index].key));
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    return Result<void>::Success();
}

// services의 세 Subsystem 목록을 채운다(40장 ERD135): 설정 목록, moduleSubsystems면 그 뒤에 모듈
// catalog, World 목록 끝에 NetStepSubsystem과 GameplayWorldSubsystem(19.5절 — 이미 있으면 더하지
// 않는다).
Result<void> BuildSubsystemLists(Engine& engine, const GameInstanceConfig& config,
                                 detail::GameInstanceServices& services) noexcept {
    const WorldSubsystemCatalog* worlds = nullptr;
    const GameInstanceSubsystemCatalog* instances = nullptr;
    const LocalPlayerSubsystemCatalog* players = nullptr;
    if (config.moduleSubsystems) {
        auto foundWorlds = FindModuleCatalog<WorldSubsystemCatalog>(engine);
        if (!foundWorlds) {
            return Result<void>::Failure(foundWorlds.Error());
        }

        auto foundInstances = FindModuleCatalog<GameInstanceSubsystemCatalog>(engine);
        if (!foundInstances) {
            return Result<void>::Failure(foundInstances.Error());
        }

        auto foundPlayers = FindModuleCatalog<LocalPlayerSubsystemCatalog>(engine);
        if (!foundPlayers) {
            return Result<void>::Failure(foundPlayers.Error());
        }

        worlds = foundWorlds.Value();
        instances = foundInstances.Value();
        players = foundPlayers.Value();
    }

    if (auto merged =
            MergeModuleSubsystems(config.subsystems, instances, services.instanceSubsystems);
        !merged) {
        return merged;
    }

    if (auto merged = MergeModuleSubsystems(config.localPlayerSubsystems, players,
                                            services.localPlayerSubsystems);
        !merged) {
        return merged;
    }

    if (auto merged =
            MergeModuleSubsystems(config.worldSubsystems, worlds, services.worldSubsystems);
        !merged) {
        return merged;
    }

    const usize offeredWorldEnd = services.worldSubsystems.Size();
    bool hasGameplay = false;
    bool hasNetStep = false;
    for (const WorldSubsystemType& type : services.worldSubsystems) {
        hasGameplay = hasGameplay || type.key == SubsystemKeyOf<GameplayWorldSubsystem>();
        hasNetStep = hasNetStep || type.key == SubsystemKeyOf<NetStepSubsystem>();
    }

    if (!hasNetStep) {
        if (auto pushed = services.worldSubsystems.TryPushBack(NetStepSubsystem::Type()); !pushed) {
            return pushed;
        }
    }

    if (!hasGameplay) {
        if (auto pushed = services.worldSubsystems.TryPushBack(GameplayWorldSubsystem::Type());
            !pushed) {
            return pushed;
        }
    }

    if (instances != nullptr) {
        if (auto checked =
                CheckOfferedDependencies(services.instanceSubsystems, config.subsystems.Size(),
                                         services.instanceSubsystems.Size(), *instances);
            !checked) {
            return checked;
        }
    }

    if (players != nullptr) {
        if (auto checked = CheckOfferedDependencies(
                services.localPlayerSubsystems, config.localPlayerSubsystems.Size(),
                services.localPlayerSubsystems.Size(), *players);
            !checked) {
            return checked;
        }
    }

    if (worlds != nullptr) {
        return CheckOfferedDependencies(services.worldSubsystems, config.worldSubsystems.Size(),
                                        offeredWorldEnd, *worlds);
    }

    return Result<void>::Success();
}

} // namespace

GameInstanceClient::GameInstanceClient(Allocator& allocator,
                                       const GameInstanceConfig& config) noexcept
    : config_(config), services_(allocator) {
}

GameInstanceClient::~GameInstanceClient() {
    if (instance_.IsValid()) {
        platform::Fatal("GameInstanceClient destroyed before the engine shut it down");
    }
}

Result<void> GameInstanceClient::OnEngineStart(Engine& engine) noexcept {
    engine_ = &engine;
    services_.engine = &engine;
    // 설정의 클래스(TypeId 칸 또는 이름 칸 — 40장 ERD133)를 엔진 TypeRegistry로 정한다.
    if (auto resolved = ResolveConfigClasses(engine, config_, services_); !resolved) {
        engine_ = nullptr;
        return resolved;
    }

    // OnEngineTick이 input.*를 읽으므로 설정 문맥에 등록돼 있게 한다(호스트는 모듈
    // RegisterSettings가 이미 했다 — 멱등. 시험처럼 직접 만든 문맥도 읽을 수 있게).
    if (config::ConfigContext* settings = engine.Settings(); settings != nullptr) {
        if (auto registered = input::RegisterInputSettings(*settings); !registered) {
            return registered;
        }
    }

    // GameInstance·LocalPlayer·World Subsystem 목록이다: 설정 목록 + moduleSubsystems면 모듈
    // catalog(40장 ERD135) + World 목록 끝의 GameplayWorldSubsystem(19.5절).
    if (auto listed = BuildSubsystemLists(engine, config_, services_); !listed) {
        engine_ = nullptr;
        return listed;
    }

    // 액션 이름 사전(8.5절 — OnInit부터 보이게 GameInstance 전에 빌드한다).
    if (auto names =
            BuildActionNameDictionary(engine.GetAllocator(), config_, services_.actionNames);
        !names) {
        engine_ = nullptr;
        return names;
    }

    ObjectRegistry& objects = engine.Objects();
    const TypeId type = services_.gameInstanceType != TypeId{} ? services_.gameInstanceType
                                                               : ObjectTypeIdOf<GameInstance>();
    // 1) GameInstance 생성.
    auto created = objects.NewObject<GameInstance>(objects.OwnerAccess(), type);
    if (!created) {
        Log::Error(LogGameplay, "GameInstance could not be created: {Error}",
                   ErrorCodeName(created.Error()));
        engine_ = nullptr;
        return Result<void>::Failure(created.Error());
    }

    instance_ = Move(created.Value());
    BindConsoleCommands(engine);
    // 실패한 단계까지 한 것을 역순으로 되돌린다(엔진 초기화 실패 경로라 OnEngineShutdown은 없다).
    auto started = WithInstance([&](GameInstance& game) noexcept -> Result<void> {
        game.engine_ = &engine;
        game.config_ = &config_;
        game.services_ = &services_;
        game.netMode_ = config_.netMode;
        GameScreenState screen;
        screen.size = config_.gameScreenSize;
        if (auto shown = game.SetGameScreen(screen); !shown) {
            Log::Error(LogGameplay, "The game screen size is not valid ({Width}x{Height})",
                       screen.size.x, screen.size.y);
            return shown;
        }

        // 2) OnInit(UE ReceiveInit) → 3) GameInstance Subsystem → 4) OnPostInit.
        if (auto init = game.OnInit(); !init) {
            Log::Error(LogGameplay, "GameInstance OnInit failed: {Error}",
                       ErrorCodeName(init.Error()));
            return init;
        }

        detail::GameInstanceServices& services = *game.services_;
        const Span<const GameInstanceSubsystemType> instanceTypes(
            services.instanceSubsystems.Data(), services.instanceSubsystems.Size());
        if (auto subsystems = services.subsystems.Initialize(instanceTypes, game); !subsystems) {
            Log::Error(LogGameplay, "GameInstance subsystems failed to initialize: {Error}",
                       ErrorCodeName(subsystems.Error()));
            return subsystems;
        }

        services.visible = true;
        for (const SkippedSubsystem& skipped : services.subsystems.Skipped()) {
            if (skipped.reason == SubsystemSkipReason::MissingDependency) {
                Log::Warning(LogGameplay,
                             "Skipped game instance subsystem {Subsystem}: dependency "
                             "{Dependency} was not created ({Code})",
                             skipped.name, skipped.missing, DiagSubsystemSkippedMissingDependency);
            }
        }

        if (auto postInit = game.OnPostInit(); !postInit) {
            Log::Error(LogGameplay, "GameInstance OnPostInit failed: {Error}",
                       ErrorCodeName(postInit.Error()));
            services.visible = false;
            services.subsystems.Deinitialize(game);
            return postInit;
        }

        // 5) 첫 LocalPlayer(UE CreateInitialPlayer — 맵 전, 서버에는 없다).
        if (!game.IsDedicatedServer()) {
            if (auto player = game.CreateLocalPlayer(0); !player) {
                Log::Error(LogGameplay, "Initial local player could not be created: {Error}",
                           ErrorCodeName(player.Error()));
                services.visible = false;
                services.subsystems.Deinitialize(game);
                return Result<void>::Failure(player.Error());
            }
        }

        return Result<void>::Success();
    });
    if (!started) {
        UnbindConsoleCommands();
        instance_.Reset();
        engine_ = nullptr;
        return started;
    }

    Log::Info(LogGameplay, "GameInstance started ({Mode})", NetModeName(config_.netMode));
    return Result<void>::Success();
}

Result<void> GameInstanceClient::OnEngineReady(Engine&) noexcept {
    // 6) StartGameInstance: 기본 맵 → 7) OnStart(UE GameInstance.cpp:670–740).
    return WithInstance([this](GameInstance& game) noexcept -> Result<void> {
        if (config_.defaultMap.name.IsEmpty()) {
            Log::Error(LogGameplay, "GameInstance has no default map to open");
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto opened = game.OpenWorld(config_.defaultMap); !opened) {
            return opened;
        }

        game.OnStart();
        return Result<void>::Success();
    });
}

void GameInstanceClient::OnWorldDestroyed(Engine&, World& world) noexcept {
    if (!instance_.IsValid()) {
        return;
    }

    // 누가 DestroyWorld를 불렀든 현재 World를 비운다(남은 포인터 방지 — 18.6절).
    auto cleared = WithInstance([&world](GameInstance& game) noexcept {
        if (game.currentWorld_ == &world) {
            game.currentWorld_ = nullptr;
            game.ForgetPlayerControllers();
        }

        game.DetachSubsystems(world);
    });
    (void)cleared;
}

void GameInstanceClient::OnAppLifecycleEvent(Engine&, platform::AppLifecycleEvent event) noexcept {
    if (!instance_.IsValid()) {
        return;
    }

    auto notified = WithInstance([event](GameInstance& game) noexcept {
        for (usize index = 0; index < game.services_->subsystems.Count(); ++index) {
            game.services_->subsystems.At(index)->OnAppLifecycleEvent(game, event);
        }

        game.OnAppLifecycleEvent(event);
    });
    (void)notified;
}

void GameInstanceClient::BindConsoleCommands(Engine& engine) noexcept {
    config::ConfigContext* settings = engine.Settings();
    if (settings == nullptr) {
        return;
    }

    // 영역 "game"은 기본 표에 있다(Config ConsoleSettings.h).
    auto registered = settings->Register(GameDumpFrameworkCommand);
    if (registered) {
        registered = settings->BindCommand(GameDumpFrameworkCommand, *this);
    }

    if (!registered) {
        Log::Warning(LogGameplay, "Gameplay diagnostic console command is unavailable: {Error}",
                     ErrorCodeName(registered.Error()));
        return;
    }

    console_ = settings;
}

void GameInstanceClient::UnbindConsoleCommands() noexcept {
    if (console_ != nullptr) {
        auto unbound = console_->UnbindCommand(GameDumpFrameworkCommand, *this);
        (void)unbound;
        console_ = nullptr;
    }
}

Result<void> GameInstanceClient::DescribeSubsystems(Engine&, String& out) noexcept {
    if (!instance_.IsValid()) {
        return Result<void>::Success();
    }

    Result<void> written = services_.subsystems.Describe(out, "GameInstance");
    auto players = WithInstance([&](GameInstance& game) noexcept {
        for (uint32 index = 0; written && index < game.LocalPlayerCount(); ++index) {
            char storage[64];
            FixedStringBuilder layer{Span<char>(storage)};
            (void)layer.TryAppendFormat("LocalPlayer {}", index);
            auto described =
                game.WithLocalPlayer(game.LocalPlayerAt(index), [&](LocalPlayer& player) noexcept {
                    return player.subsystems_.Describe(out, layer.View());
                });
            // 낡은 LocalPlayer는 건너뛰고 쓰기 실패(할당)만 전체 실패로 돌린다.
            if (!described && described.Error() == ErrorCode::OutOfMemory) {
                written = Move(described);
            }
        }
    });
    if (!players) {
        return players;
    }

    return written;
}

Result<void> GameInstanceClient::DumpFramework(String& out) noexcept {
    return WithInstance([&out](GameInstance& game) noexcept -> Result<void> {
        World* world = game.CurrentWorld();
        const TypeLease type = game.GetType();
        Result<void> written = AppendFormatted(
            out, "GameInstance {} netMode={} world={} localPlayers={}\n", type.Name(),
            NetModeName(game.GetNetMode()), world != nullptr ? world->Name() : StringView("none"),
            game.LocalPlayerCount());
        for (uint32 index = 0; written && index < game.LocalPlayerCount(); ++index) {
            ObjectHandle controller;
            int32 controllerId = 0;
            auto read =
                game.WithLocalPlayer(game.LocalPlayerAt(index), [&](LocalPlayer& player) noexcept {
                    controller = player.PlayerControllerHandle();
                    controllerId = player.ControllerId();
                });
            (void)read;
            written =
                AppendFormatted(out, "  LocalPlayer {} controllerId={}\n", index, controllerId);
            if (!written || world == nullptr || controller.IsNull() ||
                !world->HasActor(controller)) {
                continue;
            }

            auto described =
                world->With<PlayerController>(controller, [&](PlayerController& pc) noexcept {
                    char pcName[96];
                    char pawnName[96];
                    char stateName[96];
                    char targetName[96];
                    FixedStringBuilder pcLabel{Span<char>(pcName)};
                    FixedStringBuilder pawnLabel{Span<char>(pawnName)};
                    FixedStringBuilder stateLabel{Span<char>(stateName)};
                    FixedStringBuilder targetLabel{Span<char>(targetName)};
                    AppendLabel(*world, controller, pcLabel);
                    AppendLabel(*world, pc.PawnHandle(), pawnLabel);
                    AppendLabel(*world, pc.PlayerStateHandle(), stateLabel);
                    auto line = AppendFormatted(
                        out, "    PlayerController {} state={} pawn={} playerState={}\n",
                        pcLabel.View(), ControllerStateName(pc.State()), pawnLabel.View(),
                        stateLabel.View());
                    if (!line) {
                        return line;
                    }

                    auto camera = world->With<CameraDirector>(
                        pc.CameraDirectorHandle(), [&](CameraDirector& value) noexcept {
                            AppendLabel(*world, value.ViewTarget(), targetLabel);
                            const CameraView& view = value.View();
                            return AppendFormatted(
                                out,
                                "      CameraDirector viewTarget={} location=({}, {}, {}) "
                                "rotation=({}, {}, {}) fov={}\n",
                                targetLabel.View(), view.location.x, view.location.y,
                                view.location.z, view.rotation.pitch, view.rotation.yaw,
                                view.rotation.roll, view.fov);
                        });
                    // 없는 CameraDirector(낡은 handle)는 건너뛰고 쓰기 실패(할당)만 돌려준다.
                    return !camera && camera.Error() == ErrorCode::OutOfMemory
                               ? Result<void>::Failure(ErrorCode::OutOfMemory)
                               : Result<void>::Success();
                });
            if (!described && described.Error() == ErrorCode::OutOfMemory) {
                written = Move(described);
            }
        }

        if (!written || world == nullptr) {
            return Move(written);
        }

        auto* gameplay = world->GetSubsystem<GameplayWorldSubsystem>();
        if (gameplay == nullptr) {
            return AppendFormatted(out, "  World {} has no gameplay subsystem\n", world->Name());
        }

        char directorName[96];
        FixedStringBuilder directorLabel{Span<char>(directorName)};
        AppendLabel(*world, gameplay->Director(), directorLabel);
        const GameplayStats stats = gameplay->Stats(*world);
        written = AppendFormatted(out,
                                  "  GameDirector {} controllers={} playerControllers={} pawns={} "
                                  "playerStates={}\n",
                                  directorLabel.View(), stats.controllers, stats.playerControllers,
                                  stats.pawns, stats.playerStates);
        if (!written || gameplay->GameStateHandle().IsNull()) {
            return Move(written);
        }

        return world->With<GameState>(gameplay->GameStateHandle(), [&](GameState& state) noexcept {
            return AppendFormatted(out,
                                   "  GameState playerStates={} hasBegunPlay={} matchStarted={}\n",
                                   static_cast<uint32>(state.PlayerStates().Size()),
                                   state.HasBegunPlay(), state.HasMatchStarted());
        });
    });
}

void GameInstanceClient::OnEngineTick(Engine& engine) noexcept {
    // 설정 문맥이 있으면(엔진 프레임 — 게임 스레드에 묶였다) input.enable_gesture_recognizer를 각
    // LocalPlayer의 PlayerController 기본값으로 넣는다(명시로 정한 컨트롤러는 그대로다).
    const bool settings = engine.Settings() != nullptr;
    const bool gestures = settings && input::GestureRecognizerSetting();
    // input.haptic_scale·input.enable_haptics도 같이 넣는다(Docs/Design/InputActions 6.3절).
    const float hapticScale = settings ? input::HapticScaleSetting() : 1.0f;
    const bool haptics = !settings || input::EnableHapticsSetting();
    auto ran = WithInstance([settings, gestures, hapticScale,
                             haptics](GameInstance& game) noexcept {
        game.inEngineTick_ = true;
        game.TickSubsystems();
        auto opened = game.RunPendingOpen();
        game.RunReplicatedBeginPlay();
        game.inEngineTick_ = false;
        // 실패는 OpenWorld가 기록했다. 현재 World는 없음이다.
        (void)opened;
        World* world = game.CurrentWorld();
        if (world == nullptr) {
            return;
        }

        for (uint32 index = 0; index < game.LocalPlayerCount(); ++index) {
            ObjectHandle controller;
            PlayerSceneView view;
            bool hasView = false;
            (void)game.WithLocalPlayer(game.LocalPlayerAt(index),
                                       [&](LocalPlayer& player) noexcept {
                                           controller = player.PlayerControllerHandle();
                                           hasView = player.SceneView() != nullptr;
                                           view = hasView ? *player.SceneView() : PlayerSceneView{};
                                       });
            if (!controller.IsNull() && world->HasActor(controller)) {
                (void)world->With<PlayerController>(controller, [&](PlayerController& pc) noexcept {
                    pc.SetSceneView(hasView ? &view : nullptr);
                    if (settings) {
                        pc.ApplyGestureRecognizerSetting(gestures);
                        pc.ApplyHapticSettings(hapticScale, haptics);
                    }
                });
            }
        }
    });
    (void)ran;
}

void GameInstanceClient::OnEngineShutdown(Engine&) noexcept {
    if (!instance_.IsValid()) {
        return;
    }

    auto stopped = WithInstance([](GameInstance& game) noexcept {
        game.hasPendingOpen_ = false;
        // 1) 현재 World 끝(EndPlay(Quit) — 파괴는 Engine이 이 뒤에 한다) → 2) OnShutdown →
        // 3) LocalPlayer 역순 제거 → 4) GameInstance Subsystem 정리(UE GameEngine.cpp:1374–1381,
        // GameInstance.cpp:147–177).
        if (game.currentWorld_ != nullptr) {
            game.NotifyWorldEnding(*game.currentWorld_);
        }

        // hook이 World를 파괴했으면 비어 있다.
        if (game.currentWorld_ != nullptr) {
            // 21.3절: Logout이 GameDirector가 살아 있을 때 돌도록 EndPlay(Quit) 전에 정리한다.
            game.CleanupPlayers(*game.currentWorld_);
            auto ended = game.currentWorld_->EndPlay(EndPlayReason::Quit);
            (void)ended;
            game.DetachSubsystems(*game.currentWorld_);
            game.currentWorld_ = nullptr;
        }

        game.OnShutdown();
        game.RemoveAllLocalPlayers();
        // 정리 전에 조회 창에서 감춘다(Shutdown까지 창이 열린 Editor·Inactive World 대비).
        game.services_->visible = false;
        game.services_->subsystems.Deinitialize(game);
    });
    (void)stopped;
    // 5) 루트를 반환한다. 객체는 엔진 Registry 최종 GC가 회수한다.
    UnbindConsoleCommands();
    instance_.Reset();
    engine_ = nullptr;
    Log::Info(LogGameplay, "GameInstance shut down");
}

} // namespace rocks

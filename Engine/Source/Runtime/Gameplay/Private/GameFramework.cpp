#include "PlayerLogin.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/GameState.generated.h>
#include <Gameplay/GameState.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/Player.h>
#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <World/Actor.generated.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/Physics/Encroachment.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

// GameplayWorldSubsystem·GameDirector·GameState·PlayerState·PlayerStart다(Docs/Design/EngineRuntime
// 19절, S11).
ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::GameplayWorldSubsystem)

namespace rocks {

namespace {

// 월드의 진동을 갱신하는 Tick 함수의 번호다.
constexpr uint8 WorldHapticTick = 0;

// 초기화를 마쳤고 파괴 대기가 아닌 Actor인지다(프레임워크 목록·선택 대상). 지연 Spawn
// 중(Constructed)은 뺀다 — 아직 프레임워크 hook을 받지 않아 FinishSpawning 전에 파괴되면 정리
// hook도 없다(그 Actor는 자기 PostAwake에서 스스로 들어온다).
bool IsLiveActor(World& world, ObjectHandle actor) noexcept {
    auto state = world.GetActorState(actor);
    return state &&
           (state.Value() == ActorState::Initialized || state.Value() == ActorState::Playing);
}

// Spawn 순번이다(레코드가 없으면 가장 큰 값 — 고르지 않는다).
uint64 SpawnOrderOf(World& world, ObjectHandle actor) noexcept {
    auto order = world.GetSpawnOrder(actor);
    return order ? order.Value() : NumericLimits<uint64>::Max();
}

// 로컬 플레이어가 구경만 할 맵인지다(UE InitNewPlayer의 SpectatorOnly 옵션).
bool WantsSpectatorOnly(StringView options) noexcept {
    StringView value;
    return FindMapOption(options, "SpectatorOnly", value) && value == StringView("1");
}

// controller의 PlayerState에 구경만 하는지를 적는다(PlayerState가 없으면 무동작).
void SetOnlySpectator(World& world, ObjectHandle controller, bool spectates) noexcept {
    auto playerState = world.With<Controller>(
        controller, [](Controller& value) noexcept { return value.PlayerStateHandle(); });
    if (!playerState) {
        return;
    }

    (void)world.With<PlayerState>(playerState.Value(), [spectates](PlayerState& value) noexcept {
        value.SetIsSpectator(spectates);
        value.SetIsOnlySpectator(spectates);
    });
}

} // namespace

// --- GameplayWorldSubsystem ---

WorldSubsystemType GameplayWorldSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<GameplayWorldSubsystem>();
    type.name = "Gameplay";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<GameplayWorldSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    return type;
}

GameplayStats GameplayWorldSubsystem::Stats(World& world) const noexcept {
    GameplayStats stats;
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (!IsLiveActor(world, actor)) {
            return;
        }

        if (world.With<Controller>(actor, [](Controller&) noexcept {})) {
            ++stats.controllers;
            if (world.With<PlayerController>(actor, [](PlayerController&) noexcept {})) {
                ++stats.playerControllers;
            }
        } else if (world.With<Pawn>(actor, [](Pawn&) noexcept {})) {
            ++stats.pawns;
        } else if (world.With<PlayerState>(actor, [](PlayerState&) noexcept {})) {
            ++stats.playerStates;
        }
    });
    return stats;
}

bool GameplayWorldSubsystem::HasAuthority() const noexcept {
    return world_ == nullptr || world_->HasAuthority();
}

Result<void> GameplayWorldSubsystem::Initialize(World& world) noexcept {
    world_ = &world;
    // World BeginPlay의 시작을 맡는다(19.5절). Initialize는 BeginPlay 전이다. 카메라 갱신 자리도
    // 맡는다(20.6절 — pause 중에는 World가 이 단계를 돌리지 않는다).
    if (auto dispatched = world.SetBeginPlayDispatcher(this); !dispatched) {
        return dispatched;
    }

    return world.SetEngineStage(EngineStage::CameraUpdate, &UpdateCameras, this);
}

void GameplayWorldSubsystem::Deinitialize(World& world) noexcept {
    world.ClearEngineStage(EngineStage::CameraUpdate);
    world_ = nullptr;
}

Result<void> GameplayWorldSubsystem::SetScreenHitTarget(ScreenHitTarget* target) noexcept {
    if (target != nullptr && screenHitTarget_ != nullptr && screenHitTarget_ != target) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    screenHitTarget_ = target;
    return Result<void>::Success();
}

void GameplayWorldSubsystem::PostInitialize(World& world) noexcept {
    // Actor Tick이 자리를 다 옮긴 뒤다. 일시정지 중에는 돌지 않는다.
    TickFunctionSettings settings;
    settings.phase = TickPhase::PreRender;
    if (auto registered = world.RegisterSubsystemTickFunction(*this, WorldHapticTick, settings);
        !registered) {
        Log::Error(LogGameplay,
                   "Haptic effects in the world do not advance: their tick was not registered "
                   "({Error})",
                   ErrorCodeName(registered.Error()));
    }
}

void GameplayWorldSubsystem::OnTickFunction(World& world, uint8 function,
                                            const TickContext& context) noexcept {
    if (function == WorldHapticTick) {
        worldHaptics_.Advance(world, context);
    }
}

void GameplayWorldSubsystem::OnWorldEndPlay(World&) noexcept {
    worldHaptics_.Clear();
}

bool GameplayWorldSubsystem::IsPopulating() const noexcept {
    return world_ != nullptr && world_->IsPopulating();
}

Result<void> GameplayWorldSubsystem::UpdateCameras(World& world, const TickContext& context,
                                                   void* user) noexcept {
    // PlayerController 등록 순서로 CameraDirector를 갱신한다. 목록은 index로 다시 읽는다(hook이
    // Controller를 더할 수 있다).
    auto& self = *static_cast<GameplayWorldSubsystem*>(user);
    for (usize index = 0; index < self.controllers_.Size(); ++index) {
        const ObjectHandle controller = self.controllers_[index];
        auto state = world.GetActorState(controller);
        if (!state || state.Value() == ActorState::PendingDestroy) {
            continue;
        }

        auto camera =
            world.With<PlayerController>(controller, [](PlayerController& value) noexcept {
                return value.CameraDirectorHandle();
            });
        if (!camera || camera.Value().IsNull()) {
            continue;
        }

        const double delta = context.deltaSeconds;
        auto updated = world.With<CameraDirector>(
            camera.Value(), [delta](CameraDirector& value) noexcept { value.UpdateCamera(delta); });
        (void)updated;
    }

    return Result<void>::Success();
}

Result<void> GameplayWorldSubsystem::StartPlay(World& world) noexcept {
    if (director_.IsNull()) {
        // 클라이언트는 받은 GameState로 시작해야 경기 시작(OnGameStarted)이 온다
        // (GameNetworking 6.66절). 그것도 없으면(편집·아직 없음) 바로 시작한다(21.4절).
        return gameState_.IsNull()
                   ? world.DispatchBeginPlay()
                   : world.With<GameState>(gameState_, [](GameState& state) noexcept {
                         return state.HandleBeginPlay();
                     });
    }

    return world.With<GameDirector>(
        director_, [](GameDirector& director) noexcept { return director.StartPlay(); });
}

// --- PlayerStart ---

PlayerStart::PlayerStart(Allocator& allocator) noexcept : Actor(allocator), tag_(allocator) {
    // 로그인이 셀 스트리밍보다 앞서 찾는다(Docs/Design/WorldStreaming 2.3절 — 바꿀 수 있다).
    SetDefaultSpatiallyLoaded(false);
}

PlayerStart::~PlayerStart() noexcept = default;

#if ROCKS_WITH_EDITOR_DATA
AssetId PlayerStart::RootEditorSprite() const noexcept {
    return editor_sprites::PlayerStart;
}

Optional<Color> PlayerStart::RootEditorArrowColor() const noexcept {
    return EditorArrowDefaultColor;
}
#endif

Result<void> PlayerStart::OnFrameworkPostAwake() noexcept {
    auto* gameplay = GetWorld().GetSubsystem<GameplayWorldSubsystem>();
    return gameplay != nullptr ? gameplay->playerStarts_.TryPushBack(Handle())
                               : Result<void>::Success();
}

void PlayerStart::OnFrameworkEndPlay(EndPlayReason) noexcept {
    auto* gameplay = GetWorld().GetSubsystem<GameplayWorldSubsystem>();
    if (gameplay == nullptr) {
        return;
    }

    const ObjectHandle self = Handle();
    for (usize index = 0; index < gameplay->playerStarts_.Size(); ++index) {
        if (gameplay->playerStarts_[index] == self) {
            auto removed = gameplay->playerStarts_.TryRemoveAt(index);
            (void)removed;
            return;
        }
    }
}

// --- GameDirector ---

GameDirector::GameDirector(Allocator& allocator) noexcept
    : Actor(allocator), options_(allocator), inactivePlayerStates_(allocator) {
}

GameDirector::~GameDirector() noexcept = default;

Result<void> GameDirector::InitGame(StringView, StringView) noexcept {
    return Result<void>::Success();
}

Result<void> GameDirector::StartPlay() noexcept {
    // UE StartPlay → GameState HandleBeginPlay(GameModeBase.cpp:204–207).
    if (gameState_.IsNull()) {
        return GetWorld().DispatchBeginPlay();
    }

    return GetWorld().With<GameState>(
        gameState_, [](GameState& state) noexcept { return state.HandleBeginPlay(); });
}

namespace {

// 시작 위치 하나와 그 Spawn 순번이다.
struct OrderedStart {
    ObjectHandle actor;
    uint64 order = 0;
};

// actor root의 월드 Transform이다(root가 없으면 NotFound).
Result<Transform> StartTransform(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root) {
        return Result<Transform>::Failure(root.Error());
    }

    if (root.Value().IsNull()) {
        return Result<Transform>::Failure(ErrorCode::NotFound);
    }

    return world.With<SceneComponent>(
        root.Value(), [](SceneComponent& scene) noexcept { return scene.TryWorldTransform(); });
}

bool HasPawn(World& world, ObjectHandle controller) noexcept {
    const auto pawn = world.With<Controller>(
        controller, [](Controller& value) noexcept { return value.PawnHandle(); });
    return pawn && !pawn.Value().IsNull();
}

// starts(Spawn 순번 차례) 가운데 pawnType을 놓을 첫 빈자리다. 빈자리가 없으면 옮겨서 놓을 수 있는
// 첫 자리이고, 그것도 없거나 알 수 없으면 null이다(19.2절 ERD277).
ObjectHandle FindFreeStart(World& world, TypeId pawnType,
                           Span<const OrderedStart> starts) noexcept {
    // 놓아 볼 견본이다. 깨우지 않으므로 hook이 불리지 않는다.
    SpawnParams params;
    params.transient = true;
    const auto sample = world.SpawnActorDeferred(pawnType, params);
    if (!sample) {
        return {};
    }

    // Spawn하면 루트의 상대 값에 시작 위치를 곱한 자리에 선다(17.3절).
    const auto root = world.With<Actor>(
        sample.Value(), [](Actor& value) noexcept { return value.RootComponent(); });
    const bool hasRoot = root && !root.Value().IsNull();
    Transform relative;
    if (hasRoot) {
        (void)world.With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
            relative = scene.RelativeTransform();
        });
    }

    // 크기도 시작 위치를 따르므로 루트에 값을 넣어 본다. 루트가 없으면 막히지 않는다.
    const auto place = [&](const Transform& at) noexcept -> Result<void> {
        if (!hasRoot) {
            return Result<void>::Success();
        }

        return world.With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
            return scene.SetRelativeTransform(at);
        });
    };
    ObjectHandle adjustable;
    ObjectHandle found;
    for (const OrderedStart& start : starts) {
        const auto transform = StartTransform(world, start.actor);
        if (!transform) {
            continue;
        }

        const auto at = Transform::TryMultiply(relative, transform.Value());
        if (!at || !place(at.Value())) {
            continue;
        }

        const Vec3d location = at.Value().translation;
        const auto spot = FindTeleportSpot(world, sample.Value(), location, at.Value().rotation);
        if (!spot || !spot.Value().HasValue()) {
            continue;
        }

        if (spot.Value().Value() == location) {
            found = start.actor;
            break;
        }

        if (adjustable.IsNull()) {
            adjustable = start.actor;
        }
    }

    (void)world.DestroyActor(sample.Value());
    return found.IsNull() ? adjustable : found;
}

} // namespace

ObjectHandle GameDirector::FindPlayerStart(ObjectHandle controller,
                                           StringView incomingName) noexcept {
    StringView wanted = incomingName;
    if (wanted.IsEmpty()) {
        StringView option;
        if (FindMapOption(Options(), "start", option)) {
            wanted = option;
        }
    }

    // 이름이 맞는 것이 있으면 그것들, 없으면 모두가 후보다. 후보 중 빈 것, 옮겨서 놓을 수 있는 것,
    // 아무것이나의 차례로 Spawn 순번 최소를 고른다(19.2절). Level 배열이나 목록의 순서에 기대지
    // 않는다.
    World& world = GetWorld();
    Array<OrderedStart> starts(world.Objects().ObjectAllocator());
    ObjectHandle first;
    uint64 firstOrder = NumericLimits<uint64>::Max();
    bool named = false;
    bool listed = true;
    const auto consider = [&](ObjectHandle actor) noexcept {
        if (!IsLiveActor(world, actor)) {
            return;
        }

        auto matched = world.With<PlayerStart>(actor, [wanted](PlayerStart& start) noexcept {
            return !wanted.IsEmpty() && start.PlayerStartTag() == wanted;
        });
        if (!matched) {
            return;
        }

        if (named && !matched.Value()) {
            return;
        }

        if (matched.Value() && !named) {
            named = true;
            starts.Clear();
            firstOrder = NumericLimits<uint64>::Max();
            listed = true;
        }

        const uint64 order = SpawnOrderOf(world, actor);
        if (order < firstOrder) {
            firstOrder = order;
            first = actor;
        }

        listed = listed && starts.TryPushBack({actor, order}).IsOk();
    };
    // 접속마다 부르므로 World의 Actor 수에 비례하면 안 된다(ERD267). 목록은 게임 hook이 도는
    // World의 Subsystem에만 있다. 나머지(GameInstance 없이 만든 World, 편집 World)는 Actor에서
    // 찾는다.
    const auto* gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    if (gameplay != nullptr && world.Kind() != WorldKind::Editor) {
        for (const ObjectHandle start : gameplay->PlayerStarts()) {
            consider(start);
        }
    } else {
        world.ForEachActor(consider);
    }

    // 고를 것이 없거나 새 Pawn을 만들지 않으면 겹침을 보지 않는다.
    if (!listed || starts.Size() < 2 || HasPawn(world, controller) || MustSpectate(controller)) {
        return first;
    }

    starts.Sort([](const OrderedStart& left, const OrderedStart& right) noexcept {
        return left.order < right.order;
    });
    const TypeId type = defaultPawnType != TypeId{} ? defaultPawnType : ObjectTypeIdOf<Pawn>();
    const ObjectHandle free = FindFreeStart(world, type, starts.View());
    return free.IsNull() ? first : free;
}

Result<void> GameDirector::ApproveJoin(const PlayerJoinInfo&, StringBuilderBase&) noexcept {
    return Result<void>::Success();
}

Result<ObjectHandle> GameDirector::Login(ObjectHandle player) noexcept {
    // UE Login(SpawnPlayerController → InitNewPlayer).
    auto spawned = SpawnPlayerController(player);
    if (!spawned) {
        return spawned;
    }

    if (auto initialized = InitNewPlayer(spawned.Value()); !initialized) {
        auto destroyed = GetWorld().DestroyActor(spawned.Value());
        (void)destroyed;
        return Result<ObjectHandle>::Failure(initialized.Error());
    }

    return spawned;
}

Result<ObjectHandle> GameDirector::SpawnPlayerController(ObjectHandle player,
                                                         TypeId type) noexcept {
    World& world = GetWorld();
    if (type == TypeId{}) {
        type = playerControllerType != TypeId{} ? playerControllerType
                                                : ObjectTypeIdOf<PlayerController>();
    }

    auto spawned = world.SpawnActorDeferred(type);
    if (!spawned) {
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    // hook이 돌기 전에 정한다: 접속한 사람의 것인지와, 이을 PlayerState(44.5절).
    detail::PlayerLogin* const login =
        login_ != nullptr && login_->player == player && login_->controller.IsNull() ? login_
                                                                                     : nullptr;
    const ObjectHandle resumed =
        login != nullptr ? TakeInactivePlayerState(login->accountId) : ObjectHandle{};
    if (login != nullptr) {
        login->controller = spawned.Value();
        login->resumed = resumed;
    }

    auto prepared =
        world.With<PlayerController>(spawned.Value(), [&](PlayerController& value) noexcept {
            value.remote_ = login != nullptr && login->remote;
            value.SetPlayerState(resumed);
        });
    if (!prepared) {
        auto destroyed = world.DestroyActor(spawned.Value());
        (void)destroyed;
        Log::Error(LogGameplay, "GameDirector playerControllerType is not a PlayerController");
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto finished = world.FinishSpawning(spawned.Value()); !finished) {
        return Result<ObjectHandle>::Failure(finished.Error());
    }

    // UE InitNewPlayer → StartSpectatingOnly. 파생의 InitNewPlayer가 기본을 부르지 않아도 듣는다.
    // 맵을 여는 동안 들어온 사람만이다. 게임 중에 더한 로컬 플레이어는 바로 논다(UE도 그때는 맵
    // URL을 보지 않는다 — UGameInstance::CreateLocalPlayer).
    if (login != nullptr && !login->remote && world.State() != WorldState::Playing &&
        WantsSpectatorOnly(options_.View())) {
        SetOnlySpectator(world, spawned.Value(), true);
    }

    return spawned;
}

Result<void> GameDirector::InitNewPlayer(ObjectHandle) noexcept {
    return Result<void>::Success();
}

void GameDirector::PostLogin(ObjectHandle playerController) noexcept {
    HandleStartingNewPlayer(playerController);
}

bool GameDirector::MustSpectate(ObjectHandle controller) noexcept {
    World& world = GetWorld();
    auto playerState = world.With<Controller>(
        controller, [](Controller& value) noexcept { return value.PlayerStateHandle(); });
    if (!playerState || playerState.Value().IsNull()) {
        return false;
    }

    auto spectates = world.With<PlayerState>(
        playerState.Value(), [](PlayerState& value) noexcept { return value.IsOnlySpectator(); });
    return spectates && spectates.Value();
}

void GameDirector::StartSpectatorAt(ObjectHandle controller, const Vec3d& location,
                                    const Rotator<double>& rotation) noexcept {
    World& world = GetWorld();
    // 자리가 있는지는 Pawn을 만들기 전에 묻는다. 빈 자리만 고르는 파생은 새 Pawn이 선 자리를
    // 다시 주지 않는다.
    const bool hasStart = !FindPlayerStart(controller, StringView()).IsNull();
    SetOnlySpectator(world, controller, false);
    RestartPlayer(controller);
    if (hasStart) {
        return;
    }

    const Rotator<double> facing(rotation.pitch, rotation.yaw, 0.0);
    auto pawn = world.With<Controller>(controller, [facing](Controller& value) noexcept {
        if (!value.PawnHandle().IsNull()) {
            value.SetControlRotation(facing);
        }

        return value.PawnHandle();
    });
    if (!pawn || pawn.Value().IsNull()) {
        return;
    }

    auto moved = world.With<Pawn>(pawn.Value(), [&location, facing](Pawn& value) noexcept {
        return value.TeleportTo(location, facing.ToQuaternion());
    });
    if (!moved) {
        Log::Warning(LogGameplay, "StartSpectatorAt could not move the pawn to the view: {Error}",
                     ErrorCodeName(moved.Error()));
    }
}

void GameDirector::OnPlayerStarted(ObjectHandle) noexcept {
}

void GameDirector::HandleStartingNewPlayer(ObjectHandle playerController) noexcept {
    if (!MustSpectate(playerController)) {
        RestartPlayer(playerController);
        return;
    }

    // Pawn이 없어도 시작 자리 둘레를 읽고 받는다(UE InitNewPlayer의 UpdatePlayerStartSpot).
    const ObjectHandle start = FindPlayerStart(playerController, StringView());
    (void)GetWorld().With<PlayerController>(
        playerController,
        [start](PlayerController& value) noexcept { value.NoteStreamingOrigin(start); });
}

void GameDirector::RestartPlayer(ObjectHandle controller) noexcept {
    // UE RestartPlayer → RestartPlayerAtPlayerStart: 파괴 대기 Controller는 하지 않고, Pawn이 이미
    // 있으면 그 Pawn을 다시 Possess한다(새로 만들지 않는다).
    World& world = GetWorld();
    auto state = world.GetActorState(controller);
    if (!state || state.Value() == ActorState::PendingDestroy || MustSpectate(controller)) {
        return;
    }

    auto existing = world.With<Controller>(
        controller, [](Controller& value) noexcept { return value.PawnHandle(); });
    if (!existing) {
        return;
    }

    const ObjectHandle start = FindPlayerStart(controller, StringView());
    // Pawn을 만들지 못해도 클라이언트는 시작 자리 둘레를 읽는다.
    (void)world.With<PlayerController>(controller, [start](PlayerController& value) noexcept {
        value.NoteStreamingOrigin(start);
    });
    const bool reuse = !existing.Value().IsNull();
    auto pawn = reuse ? Result<ObjectHandle>::Success(existing.Value())
                      : SpawnDefaultPawnFor(controller, start);
    if (!pawn) {
        Log::Warning(LogGameplay, "RestartPlayer could not spawn a pawn: {Error}",
                     ErrorCodeName(pawn.Error()));
        return;
    }

    Rotator<double> rotation;
    if (!start.IsNull()) {
        if (auto transform = StartTransform(GetWorld(), start)) {
            auto rotator = Rotator<double>::TryFromQuaternion(transform.Value().rotation);
            if (rotator) {
                rotation = rotator.Value();
            }
        }
    }

    FinishRestartPlayer(controller, pawn.Value(), rotation);
    // Possess하지 못했으면 새로 만든 Pawn을 남기지 않는다(UE FailedToRestartPlayer).
    auto possessed = world.With<Controller>(
        controller, [](Controller& value) noexcept { return value.PawnHandle(); });
    if (!reuse && (!possessed || possessed.Value() != pawn.Value())) {
        auto destroyed = world.DestroyActor(pawn.Value());
        (void)destroyed;
    }
}

Result<ObjectHandle> GameDirector::SpawnDefaultPawnFor(ObjectHandle, ObjectHandle start) noexcept {
    World& world = GetWorld();
    const TypeId type = defaultPawnType != TypeId{} ? defaultPawnType : ObjectTypeIdOf<Pawn>();
    SpawnParams params;
    if (auto transform = StartTransform(world, start)) {
        params = SpawnParams::At(transform.Value());
    } else {
        // 원점은 누가 고른 자리가 아니다. 막혀 있어도 Pawn은 준다(19.2절 ERD278).
        params.spawnCollision = SpawnCollisionMethod::AdjustOrSpawn;
    }

    auto spawned = world.SpawnActorDeferred(type, params);
    if (!spawned) {
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    if (!world.With<Pawn>(spawned.Value(), [](Pawn&) noexcept {})) {
        auto destroyed = world.DestroyActor(spawned.Value());
        (void)destroyed;
        Log::Error(LogGameplay, "GameDirector defaultPawnType is not a Pawn");
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto finished = world.FinishSpawning(spawned.Value()); !finished) {
        return Result<ObjectHandle>::Failure(finished.Error());
    }

    return Result<ObjectHandle>::Success(spawned.Value());
}

void GameDirector::FinishRestartPlayer(ObjectHandle controller, ObjectHandle pawn,
                                       const Rotator<double>& startRotation) noexcept {
    // UE FinishRestartPlayer: Possess → controlRotation = 시작 방향(roll만 0).
    const Rotator<double> facing(startRotation.pitch, startRotation.yaw, 0.0);
    auto possessed =
        GetWorld().With<Controller>(controller, [pawn, facing](Controller& value) noexcept {
            auto result = value.Possess(pawn);
            if (result) {
                value.SetControlRotation(facing);
            }

            return result;
        });
    if (!possessed) {
        Log::Warning(LogGameplay, "FinishRestartPlayer could not possess the pawn: {Error}",
                     ErrorCodeName(possessed.Error()));
    }
}

void GameDirector::Logout(ObjectHandle) noexcept {
}

bool GameDirector::KeepInactivePlayerState(ObjectHandle) noexcept {
    return true;
}

ObjectHandle GameDirector::TakeInactivePlayerState(StringView accountId) noexcept {
    if (accountId.IsEmpty()) {
        return {};
    }

    World& world = GetWorld();
    for (usize index = 0; index < inactivePlayerStates_.Size(); ++index) {
        const ObjectHandle kept = inactivePlayerStates_[index];
        auto same = world.With<PlayerState>(kept, [accountId](PlayerState& state) noexcept {
            return state.AccountId() == accountId;
        });
        if (same && same.Value() && IsLiveActor(world, kept)) {
            auto removed = inactivePlayerStates_.TryRemoveAt(index);
            (void)removed;
            return kept;
        }
    }

    return {};
}

void GameDirector::AbandonLogin(const detail::PlayerLogin& login) noexcept {
    World& world = GetWorld();
    // 떼어 두면 PlayerController의 EndPlay가 Logout을 부르지 않는다(PostLogin까지 가지 않았다).
    ObjectHandle attached;
    auto detached =
        world.With<Controller>(login.controller, [&attached](Controller& value) noexcept {
            attached = value.PlayerStateHandle();
            value.SetPlayerState({});
        });
    (void)detached;
    if (!attached.IsNull() && attached != login.resumed) {
        auto destroyed = world.DestroyActor(attached);
        (void)destroyed;
    }

    if (login.resumed.IsNull() || !IsLiveActor(world, login.resumed)) {
        return;
    }

    if (auto stored = StoreInactivePlayerState(login.resumed); !stored) {
        Log::Warning(LogGameplay, "A returning player's state could not be kept: {Error}",
                     ErrorCodeName(stored.Error()));
        auto destroyed = world.DestroyActor(login.resumed);
        (void)destroyed;
    }
}

bool GameDirector::TryKeepPlayerState(ObjectHandle controller, ObjectHandle playerState) noexcept {
    World& world = GetWorld();
    auto wanted = world.With<PlayerState>(playerState, [&](PlayerState& state) noexcept {
        // 계정이 없으면(로컬 플레이어·봇·확인하지 않는 접속) 다시 찾을 열쇠가 없다.
        const StringView accountId = state.AccountId();
        if (accountId.IsEmpty() || gameState_.IsNull()) {
            return !accountId.IsEmpty();
        }

        // 같은 계정이 이미 다시 들어와 있으면 이을 사람이 없다(파괴는 프레임 끝이라 새 로그인이
        // 먼저일 수 있다).
        auto rejoined = world.With<GameState>(gameState_, [&](GameState& game) noexcept {
            for (const ObjectHandle other : game.PlayerStates()) {
                auto same =
                    world.With<PlayerState>(other, [accountId](PlayerState& value) noexcept {
                        return value.AccountId() == accountId;
                    });
                if (other != playerState && same && same.Value()) {
                    return true;
                }
            }

            return false;
        });
        return !(rejoined && rejoined.Value());
    });
    if (!wanted || !wanted.Value() || !IsLiveActor(world, playerState) ||
        !KeepInactivePlayerState(controller)) {
        return false;
    }

    auto stored = StoreInactivePlayerState(playerState);
    if (!stored) {
        Log::Warning(LogGameplay, "A leaving player's state could not be kept: {Error}",
                     ErrorCodeName(stored.Error()));
    }

    return static_cast<bool>(stored);
}

Result<void> GameDirector::StoreInactivePlayerState(ObjectHandle playerState) noexcept {
    World& world = GetWorld();
    // 실패할 수 있는 일을 먼저 한다(옛것을 파괴한 뒤에 실패하지 않게).
    if (auto pushed = inactivePlayerStates_.TryPushBack(playerState); !pushed) {
        return pushed;
    }

    auto deactivated = world.With<PlayerState>(playerState, [](PlayerState& state) noexcept {
        return state.Deactivate(InactivePlayerStateLifeSpan);
    });
    if (!deactivated) {
        RemoveInactivePlayerState(playerState);
        return deactivated;
    }

    // 같은 계정의 옛것과, 상한을 넘은 가장 오래된 것을 파괴한다. 새것은 맨 끝이다.
    usize index = 0;
    while (index + 1 < inactivePlayerStates_.Size()) {
        const ObjectHandle older = inactivePlayerStates_[index];
        auto sameAccount = world.With<PlayerState>(older, [&](PlayerState& old) noexcept {
            auto same = world.With<PlayerState>(playerState, [&old](PlayerState& state) noexcept {
                return state.AccountId() == old.AccountId();
            });
            return same && same.Value();
        });
        const bool full = inactivePlayerStates_.Size() > MaxInactivePlayerStates;
        if (sameAccount && !sameAccount.Value() && !full) {
            ++index;
            continue;
        }

        auto removed = inactivePlayerStates_.TryRemoveAt(index);
        (void)removed;
        auto destroyed = world.DestroyActor(older);
        (void)destroyed;
    }

    return Result<void>::Success();
}

void GameDirector::RemoveInactivePlayerState(ObjectHandle playerState) noexcept {
    for (usize index = 0; index < inactivePlayerStates_.Size(); ++index) {
        if (inactivePlayerStates_[index] == playerState) {
            auto removed = inactivePlayerStates_.TryRemoveAt(index);
            (void)removed;
            return;
        }
    }
}

Result<void> GameDirector::OnFrameworkPreAwake() noexcept {
    // GameState를 만들고 InitGameState(UE PreInitializeComponents — GameModeBase.cpp:116–144).
    World& world = GetWorld();
    const TypeId type = gameStateType != TypeId{} ? gameStateType : ObjectTypeIdOf<GameState>();
    const TypeId directorType = GetType().Id();
    auto spawned = world.SpawnActorDeferred(type);
    if (!spawned) {
        // Actor가 아니거나 등록되지 않은 타입이다(19.7절 — InvalidArgument).
        Log::Error(LogGameplay, "GameDirector gameStateType could not be spawned: {Error}",
                   ErrorCodeName(spawned.Error()));
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // World는 TypeRegistry를 내보이지 않으므로 빌림으로 파생을 판정한다(19.7절).
    auto initialized =
        world.With<GameState>(spawned.Value(), [directorType](GameState& state) noexcept {
            state.SetDirectorType(directorType);
        });
    if (!initialized) {
        auto destroyed = world.DestroyActor(spawned.Value());
        (void)destroyed;
        Log::Error(LogGameplay, "GameDirector gameStateType is not a GameState");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto finished = world.FinishSpawning(spawned.Value()); !finished) {
        return finished;
    }

    gameState_ = spawned.Value();
    return Result<void>::Success();
}

Result<void> GameDirector::OnFrameworkPostAwake() noexcept {
    if (auto* gameplay = GetWorld().GetSubsystem<GameplayWorldSubsystem>()) {
        gameplay->director_ = Handle();
    }

    postAwake_ = true;
    return Result<void>::Success();
}

void GameDirector::OnFrameworkEndPlay(EndPlayReason) noexcept {
    World& world = GetWorld();
    auto* gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    if (gameplay != nullptr && gameplay->director_ == Handle()) {
        gameplay->director_ = {};
    }

    // PreAwake가 만든 GameState를 Spawn 실패(PostAwake 전 실패)에서 되돌린다(17.8절 — 이 자리가
    // 있는 이유). 정상 정리에서는 GameState가 자기 수명대로 남는다(UE도 GameMode 파괴가 GameState를
    // 지우지 않는다).
    if (!postAwake_ && !gameState_.IsNull()) {
        auto destroyed = world.DestroyActor(gameState_);
        (void)destroyed;
        gameState_ = {};
    }
}

// --- GameState ---

GameState::GameState(Allocator& allocator) noexcept : Actor(allocator), playerStates_(allocator) {
    PrimaryReplication().enabled = true;
    PrimaryReplication().filter = NetFilterKind::Always;
    PrimaryReplication().replicateTransform = false;
}

GameState::~GameState() noexcept = default;

Result<void> GameState::AddPlayerState(ObjectHandle playerState) noexcept {
    for (ObjectHandle existing : playerStates_) {
        if (existing == playerState) {
            return Result<void>::Success();
        }
    }

    return playerStates_.TryPushBack(playerState);
}

void GameState::RemovePlayerState(ObjectHandle playerState) noexcept {
    for (usize index = 0; index < playerStates_.Size(); ++index) {
        if (playerStates_[index] == playerState) {
            auto removed = playerStates_.TryRemoveAt(index);
            (void)removed;
            return;
        }
    }
}

Result<void> GameState::HandleBeginPlay() noexcept {
    // 이미 시작했으면 다시 시작하지 않는다(DispatchBeginPlay도 WrongContext다 — 상태 불변).
    // 클라이언트의 hasBegunPlay_는 서버의 값이라 이쪽이 시작했는지를 말하지 않는다.
    const bool authority = GetWorld().HasAuthority();
    if (matchStarted_ || (authority && hasBegunPlay_)) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    // UE HandleBeginPlay(GameStateBase.cpp:205–211): bReplicatedHasBegunPlay → NotifyBeginPlay
    // (Actor DispatchBeginPlay) → NotifyMatchStarted.
    if (authority) {
        hasBegunPlay_ = true;
        ROCKS_NET_DIRTY(hasBegunPlay_);
    }

    if (auto dispatched = GetWorld().DispatchBeginPlay(); !dispatched) {
        if (authority) {
            hasBegunPlay_ = false;
            ROCKS_NET_DIRTY(hasBegunPlay_);
        }

        return dispatched;
    }

    matchStarted_ = true;
    NotifyGameStarted();
    return Result<void>::Success();
}

void GameState::SetDirectorType(TypeId type) noexcept {
    directorType_ = ClassRef<GameDirector>(type);
    ROCKS_NET_DIRTY(directorType_);
}

void GameState::OnHasBegunPlayReplicated() noexcept {
    auto* gameplay = GetWorld().GetSubsystem<GameplayWorldSubsystem>();
    if (!hasBegunPlay_ || gameplay == nullptr) {
        return;
    }

    if (gameplay->ReplicatedBeginPlay() != ReplicatedBeginPlayState::Started) {
        gameplay->RequestReplicatedBeginPlay();
        return;
    }

    // World는 앞선 GameState로 이미 시작했다(서버가 GameState를 다시 만들었다).
    if (!matchStarted_) {
        matchStarted_ = true;
        NotifyGameStarted();
    }
}

Result<void> GameState::OnFrameworkPostAwake() noexcept {
    World& world = GetWorld();
    if (auto* gameplay = world.GetSubsystem<GameplayWorldSubsystem>()) {
        gameplay->gameState_ = Handle();
        // 재생성된 GameState는 옛 GameState의 EndPlay가 비운 Director 칸을 다시 채운다(UE는 반사
        // 참조 교체로 GameMode::GameState가 새 객체를 가리킨다 — EngineRuntime 41.2절). 보통
        // Spawn은 Director가 SpawnGameState 뒤에 같은 값을 쓴다.
        const ObjectHandle self = Handle();
        if (!gameplay->director_.IsNull()) {
            auto linked = world.With<GameDirector>(gameplay->director_,
                                                   [self](GameDirector& director) noexcept {
                                                       if (director.gameState_.IsNull()) {
                                                           director.gameState_ = self;
                                                       }
                                                   });
            (void)linked;
        }
    }

    return CollectPlayerStates();
}

Result<void> GameState::CollectPlayerStates() noexcept {
    // 이미 있는 PlayerState를 Spawn 순번으로 모은다(UE GameStateBase.cpp:54–75 — UE는 순회 순서).
    World& world = GetWorld();
    playerStates_.Clear();
    Result<void> collected = Result<void>::Success();
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (!collected || !IsLiveActor(world, actor)) {
            return;
        }

        // GameDirector가 간직한 것은 참여자가 아니다.
        auto active = world.With<PlayerState>(
            actor, [](PlayerState& state) noexcept { return !state.IsInactive(); });
        if (!active || !active.Value()) {
            return;
        }

        collected = AddPlayerState(actor);
    });
    if (!collected) {
        return collected;
    }

    // 작은 목록이라 삽입 정렬이다.
    for (usize index = 1; index < playerStates_.Size(); ++index) {
        const ObjectHandle current = playerStates_[index];
        const uint64 order = SpawnOrderOf(world, current);
        usize at = index;
        while (at > 0 && SpawnOrderOf(world, playerStates_[at - 1]) > order) {
            playerStates_[at] = playerStates_[at - 1];
            --at;
        }

        playerStates_[at] = current;
    }

    return Result<void>::Success();
}

void GameplayWorldSubsystem::ChooseReceivedGameState(ObjectHandle ending) noexcept {
    world_->ForEachActor([&](ObjectHandle actor) noexcept {
        if (actor == ending || !gameState_.IsNull() || !IsLiveActor(*world_, actor)) {
            return;
        }

        auto collected = world_->With<GameState>(
            actor, [](GameState& state) noexcept { return state.CollectPlayerStates(); });
        if (collected) {
            gameState_ = actor;
        }
    });
}

void GameState::OnFrameworkEndPlay(EndPlayReason) noexcept {
    World& world = GetWorld();
    auto* gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    if (gameplay == nullptr) {
        return;
    }

    const ObjectHandle self = Handle();
    if (gameplay->gameState_ == self) {
        gameplay->gameState_ = {};
        if (!world.HasAuthority()) {
            // 서버가 다시 만들었고 옛것인 이쪽이 더 늦게 왔을 수 있다. 가려졌던 새것을 쓴다.
            gameplay->ChooseReceivedGameState(self);
        }
    }

    if (world.IsEndedForRegeneration(self)) {
        // 새 객체가 RemapRegenerationHandles에서 가져간다.
        gameplay->regeneratedGameState_ = {self, DirectorType(), hasBegunPlay_, matchStarted_};
    }

    // Director의 handle도 비운다(GameStateHandle "없으면 null" 계약).
    if (!gameplay->director_.IsNull()) {
        auto cleared =
            world.With<GameDirector>(gameplay->director_, [self](GameDirector& director) noexcept {
                if (director.gameState_ == self) {
                    director.gameState_ = {};
                }
            });
        (void)cleared;
    }
}

// --- PlayerState ---

PlayerState::PlayerState(Allocator& allocator) noexcept
    : Actor(allocator), playerName_(allocator), accountId_(allocator) {
    PrimaryReplication().enabled = true;
    PrimaryReplication().filter = NetFilterKind::Always;
    PrimaryReplication().replicateTransform = false;
}

PlayerState::~PlayerState() noexcept = default;

Result<void> PlayerState::OnFrameworkPostAwake() noexcept {
    World& world = GetWorld();
    auto* gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    if (gameplay == nullptr) {
        return Result<void>::Success();
    }

    // 간직하던 것이 재생성됐다. 옛것의 EndPlay가 목록에서 뺐으므로 다시 넣는다(41.2절).
    if (inactive_) {
        if (gameplay->Director().IsNull()) {
            return Result<void>::Success();
        }

        const ObjectHandle inactive = Handle();
        return world.With<GameDirector>(gameplay->Director(),
                                        [inactive](GameDirector& director) noexcept {
                                            return director.StoreInactivePlayerState(inactive);
                                        });
    }

    // Director가 번호를 매기고(1부터) GameState 목록에 들어간다(UE PlayerState.cpp:139–150).
    // 재생성된 것은 번호를 물려받았다.
    if (playerId_ == 0 && !gameplay->Director().IsNull()) {
        auto id =
            world.With<GameDirector>(gameplay->Director(), [](GameDirector& director) noexcept {
                return director.AllocatePlayerId();
            });
        if (id) {
            playerId_ = id.Value();
            ROCKS_NET_DIRTY(playerId_);
        }
    }

    if (gameplay->GameStateHandle().IsNull()) {
        return Result<void>::Success();
    }

    const ObjectHandle self = Handle();
    return world.With<GameState>(gameplay->GameStateHandle(), [self](GameState& state) noexcept {
        return state.AddPlayerState(self);
    });
}

Result<void> PlayerState::Deactivate(double lifeSpanSeconds) noexcept {
    if (auto owned = SetOwner({}); !owned) {
        return owned;
    }

    if (auto limited = SetLifeSpan(lifeSpanSeconds); !limited) {
        return limited;
    }

    pawn_ = {};
    SetInactive(true);
    World& world = GetWorld();
    auto* gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    if (gameplay != nullptr && !gameplay->GameStateHandle().IsNull()) {
        const ObjectHandle self = Handle();
        auto removed =
            world.With<GameState>(gameplay->GameStateHandle(), [self](GameState& state) noexcept {
                state.RemovePlayerState(self);
            });
        (void)removed;
    }

    return Result<void>::Success();
}

Result<void> PlayerState::Reactivate(ObjectHandle controller) noexcept {
    World& world = GetWorld();
    auto* gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    const ObjectHandle self = Handle();
    if (auto owned = SetOwner(controller); !owned) {
        return owned;
    }

    // 재생성된 PlayerController가 쓰던 것을 다시 이을 때는 LifeSpan을 건드리지 않는다.
    if (inactive_) {
        if (auto released = SetLifeSpan(0.0); !released) {
            return released;
        }
    }

    if (gameplay != nullptr && !gameplay->GameStateHandle().IsNull()) {
        auto added =
            world.With<GameState>(gameplay->GameStateHandle(), [self](GameState& state) noexcept {
                return state.AddPlayerState(self);
            });
        if (!added) {
            return added;
        }
    }

    SetInactive(false);
    return Result<void>::Success();
}

Result<void> PlayerState::SetPlayerName(StringView name) noexcept {
    if (name.ByteCount() > MaxNameBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (playerName_.View() == name) {
        return Result<void>::Success();
    }

    if (auto copied = playerName_.TryAssign(name); !copied) {
        return copied;
    }

    ROCKS_NET_DIRTY(playerName_);
    return Result<void>::Success();
}

Result<void> PlayerState::SetAccountId(StringView accountId) noexcept {
    if (accountId.ByteCount() > MaxAccountIdBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto copied = accountId_.TryAssign(accountId); !copied) {
        return copied;
    }

    ROCKS_NET_DIRTY(accountId_);
    return Result<void>::Success();
}

void PlayerState::SetIsSpectator(bool spectator) noexcept {
    isSpectator_ = spectator;
    ROCKS_NET_DIRTY(isSpectator_);
}

void PlayerState::SetIsOnlySpectator(bool spectator) noexcept {
    isOnlySpectator_ = spectator;
    ROCKS_NET_DIRTY(isOnlySpectator_);
}

void PlayerState::SetIsBot(bool bot) noexcept {
    isBot_ = bot;
    ROCKS_NET_DIRTY(isBot_);
}

void PlayerState::SetInactive(bool inactive) noexcept {
    inactive_ = inactive;
    ROCKS_NET_DIRTY(inactive_);
}

void PlayerState::OnInactiveReplicated() noexcept {
    auto* gameplay = GetWorld().GetSubsystem<GameplayWorldSubsystem>();
    if (gameplay == nullptr || gameplay->GameStateHandle().IsNull()) {
        return; // GameState가 오면 있는 것을 모은다
    }

    const ObjectHandle self = Handle();
    auto listed = GetWorld().With<GameState>(gameplay->GameStateHandle(),
                                             [this, self](GameState& state) noexcept {
                                                 if (inactive_) {
                                                     state.RemovePlayerState(self);
                                                     return Result<void>::Success();
                                                 }

                                                 return state.AddPlayerState(self);
                                             });
    if (!listed) {
        Log::Error(LogGameplay, "A returning player could not be added to the game state: {Error}",
                   ErrorCodeName(listed.Error()));
    }
}

void PlayerState::SaveForRegeneration(GameplayWorldSubsystem& gameplay) noexcept {
    detail::PlayerStateRecord record(gameplay.regeneratedStates_.GetAllocator());
    record.object = Handle();
    record.playerId = playerId_;
    record.isSpectator = isSpectator_;
    record.isOnlySpectator = isOnlySpectator_;
    record.isBot = isBot_;
    record.inactive = inactive_;
    auto saved = record.playerName.TryAssign(playerName_.View());
    if (saved) {
        saved = record.accountId.TryAssign(accountId_.View());
    }

    if (saved) {
        saved = gameplay.regeneratedStates_.TryPushBack(Move(record));
    }

    if (!saved) {
        Log::Warning(LogGameplay,
                     "A player state lost its name, account and id in regeneration ({Error})",
                     ErrorCodeName(saved.Error()));
    }
}

void PlayerState::OnFrameworkEndPlay(EndPlayReason) noexcept {
    World& world = GetWorld();
    auto* gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    if (gameplay == nullptr) {
        return;
    }

    const ObjectHandle self = Handle();
    if (world.IsEndedForRegeneration(self)) {
        // 새 객체가 RemapRegenerationHandles에서 가져간다.
        SaveForRegeneration(*gameplay);
    }

    if (inactive_ && !gameplay->Director().IsNull()) {
        // LifeSpan이 다했거나 게임이 직접 파괴했다.
        auto dropped =
            world.With<GameDirector>(gameplay->Director(), [self](GameDirector& director) noexcept {
                director.RemoveInactivePlayerState(self);
            });
        (void)dropped;
    }

    if (gameplay->GameStateHandle().IsNull()) {
        return;
    }

    auto removed =
        world.With<GameState>(gameplay->GameStateHandle(),
                              [self](GameState& state) noexcept { state.RemovePlayerState(self); });
    (void)removed;
}

} // namespace rocks

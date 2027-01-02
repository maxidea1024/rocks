#include "PlayerLogin.h"

#include <Core/Diagnostics/Log.h>
#include <Gameplay/Components/PawnMovementComponent.generated.h>
#include <Gameplay/Components/PawnMovementComponent.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/GameState.generated.h>
#include <Gameplay/GameState.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <World/Actor.generated.h>
#include <World/Camera/CameraComponent.generated.h>
#include <World/Physics/MoveOptions.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

// Controller·AiController·PlayerController·Pawn이다(Docs/Design/EngineRuntime 20절,
// S12).
namespace rocks {

namespace {

// actor의 root SceneComponent 월드 Transform이다(root가 없으면 NotFound).
Result<Transform> RootWorldTransform(World& world, ObjectHandle actor) noexcept {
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

// root 회전(없으면 0)이다.
Rotator<double> RootRotation(World& world, ObjectHandle actor) noexcept {
    auto transform = RootWorldTransform(world, actor);
    if (!transform) {
        return Rotator<double>();
    }

    auto rotator = Rotator<double>::TryFromQuaternion(transform.Value().rotation);
    return rotator ? rotator.Value() : Rotator<double>();
}

} // namespace

const char* ControllerStateName(ControllerState state) noexcept {
    switch (state) {
    case ControllerState::Inactive:
        return "Inactive";
    case ControllerState::Playing:
        return "Playing";
    case ControllerState::Spectating:
        return "Spectating";
    }

    return "Unknown";
}

// --- Controller ---

Controller::Controller(Allocator& allocator) noexcept : Actor(allocator) {
}

Controller::~Controller() noexcept = default;

Result<void> Controller::Possess(ObjectHandle pawn) noexcept {
    World& world = GetWorld();
    // 권한 확인(UE Possess — 서버·standalone만).
    if (!world.HasAuthority()) {
        Log::Warning(LogGameplay, "Possess denied in world {World}: no authority ({Code})",
                     world.Name(), DiagPossessDeniedNoAuthority);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto state = world.GetActorState(pawn);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    if (state.Value() == ActorState::PendingDestroy ||
        !world.With<Pawn>(pawn, [](Pawn&) noexcept {})) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ObjectHandle previous = PawnHandle();
    if (auto possessed = OnPossess(pawn); !possessed) {
        return possessed;
    }

    if (PawnHandle() != previous) {
        OnNewPawn(PawnHandle());
        OnPossessedPawnChanged(previous, PawnHandle());
    }

    return Result<void>::Success();
}

Result<void> Controller::OnPossess(ObjectHandle pawn) noexcept {
    // UE OnPossess(Controller.cpp:495–540): 기존 Pawn → 대상의 기존 Controller → PossessedBy →
    // SetPawn → ControlRotation → Restart.
    World& world = GetWorld();
    if (!PawnHandle().IsNull() && PawnHandle() != pawn) {
        UnPossess();
    }

    auto holder = world.With<Pawn>(pawn, [](Pawn& value) noexcept { return value.controller_; });
    if (holder && !holder.Value().IsNull()) {
        if (holder.Value() == Handle()) {
            UnPossess();
        } else {
            auto released = world.With<Controller>(
                holder.Value(), [](Controller& other) noexcept { other.UnPossess(); });
            (void)released;
        }
    }

    const ObjectHandle self = Handle();
    const ObjectHandle playerState = PlayerStateHandle();
    auto linked = world.With<Pawn>(
        pawn, [self, playerState](Pawn& value) noexcept { value.PossessedBy(self, playerState); });
    if (!linked) {
        return linked;
    }

    SetPawn(pawn);
    ++possessCount_;
    ROCKS_NET_DIRTY(possessCount_);
    if (!playerState.IsNull()) {
        auto noted = world.With<PlayerState>(
            playerState, [pawn](PlayerState& state) noexcept { state.pawn_ = pawn; });
        (void)noted;
    }

    RestartPawn(pawn);
    // OnRestart가 조종을 그만두거나 다른 Pawn으로 옮겼으면 이 Pawn을 준비하지 않는다.
    if (PawnHandle() == pawn) {
        BeginControl(pawn);
    }

    return Result<void>::Success();
}

void Controller::RestartPawn(ObjectHandle pawn) noexcept {
    World& world = GetWorld();
    SetControlRotation(RootRotation(world, pawn));
    auto restarted = world.With<Pawn>(pawn, [](Pawn& value) noexcept { value.Restart(); });
    (void)restarted;
}

void Controller::UnPossess() noexcept {
    const ObjectHandle previous = PawnHandle();
    if (previous.IsNull()) {
        return;
    }

    if (!GetWorld().HasAuthority()) {
        Log::Warning(LogGameplay, "UnPossess denied in world {World}: no authority ({Code})",
                     GetWorld().Name(), DiagPossessDeniedNoAuthority);
        return;
    }

    OnUnPossess();
    if (PawnHandle() != previous) {
        OnNewPawn(PawnHandle());
        OnPossessedPawnChanged(previous, PawnHandle());
    }
}

void Controller::OnUnPossess() noexcept {
    // UE OnUnPossess(Controller.cpp:386–419): Pawn UnPossessed → SetPawn(null).
    World& world = GetWorld();
    auto released =
        world.With<Pawn>(PawnHandle(), [](Pawn& value) noexcept { value.UnPossessed(); });
    (void)released;
    if (!PlayerStateHandle().IsNull()) {
        auto noted = world.With<PlayerState>(PlayerStateHandle(),
                                             [](PlayerState& state) noexcept { state.pawn_ = {}; });
        (void)noted;
    }

    SetPawn({});
    EndControl();
}

void Controller::SetPawn(ObjectHandle pawn) noexcept {
    if (PawnHandle() == pawn) {
        return;
    }

    if (!PawnHandle().IsNull()) {
        RemovePawnTickDependency(PawnHandle());
    }

    pawn_ = WeakObjectRef<Pawn>(pawn);
    ROCKS_NET_DIRTY(pawn_);
    if (!pawn.IsNull()) {
        AddPawnTickDependency(pawn);
    }
}

void Controller::SetPlayerState(ObjectHandle playerState) noexcept {
    playerState_ = WeakObjectRef<PlayerState>(playerState);
    ROCKS_NET_DIRTY(playerState_);
}

void Controller::AddPawnTickDependency(ObjectHandle pawn) noexcept {
    // 한쪽이 OnTick을 켜지 않았으면 World가 InvalidArgument로 거절한다 — 걸 간선이 없으므로
    // 무시한다(UE bCanEverTick, 20.8절).
    World& world = GetWorld();
    bool needsPawnEdge = true;
    auto movement = world.With<Pawn>(
        pawn, [](Pawn& value) noexcept { return value.MovementComponentHandle(); });
    if (movement && !movement.Value().IsNull()) {
        tickMovement_ = movement.Value();
        auto added = world.AddTickPrerequisite(TickPoint{movement.Value()}, TickPoint{Handle()},
                                               TickEdgeSource::Framework);
        if (added) {
            // 이동 컴포넌트가 Pawn보다 먼저 Tick하면 Pawn은 이미 이동 뒤라 간선이 필요 없다.
            auto beforeOwner = world.With<PawnMovementComponent>(
                movement.Value(), [](PawnMovementComponent& component) noexcept {
                    return component.TicksBeforeOwner();
                });
            needsPawnEdge = !(beforeOwner && beforeOwner.Value());
        }
    }

    if (needsPawnEdge) {
        auto added = world.AddTickPrerequisite(TickPoint{pawn}, TickPoint{Handle()},
                                               TickEdgeSource::Framework);
        (void)added;
    }
}

void Controller::RemovePawnTickDependency(ObjectHandle pawn) noexcept {
    // 없는 간선은 NotFound다 — 걸지 않았던 쪽이므로 무시한다.
    tickMovement_ = {};
    World& world = GetWorld();
    auto movement = world.With<Pawn>(
        pawn, [](Pawn& value) noexcept { return value.MovementComponentHandle(); });
    if (movement && !movement.Value().IsNull()) {
        auto removed = world.RemoveTickPrerequisite(TickPoint{movement.Value()},
                                                    TickPoint{Handle()}, TickEdgeSource::Framework);
        (void)removed;
    }

    auto removed = world.RemoveTickPrerequisite(TickPoint{pawn}, TickPoint{Handle()},
                                                TickEdgeSource::Framework);
    (void)removed;
}

void Controller::PawnPendingDestroy(ObjectHandle pawn) noexcept {
    // 클라이언트는 연결만 푼다. 받은 필드에는 옛 handle이 남으므로 끝나는 중임을 따로 알린다.
    if (!GetWorld().HasAuthority()) {
        LinkReplicated(pawn);
        return;
    }

    // UE PawnPendingDestroy(Controller.cpp:421–440).
    if (pawn != PawnHandle()) {
        return;
    }

    UnPossess();
    state_ = ControllerState::Inactive;
    if (PlayerStateHandle().IsNull()) {
        auto destroyed = GetWorld().DestroyActor(Handle());
        (void)destroyed;
    }
}

Result<void> Controller::OnFrameworkPostAwake() noexcept {
    World& world = GetWorld();
    auto* gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    // 클라이언트의 PlayerState는 서버가 보낸다. 여기서 만들거나 이으면 받은 값을 덮는다.
    if (!world.HasAuthority()) {
        return gameplay != nullptr ? gameplay->controllers_.TryPushBack(Handle())
                                   : Result<void>::Success();
    }

    // 다시 들어온 플레이어(GameDirector::SpawnPlayerController — 44.5절)나 재생성된
    // PlayerController(GameInstance::RemapPlayers — 41.2절)는 이을 PlayerState가 정해져 있다.
    if (!PlayerStateHandle().IsNull()) {
        const ObjectHandle self = Handle();
        auto linked =
            world.With<PlayerState>(PlayerStateHandle(), [self](PlayerState& state) noexcept {
                return state.Reactivate(self);
            });
        if (!linked) {
            return linked;
        }
    }

    if (wantsPlayerState && PlayerStateHandle().IsNull()) {
        // PlayerState 생성(UE InitPlayerState — Owner = 이 Controller). 타입은 Director의
        // playerStateType(비면 PlayerState).
        TypeId type = ObjectTypeIdOf<PlayerState>();
        if (gameplay != nullptr && !gameplay->Director().IsNull()) {
            auto chosen =
                world.With<GameDirector>(gameplay->Director(), [](GameDirector& director) noexcept {
                    return director.PlayerStateType();
                });
            if (chosen && chosen.Value() != TypeId{}) {
                type = chosen.Value();
            }
        }

        SpawnParams params;
        params.owner = Handle();
        auto spawned = world.SpawnActorDeferred(type, params);
        if (!spawned || !world.With<PlayerState>(spawned.Value(), [](PlayerState&) noexcept {})) {
            if (spawned) {
                auto destroyed = world.DestroyActor(spawned.Value());
                (void)destroyed;
            }

            Log::Error(LogGameplay, "Controller could not create its PlayerState");
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto finished = world.FinishSpawning(spawned.Value()); !finished) {
            return finished;
        }

        SetPlayerState(spawned.Value());
    }

    if (gameplay != nullptr) {
        return gameplay->controllers_.TryPushBack(Handle());
    }

    return Result<void>::Success();
}

void Controller::LeaveGame(bool ending) noexcept {
    // UE AController::Destroyed는 PlayerState가 있을 때만 Logout한다(Controller.cpp:597).
    World& world = GetWorld();
    auto* gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    if (leftGame_ || PlayerStateHandle().IsNull() || gameplay == nullptr ||
        gameplay->Director().IsNull()) {
        return;
    }

    leftGame_ = true;
    const ObjectHandle self = Handle();
    const ObjectHandle playerState = PlayerStateHandle();
    auto kept = world.With<GameDirector>(
        gameplay->Director(), [self, playerState, ending](GameDirector& director) noexcept {
            if (director.login_ != nullptr && director.login_->controller == self) {
                // 끝나지 못한 로그인이다. AbandonLogin이 정리한다.
                return director.login_->resumed == playerState;
            }

            director.Logout(self);
            return !ending && director.TryKeepPlayerState(self, playerState);
        });
    if (kept && kept.Value()) {
        SetPlayerState({});
    }
}

void Controller::OnFrameworkEndPlay(EndPlayReason reason) noexcept {
    // Logout → PlayerState 간직 또는 파괴 → UnPossess(Pawn은 남는다) → 등록 해제(20.3절).
    World& world = GetWorld();
    auto* gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    const ObjectHandle self = Handle();
    if (!world.HasAuthority()) {
        // PlayerState와 Pawn은 서버가 없앤다.
        ReleaseReplicated();
    } else if (HasPlayer() && world.IsEndedForRegeneration(self)) {
        // 나가는 것이 아니다. 새 PlayerController가 PlayerState를 잇는다(41.2절).
        SetPlayerState({});
    } else {
        // World가 끝나는 중이면 간직하지 않는다(목록은 World와 함께 없어진다 — 44.12절).
        LeaveGame((gameplay != nullptr && gameplay->closing_) ||
                  reason != EndPlayReason::Destroyed);
    }

    if (world.HasAuthority()) {
        if (!PlayerStateHandle().IsNull()) {
            auto destroyed = world.DestroyActor(PlayerStateHandle());
            (void)destroyed;
            SetPlayerState({});
        }

        UnPossess();
    }

    if (gameplay != nullptr) {
        if (gameplay->receivedController_ == self) {
            gameplay->receivedController_ = {};
        }

        for (usize index = 0; index < gameplay->controllers_.Size(); ++index) {
            if (gameplay->controllers_[index] == self) {
                auto removed = gameplay->controllers_.TryRemoveAt(index);
                (void)removed;
                break;
            }
        }
    }
}

// --- PlayerController ---

PlayerController::PlayerController(Allocator& allocator) noexcept
    : Controller(allocator), streamingSourceShapes(allocator), clickKeys(allocator),
      inputInterceptors_(allocator), screenKeys_(allocator), takenKeys_(allocator),
      actionInput_(allocator), actionBindings_(allocator), haptics_(allocator),
      inputAssets_(allocator), inputStack_(allocator), inputLayers_(allocator),
      stackConsumed_(allocator), actorComponents_(allocator), controllerComponents_(allocator),
      tickedComponents_(allocator) {
    wantsPlayerState = true;
    PrimaryReplication().enabled = true;
    PrimaryReplication().filter = NetFilterKind::OwnerOnly;
    PrimaryReplication().replicateTransform = false;
    // pause 중에도 Tick한다(UE PlayerController.cpp:204 — TickPlayerInput·Tick).
    PrimaryTick().tick = true;
    PrimaryTick().tickWhenPaused = true;
}

PlayerController::~PlayerController() noexcept = default;

void PlayerController::SetRemotePlayer(ObjectHandle player) noexcept {
    player_ = player;
    remote_ = true;
}

void PlayerController::SetPlayer(ObjectHandle localPlayer, const input::InputState* source,
                                 uint32 gamepad, input::InputUserSettings* userSettings) noexcept {
    player_ = localPlayer;
    inputSource_ = source;
    gamepad_ = gamepad;
    actionInput_.SetUserSettings(userSettings);
    playerInput_ = input::InputState();
    gestures_.Reset();
}

Result<void> PlayerController::AddInputInterceptor(PlayerInputInterceptor& interceptor) noexcept {
    if (interceptingInput_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    return inputInterceptors_.Contains(&interceptor)
               ? Result<void>::Failure(ErrorCode::AlreadyExists)
               : inputInterceptors_.TryPushBack(&interceptor);
}

Result<void>
PlayerController::RemoveInputInterceptor(PlayerInputInterceptor& interceptor) noexcept {
    if (interceptingInput_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    for (usize index = 0; index < inputInterceptors_.Size(); ++index) {
        if (inputInterceptors_[index] == &interceptor) {
            return inputInterceptors_.TryRemoveAt(index);
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

void PlayerController::OnTick(const TickContext& context) noexcept {
    // ① TickPlayerInput → ② OnPlayerTick(pause 중 생략) → ③ OnControllerTick(UE
    // PlayerController.cpp:5504–5519, 5636–5685).
    playerInput_ = inputSource_ != nullptr ? *inputSource_ : input::InputState();
    interceptingInput_ = true;
    for (PlayerInputInterceptor* const interceptor : inputInterceptors_) {
        interceptor->OnPlayerInput(*this, playerInput_);
    }

    interceptingInput_ = false;

    // 마우스와 손가락이 가리킨 World의 것에 알린다(UE InputTouch·InputKey는 PlayerInput이 받는
    // 즉시, 들어옴·나감은 TickPlayerInput에서 한다).
    DispatchPointers();
    // 제스처 인식은 입력 스냅숏 다음이다(UE UPlayerInput이 FGestureRecognizer를 부르는 자리).
    if (gestureRecognizerEnabled_) {
        gestures_.Update(playerInput_, static_cast<float>(context.unscaledDeltaSeconds));
    }

    // 입력 액션: 평가 → 전달 → 전달 뒤 정리(Docs/Design/InputActions 5.1절). pause 중에도 한다(막는
    // 것은 액션의 triggerWhenPaused다).
    input::ActionEvalContext actionContext;
    actionContext.deltaSeconds = context.unscaledDeltaSeconds;
    actionContext.timeDilation = GetWorld().Clock().TimeScale();
    actionContext.paused = context.paused;
    actionContext.hasPlayer = true;
    actionContext.gamepad = gamepad_;
    actionContext.gestures = gestureRecognizerEnabled_ ? &gestures_ : nullptr;
    if (!cameraDirector_.IsNull()) {
        auto viewed = GetWorld().With<CameraDirector>(
            cameraDirector_, [&actionContext](CameraDirector& camera) noexcept {
                actionContext.fov = static_cast<float>(camera.View().fov);
            });
        (void)viewed;
    }

    // 평가기에서 직접 뺀 에셋 컨텍스트의 lease를 놓는다(5.4절).
    ReleaseRemovedInputAssets();
    auto evaluated = actionInput_.Evaluate(playerInput_, actionContext);
    if (!evaluated && !inputEvaluationFailing_) {
        Log::Warning(LogGameplay,
                     "Input action evaluation failed: {Error}; it evaluated with the previous "
                     "mappings or dropped event records ({Code})",
                     ErrorCodeName(evaluated.Error()), DiagInputEvaluationFailed);
    }

    inputEvaluationFailing_ = !evaluated;

    // 입력 스택을 쌓아 위층부터 전달한다(InputActions 5.5절).
    DispatchInputStack();
    actionInput_.FinishDispatch();
    // 시점 입력 무시 중이면 이번 Tick에 모은 입력을 버린다(UE PostProcessInput — 37.5절).
    if (IsLookInputIgnored()) {
        rotationInput_ = Rotator<double>();
    }

    // 진동 합성(Docs/Design/InputActions 6.3절 — UE ProcessForceFeedbackAndHaptics). 전달 뒤라 이번
    // 틱 콜백이 시작한 효과도 기여한다. pause 중 deltaSeconds는 unscaled delta다(TickWhenPaused).
    if (player_.IsNull() || remote_) {
        motorOutput_ = {};
    } else {
        input::HapticUpdateContext hapticContext;
        hapticContext.deltaSeconds = context.deltaSeconds;
        hapticContext.unscaledDeltaSeconds = context.unscaledDeltaSeconds;
        hapticContext.paused = context.paused;
        hapticContext.scale = hapticScale_;
        hapticContext.enabled = hapticsEnabled_;
        if (!context.paused) {
            hapticContext.worldMotors = WorldMotorValues();
        }

        motorOutput_ = haptics_.Update(hapticContext);
    }

    if (!context.paused) {
        // UE UpdateRotation(PlayerController.cpp:2328–2366 — 로컬 Controller만).
        if (IsLocalController()) {
            UpdateRotation(context.deltaSeconds);
        }

        OnPlayerTick(context);
        TickControllerComponents(context);
    }

    OnControllerTick(context);
    // 다 쓴 시점 입력을 비운다(UE TickActor 끝 — pause 중에도).
    rotationInput_ = Rotator<double>();
}

input::MotorValues PlayerController::WorldMotorValues() noexcept {
    auto* gameplay = GetWorld().GetSubsystem<GameplayWorldSubsystem>();
    if (gameplay == nullptr || gameplay->WorldHaptics().Count() == 0) {
        return {};
    }

    // UE GetFocalLocation이다: 조종하는 Pawn, 없으면 시작했거나 Pawn을 잃은 자리다.
    Vec3d location = StreamingOrigin();
    bool placed = HasStreamingOrigin();
    if (!PawnHandle().IsNull()) {
        (void)GetWorld().With<Actor>(PawnHandle(), [&](Actor& pawn) noexcept {
            if (!pawn.RootComponent().IsNull()) {
                location = pawn.ActorLocation();
                placed = true;
            }
        });
    }

    return placed ? gameplay->WorldHaptics().Accumulate(GetWorld(), location)
                  : input::MotorValues{};
}

void PlayerController::UpdateRotation(double deltaSeconds) noexcept {
    // view += 입력 → 시점 제한은 CameraDirector가 한다(UE는 PlayerCameraManager가 없으면 입력을
    // 더하지 않는다).
    Rotator<double> delta = rotationInput_;
    Rotator<double> view = ControlRotation();
    if (!cameraDirector_.IsNull()) {
        auto processed =
            GetWorld().With<CameraDirector>(cameraDirector_, [&](CameraDirector& camera) noexcept {
                camera.ProcessViewRotation(deltaSeconds, view, delta);
            });
        (void)processed;
    }

    SetControlRotation(view);
    if (const ObjectHandle controlled = PawnHandle(); !controlled.IsNull()) {
        (void)GetWorld().With<Pawn>(
            controlled, [&](Pawn& pawn) noexcept { pawn.FaceRotation(view, deltaSeconds); });
    }
}

void PlayerController::AddPitchInput(double degrees) noexcept {
    if (!IsLookInputIgnored()) {
        rotationInput_.pitch += degrees;
    }
}

void PlayerController::AddYawInput(double degrees) noexcept {
    if (!IsLookInputIgnored()) {
        rotationInput_.yaw += degrees;
    }
}

void PlayerController::AddRollInput(double degrees) noexcept {
    if (!IsLookInputIgnored()) {
        rotationInput_.roll += degrees;
    }
}

void PlayerController::SetViewTargetWithBlend(ObjectHandle target,
                                              const ViewTargetBlend& blend) noexcept {
    if (cameraDirector_.IsNull()) {
        return;
    }

    auto targeted =
        GetWorld().With<CameraDirector>(cameraDirector_, [&](CameraDirector& camera) noexcept {
            camera.SetViewTarget(target, blend);
        });
    (void)targeted;
}

Result<void> PlayerController::OnFrameworkPostAwake() noexcept {
    // Controller 부분(PlayerState·등록) → CameraDirector(Owner = 이 PlayerController) → Spectating
    // (UE PlayerController.cpp:1069–1090).
    if (auto base = Controller::OnFrameworkPostAwake(); !base) {
        return base;
    }

    World& world = GetWorld();
    // UE OnAddedToPlayerControllerList(PlayerController.cpp:3684).
    if (auto added = world.AddStreamingSourceProvider(*this); !added) {
        return added;
    }

    SpawnParams params;
    params.owner = Handle();
    auto camera = world.SpawnActor<CameraDirector>(params);
    if (!camera) {
        return Result<void>::Failure(camera.Error());
    }

    const ObjectHandle self = Handle();
    auto targeted = world.With<CameraDirector>(
        camera.Value(), [self](CameraDirector& value) noexcept { value.SetViewTarget(self); });
    (void)targeted;
    cameraDirector_ = camera.Value();
    SetState(ControllerState::Spectating);
    return Result<void>::Success();
}

void PlayerController::OnUnPossess() noexcept {
    // 다음 Pawn을 받을 때까지 놓은 자리의 셀을 둔다.
    NoteStreamingOrigin(PawnHandle());
    Controller::OnUnPossess();
}

void PlayerController::BeginControl(ObjectHandle pawn) noexcept {
    SetState(ControllerState::Playing);
    NoteStreamingOrigin(pawn);
    // UE ClientRestart(PlayerController.cpp:820 ResetIgnoreInputFlags): 이동·시점 입력 무시를
    // 비운다.
    ResetIgnoreMoveInput();
    ResetIgnoreLookInput();
    if (autoManageActiveCameraTarget_) {
        SetViewTargetWithBlend(pawn);
    }

    // 플레이어 입력 컴포넌트(UE PawnClientRestart — Pawn.cpp:496–527, InputActions 5.5절).
    SetupPawnInput(pawn);
}

void PlayerController::EndControl() noexcept {
    if (autoManageActiveCameraTarget_) {
        SetViewTargetWithBlend(Handle());
    }
}

void PlayerController::OnFrameworkEndPlay(EndPlayReason reason) noexcept {
    // CameraDirector 파괴 → (접속 끊김이면 Pawn 파괴 — UE PawnLeavingGame) → Controller 부분.
    World& world = GetWorld();
    // World는 이어지는데 이 플레이어만 떠나면 가리키던 것에 나감을 보낸다.
    if (reason == EndPlayReason::Destroyed) {
        LeavePointers();
    }

    // 만들다 실패한 PlayerController는 등록이 없을 수 있다.
    (void)world.RemoveStreamingSourceProvider(*this);
    if (!cameraDirector_.IsNull()) {
        auto destroyed = world.DestroyActor(cameraDirector_);
        (void)destroyed;
        cameraDirector_ = {};
    }

    if (world.HasAuthority() && player_.IsNull() && !PawnHandle().IsNull()) {
        auto destroyed = world.DestroyActor(PawnHandle());
        (void)destroyed;
    }

    Controller::OnFrameworkEndPlay(reason);
    // Pawn을 놓으며 적은 자리까지 새 PlayerController가 이어받는다(41.2절).
    auto* gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    if (gameplay != nullptr && hasStreamingOrigin_ && world.IsEndedForRegeneration(Handle())) {
        auto saved = gameplay->regeneratedControllers_.TryPushBack(
            detail::PlayerControllerRecord{Handle(), streamingOrigin_, streamingOriginCount_});
        if (!saved) {
            Log::Warning(LogGameplay,
                         "A player controller lost its streaming origin in regeneration ({Error})",
                         ErrorCodeName(saved.Error()));
        }
    }

    // 에셋 컨텍스트 lease는 World 파괴 안에서 놓는다(AssetSystem 11.8절 6 — 5.4절).
    ReleaseInputAssets();
    ClearPlayer();
}

// --- Pawn ---

Pawn::Pawn(Allocator& allocator) noexcept : Actor(allocator) {
    PrimaryReplication().enabled = true;
    // UE APawn::APawn(Pawn.cpp:93).
    SetSpawnCollision(SpawnCollisionMethod::AdjustOrFail);
}

Pawn::~Pawn() noexcept = default;

Rotator<double> Pawn::GetControlRotation() noexcept {
    World& world = GetWorld();
    if (!controller_.IsNull()) {
        auto rotation =
            world.With<Controller>(controller_, [](Controller& value) noexcept -> Rotator<double> {
                return value.ControlRotation();
            });
        if (rotation) {
            return rotation.Value();
        }
    }

    return RootRotation(world, Handle());
}

void Pawn::PossessedBy(ObjectHandle controller, ObjectHandle playerState) noexcept {
    // UE PossessedBy(Pawn.cpp:671–711).
    const ObjectHandle previous = controller_;
    auto owned = SetOwner(controller);
    (void)owned;
    controller_ = controller;
    SetPlayerState(playerState);
    OnPossessed(controller);
    if (previous != controller) {
        OnControllerChanged(previous, controller);
    }
}

void Pawn::UnPossessed() noexcept {
    // UE UnPossessed(Pawn.cpp:713–751). 플레이어 입력 컴포넌트를 파괴한다(UE
    // DestroyPlayerInputComponent — :727, InputActions 5.5절).
    DestroyPlayerInput();
    const ObjectHandle previous = controller_;
    SetPlayerState({});
    auto owned = SetOwner({});
    (void)owned;
    controller_ = {};
    OnUnpossessed();
    if (!previous.IsNull()) {
        OnControllerChanged(previous, {});
    }

    // 옛 Controller의 입력을 다음 조종으로 넘기지 않는다(UE :737, EngineRuntime 34.6절).
    (void)ConsumeMovementInputVector();
}

void Pawn::DestroyPlayerInput() noexcept {
    if (!playerInputComponent_.IsNull()) {
        auto destroyed = GetWorld().DestroyComponent(playerInputComponent_);
        (void)destroyed;
        playerInputComponent_ = {};
    }
}

void Pawn::SetPlayerState(ObjectHandle playerState) noexcept {
    playerState_ = WeakObjectRef<PlayerState>(playerState);
    ROCKS_NET_DIRTY(playerState_);
}

void Pawn::Restart() noexcept {
    // UE Restart(Pawn.cpp:906–912): 이동을 멈추고 쌓인 입력을 버린 뒤 다시 태어난다(34.6절).
    const ObjectHandle movement = MovementComponentHandle();
    if (!movement.IsNull()) {
        (void)GetWorld().With<PawnMovementComponent>(
            movement,
            [](PawnMovementComponent& component) noexcept { component.StopMovementImmediately(); });
    }

    (void)ConsumeMovementInputVector();
    OnRestart();
}

bool Pawn::HasPlayerController() const noexcept {
    return !controller_.IsNull() && HasWorld() &&
           GetWorld().With<PlayerController>(controller_, [](PlayerController&) noexcept {}).IsOk();
}

bool Pawn::CanBeBaseForCharacter(ObjectHandle pawn) const noexcept {
    // UE APawn::CanBeBaseForCharacter(Pawn.cpp:241).
    const ObjectHandle root = RootComponent();
    if (!root.IsNull() && HasWorld()) {
        auto step =
            GetWorld().With<PrimitiveComponent>(root, [](PrimitiveComponent& primitive) noexcept {
                return primitive.CanCharacterStepUpOn();
            });
        if (step && step.Value() != CanBeCharacterBase::Owner) {
            return step.Value() == CanBeCharacterBase::Yes;
        }
    }

    return Actor::CanBeBaseForCharacter(pawn);
}

void Pawn::FaceRotation(const Rotator<double>& controlRotation, double) noexcept {
    // UE FaceRotation: 쓰는 성분만 control rotation, 나머지는 지금 회전.
    if (!(useControllerRotationPitch_ || useControllerRotationYaw_ || useControllerRotationRoll_)) {
        return;
    }

    const ObjectHandle root = RootComponent();
    if (root.IsNull() || !HasWorld()) {
        return;
    }

    World& world = GetWorld();
    if (world.IsActorMovedByServer(Handle())) {
        return;
    }

    const Rotator<double> current = RootRotation(world, Handle());
    Rotator<double> target = controlRotation;
    if (!useControllerRotationPitch_) {
        target.pitch = current.pitch;
    }

    if (!useControllerRotationYaw_) {
        target.yaw = current.yaw;
    }

    if (!useControllerRotationRoll_) {
        target.roll = current.roll;
    }

    // UE SetActorRotation: 회전만 sweep으로 옮긴다(Primitive가 아니면 그대로 둔다).
    const Quatd rotation = target.ToQuaternion();
    auto moved = world.With<PrimitiveComponent>(root, [&](PrimitiveComponent& primitive) noexcept {
        return primitive.MoveComponent(Vec3d(), rotation, true, nullptr, MoveOptions{});
    });
    if (!moved && moved.Error() == ErrorCode::TypeMismatch) {
        (void)world.With<SceneComponent>(root, [&](SceneComponent& scene) noexcept {
            return scene.SetWorldLocationAndRotation(scene.WorldLocation(), rotation);
        });
    }
}

void Pawn::SetCanAffectNavigationGeneration(bool affect, bool force) noexcept {
    if (canAffectNavigationGeneration_ == affect && !force) {
        return;
    }

    canAffectNavigationGeneration_ = affect;
    UpdateNavigationRelevance();
}

Result<void> Pawn::OnFrameworkPreAwake() noexcept {
    // UE APawn::PreInitializeComponents(Pawn.cpp:107): instigator가 없으면 자기다(MakeNoise·피해의
    // 원인 — Docs/Design/AiRuntime 9.17절).
    if (Instigator().IsNull()) {
        return SetInstigator(Handle());
    }

    return Result<void>::Success();
}

Result<void> Pawn::OnFrameworkPostAwake() noexcept {
    // UE APawn::PostInitializeComponents — Pawn.cpp:131.
    UpdateNavigationRelevance();
    World& world = GetWorld();
    auto* gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    placedInWorld_ = gameplay != nullptr && gameplay->IsPopulating();
    // AI 자동 Possess(UE SpawnDefaultController — Pawn.cpp:145–158, 384–406): Game·Tryout World의
    // 권한 있는 쪽만.
    const bool gameWorld = world.Kind() == WorldKind::Game || world.Kind() == WorldKind::Tryout;
    const bool wanted = autoPossessAi == AutoPossessAi::PlacedInWorldOrSpawned ||
                        (autoPossessAi == AutoPossessAi::PlacedInWorld && placedInWorld_) ||
                        (autoPossessAi == AutoPossessAi::Spawned && !placedInWorld_);
    if (gameplay == nullptr || !gameplay->HasAuthority() || !gameWorld || !wanted ||
        !controller_.IsNull()) {
        return Result<void>::Success();
    }

    TypeId type = aiControllerType;
    if (type == TypeId{} && !gameplay->Director().IsNull()) {
        auto chosen =
            world.With<GameDirector>(gameplay->Director(), [](GameDirector& director) noexcept {
                return director.AiControllerType();
            });
        if (chosen) {
            type = chosen.Value();
        }
    }

    if (type == TypeId{}) {
        type = ObjectTypeIdOf<AiController>();
    }

    SpawnParams params;
    params.spawnCollision = SpawnCollisionMethod::AlwaysSpawn;
    auto spawned = world.SpawnActorDeferred(type, params);
    if (!spawned || !world.With<Controller>(spawned.Value(), [](Controller&) noexcept {})) {
        if (spawned) {
            auto destroyed = world.DestroyActor(spawned.Value());
            (void)destroyed;
        }

        Log::Error(LogGameplay, "Pawn could not create its AI controller");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto finished = world.FinishSpawning(spawned.Value()); !finished) {
        return finished;
    }

    const ObjectHandle self = Handle();
    return world.With<Controller>(spawned.Value(),
                                  [self](Controller& ai) noexcept { return ai.Possess(self); });
}

void Pawn::OnFrameworkEndPlay(EndPlayReason) noexcept {
    DetachFromControllerPendingDestroy();
    // 서버에서는 UnPossess가 비운다. 클라이언트에는 남의 Controller가 없다.
    if (!GetWorld().HasAuthority() && !PlayerStateHandle().IsNull()) {
        const ObjectHandle self = Handle();
        (void)GetWorld().With<PlayerState>(
            PlayerStateHandle(), [self](PlayerState& state) noexcept {
                state.pawn_ = state.pawn_ == self ? ObjectHandle{} : state.pawn_;
            });
    }
}

void Pawn::OutsideWorldBounds() noexcept {
    // UE APawn::OutsideWorldBounds(Pawn.cpp:1058–1077). 받은 Pawn에는 불리지 않는다
    // (CheckStillInWorld가 거른다).
    if (processingOutsideWorldBounds_) {
        return;
    }

    processingOutsideWorldBounds_ = true;
    bool player = false;
    if (!controller_.IsNull()) {
        auto checked =
            GetWorld().With<Controller>(controller_, [](Controller& controller) noexcept {
                return controller.IsPlayerController();
            });
        player = checked && checked.Value();
    }

    if (!player) {
        (void)Destroy();
    } else {
        DetachFromControllerPendingDestroy();
        TurnOff();
        (void)SetActorHiddenInGame(true);
        (void)SetLifeSpan(math::Clamp(InitialLifeSpan(), 0.1, 1.0));
    }

    processingOutsideWorldBounds_ = false;
}

void Pawn::DetachFromControllerPendingDestroy() noexcept {
    // UE DetachFromControllerPendingDestroy(Pawn.cpp:1112–1124).
    if (controller_.IsNull()) {
        return;
    }

    const ObjectHandle self = Handle();
    auto notified =
        GetWorld().With<Controller>(controller_, [self](Controller& controller) noexcept {
            controller.PawnPendingDestroy(self);
        });
    (void)notified;
}

} // namespace rocks

#include "FrameworkComponentOwner.h"

#include <Gameplay/Components/ControllerComponent.generated.h>
#include <Gameplay/Components/ControllerComponent.h>
#include <Gameplay/Components/GameFrameworkComponent.generated.h>
#include <Gameplay/Components/GameFrameworkComponent.h>
#include <Gameplay/Components/GameStateComponent.generated.h>
#include <Gameplay/Components/GameStateComponent.h>
#include <Gameplay/Components/PawnComponent.generated.h>
#include <Gameplay/Components/PawnComponent.h>
#include <Gameplay/Components/PlayerStateComponent.generated.h>
#include <Gameplay/Components/PlayerStateComponent.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/GameState.generated.h>
#include <Gameplay/GameState.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <World/World.h>

// 게임 프레임워크 Actor에 붙이는 컴포넌트 기반 다섯이다(Docs/Design/ModularGameplay 2장 MG1 — UE
// ModularGameplay 플러그인의 Components).
namespace rocks {

namespace {

// 소유 Actor(Owner)의 handle 하나를 읽는다. Owner가 아니거나 사라졌으면 null이다.
template <class Owner, class Fn>
ObjectHandle ReadOwnerHandle(const Component& component, Fn&& read) noexcept {
    auto found = component.GetWorld().With<Owner>(component.GetOwner(), Forward<Fn>(read));
    return found ? found.Value() : ObjectHandle{};
}

// OnAwake까지 끝났고 파괴 대기가 아닌지다(hook을 받을 수 있다).
bool HasAwakened(const Component& component) noexcept {
    const ComponentState state = component.GetState();
    return state == ComponentState::Initialized || state == ComponentState::Playing;
}

} // namespace

// --- GameFrameworkComponent ---

bool GameFrameworkComponent::HasAuthority() const noexcept {
    const auto* gameplay = GetWorld().GetSubsystem<GameplayWorldSubsystem>();
    return gameplay == nullptr || gameplay->HasAuthority();
}

// --- PawnComponent ---

ObjectHandle PawnComponent::PlayerStateHandle() const noexcept {
    return ReadOwnerHandle<Pawn>(*this,
                                 [](Pawn& pawn) noexcept { return pawn.PlayerStateHandle(); });
}

ObjectHandle PawnComponent::ControllerHandle() const noexcept {
    return ReadOwnerHandle<Pawn>(*this,
                                 [](Pawn& pawn) noexcept { return pawn.ControllerHandle(); });
}

Result<void> PawnComponent::OnRegister() noexcept {
    return detail::CheckFrameworkOwner<Pawn>(*this, "Pawn");
}

// --- ControllerComponent ---

ObjectHandle ControllerComponent::PawnHandle() const noexcept {
    return ReadOwnerHandle<Controller>(
        *this, [](Controller& controller) noexcept { return controller.PawnHandle(); });
}

ObjectHandle ControllerComponent::PlayerStateHandle() const noexcept {
    return ReadOwnerHandle<Controller>(
        *this, [](Controller& controller) noexcept { return controller.PlayerStateHandle(); });
}

bool ControllerComponent::IsLocalController() const noexcept {
    auto local = GetWorld().With<Controller>(
        GetOwner(), [](Controller& controller) noexcept { return controller.IsLocalController(); });
    return local && local.Value();
}

bool ControllerComponent::PlayerViewPoint(Vec3d& location,
                                          Rotator<double>& rotation) const noexcept {
    auto seen = GetWorld().With<Controller>(GetOwner(), [&](Controller& controller) noexcept {
        return controller.PlayerViewPoint(location, rotation);
    });
    return seen && seen.Value();
}

Result<void> ControllerComponent::OnRegister() noexcept {
    if (auto checked = detail::CheckFrameworkOwner<Controller>(*this, "Controller"); !checked) {
        return checked;
    }

    const ObjectHandle self = Handle();
    Result<void> added = Result<void>::Success();
    // AiController는 목록이 없다(플레이어가 없다).
    (void)GetWorld().With<PlayerController>(GetOwner(), [&](PlayerController& player) noexcept {
        added = player.AddControllerComponent(self);
    });
    return added;
}

void ControllerComponent::OnUnregister() noexcept {
    const ObjectHandle self = Handle();
    (void)GetWorld().With<PlayerController>(GetOwner(), [self](PlayerController& player) noexcept {
        player.RemoveControllerComponent(self);
    });
}

void ControllerComponent::OnFrameworkStart() noexcept {
    if (playerReceived_) {
        return;
    }

    auto linked =
        GetWorld().With<PlayerController>(GetOwner(), [](PlayerController& player) noexcept {
            return !player.PlayerHandle().IsNull();
        });
    if (linked && linked.Value()) {
        DeliverReceivedPlayer();
    }
}

void ControllerComponent::DeliverReceivedPlayer() noexcept {
    if (!HasAwakened(*this)) {
        return;
    }

    playerReceived_ = true;
    OnReceivedPlayer();
}

void ControllerComponent::DeliverPlayerTick(const TickContext& context) noexcept {
    if (GetState() == ComponentState::Playing && IsEnabled()) {
        OnPlayerTick(context);
    }
}

// --- PlayerStateComponent ---

ObjectHandle PlayerStateComponent::PawnHandle() const noexcept {
    return ReadOwnerHandle<PlayerState>(
        *this, [](PlayerState& state) noexcept { return state.PawnHandle(); });
}

Result<void> PlayerStateComponent::OnRegister() noexcept {
    return detail::CheckFrameworkOwner<PlayerState>(*this, "PlayerState");
}

// --- GameStateComponent ---

ObjectHandle GameStateComponent::DirectorHandle() const noexcept {
    const auto* gameplay = GetWorld().GetSubsystem<GameplayWorldSubsystem>();
    return gameplay != nullptr ? gameplay->Director() : ObjectHandle{};
}

Result<void> GameStateComponent::OnRegister() noexcept {
    return detail::CheckFrameworkOwner<GameState>(*this, "GameState");
}

void GameStateComponent::OnFrameworkStart() noexcept {
    auto started = GetWorld().With<GameState>(
        GetOwner(), [](GameState& state) noexcept { return state.HasMatchStarted(); });
    if (started && started.Value()) {
        DeliverGameStarted();
    }
}

void GameStateComponent::DeliverGameStarted() noexcept {
    if (gameStarted_ || !HasAwakened(*this)) {
        return;
    }

    gameStarted_ = true;
    OnGameStarted();
}

// --- PlayerController가 컴포넌트에 알리는 부분 ---

Result<void> PlayerController::AddControllerComponent(ObjectHandle component) noexcept {
    // 두 번 부르지 않게 한 번만 든다.
    if (controllerComponents_.Contains(component)) {
        return Result<void>::Success();
    }

    const usize count = controllerComponents_.Size() + 1;
    // Tick이 쓰는 사본 자리도 지금 잡아 Tick에서는 할당하지 않는다.
    if (auto reserved = tickedComponents_.TryEnsureCapacity(count); !reserved) {
        return reserved;
    }

    return controllerComponents_.TryPushBack(component);
}

void PlayerController::RemoveControllerComponent(ObjectHandle component) noexcept {
    for (usize index = 0; index < controllerComponents_.Size(); ++index) {
        if (controllerComponents_[index] == component) {
            (void)controllerComponents_.TryRemoveAt(index);
            return;
        }
    }
}

void PlayerController::NotifyReceivedPlayer() noexcept {
    // hook이 컴포넌트를 더하고 지울 수 있어 사본을 돈다. 도는 중에 더한 것은 자기 OnStart 앞에서
    // 받는다.
    Array<ObjectHandle> components(controllerComponents_.GetAllocator());
    if (auto copied = components.TryAppend(controllerComponents_.View()); !copied) {
        Log::Error(LogGameplay,
                   "Player controller #{Slot} could not tell its {Count} components about the "
                   "player: {Error}",
                   Handle().slot, controllerComponents_.Size(), ErrorCodeName(copied.Error()));
        return;
    }

    World& world = GetWorld();
    const ObjectHandle player = player_;
    for (const ObjectHandle component : components) {
        // hook이 플레이어를 떼거나 내보냈으면 남은 컴포넌트는 만날 사람이 없다.
        if (player_ != player || playerLeaving_ || GetState() == ActorState::PendingDestroy) {
            return;
        }

        (void)world.With<ControllerComponent>(
            component, [](ControllerComponent& value) noexcept { value.DeliverReceivedPlayer(); });
    }
}

void PlayerController::TickControllerComponents(const TickContext& context) noexcept {
    if (controllerComponents_.IsEmpty()) {
        return;
    }

    // AddControllerComponent가 자리를 잡아 두었으므로 실패하지 않는다. hook이 컴포넌트를 더하면
    // 사본의 저장소가 옮겨질 수 있어 index로 다시 읽는다.
    tickedComponents_.Clear();
    (void)tickedComponents_.TryAppend(controllerComponents_.View());
    World& world = GetWorld();
    for (usize index = 0; index < tickedComponents_.Size(); ++index) {
        // hook이 PlayerController를 지우거나 껐으면 나머지도 꺼진 것이다.
        if (GetState() == ActorState::PendingDestroy || !IsEnabled()) {
            return;
        }

        const ObjectHandle component = tickedComponents_[index];
        auto ticked = world.With<ControllerComponent>(
            component,
            [&context](ControllerComponent& value) noexcept { value.DeliverPlayerTick(context); });
        // 파생의 OnRegister가 목록에 든 뒤 실패한 컴포넌트는 OnUnregister 없이 사라진다.
        if (!ticked &&
            (ticked.Error() == ErrorCode::StaleHandle || ticked.Error() == ErrorCode::Destroyed)) {
            RemoveControllerComponent(component);
        }
    }
}

// --- GameState가 컴포넌트에 알리는 부분 ---

void GameState::NotifyGameStarted() noexcept {
    // hook이 컴포넌트를 더하고 지울 수 있어 사본을 돈다. 도는 중에 더한 것은 자기 OnStart 앞에서
    // 받는다.
    Array<ObjectHandle> components(playerStates_.GetAllocator());
    if (auto copied = components.TryAppend(Components()); !copied) {
        Log::Error(LogGameplay,
                   "Game state #{Slot} could not tell its {Count} components that the game "
                   "started: {Error}",
                   Handle().slot, Components().Size(), ErrorCodeName(copied.Error()));
        return;
    }

    World& world = GetWorld();
    for (const ObjectHandle component : components) {
        // GameStateComponent가 아닌 컴포넌트는 지나간다.
        (void)world.With<GameStateComponent>(
            component, [](GameStateComponent& value) noexcept { value.DeliverGameStarted(); });
    }
}

} // namespace rocks

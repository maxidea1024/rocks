#include "ActorExtensionCommands.h"
#include "ActorExtensionState.h"
#include "ModularGameplayLog.h"

#include <Config/ConfigContext.h>
#include <Engine/Engine.h>
#include <Gameplay/GameInstance.generated.h>
#include <ModularGameplay/ActorExtensionReceiver.h>
#include <ModularGameplay/ActorExtensionSubsystem.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks {

ActorExtensionSubsystem::ActorExtensionSubsystem() noexcept = default;
ActorExtensionSubsystem::~ActorExtensionSubsystem() = default;

GameInstanceSubsystemType ActorExtensionSubsystem::Type() noexcept {
    return MakeSubsystemType<GameInstanceSubsystem, ActorExtensionSubsystem>(
        "ActorExtensionSubsystem");
}

Result<void> ActorExtensionSubsystem::Initialize(GameInstance& game) noexcept {
    Engine& engine = game.GetEngine();
    auto made = SharedPtr<detail::ActorExtensionState>::TryMake(
        engine.GetAllocator(), engine.Types(), engine.GetAllocator());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    state_ = Move(made.Value());
    if (config::ConfigContext* settings = engine.Settings()) {
        // 명령을 등록하지 않은 문맥일 수 있다. 명령이 없어도 게임은 된다.
        if (auto bound = settings->BindCommand(detail::ActorExtensionDumpCommand(), *this);
            !bound) {
            Log::Warning(LogModularGameplay,
                         "The game.dumpextensions command is not available: {Error}",
                         ErrorCodeName(bound.Error()));
        }
    }

    return Result<void>::Success();
}

void ActorExtensionSubsystem::Deinitialize(GameInstance& game) noexcept {
    if (config::ConfigContext* settings = game.GetEngine().Settings()) {
        // 묶지 못했으면 그대로 지나간다.
        (void)settings->UnbindCommand(detail::ActorExtensionDumpCommand(), *this);
    }

    // 처리기가 쥔 handle은 상태가 사라지는 동안 이미 빈 것이다.
    state_.Reset();
}

Result<void> ActorExtensionSubsystem::OnWorldOpening(GameInstance&, World& world,
                                                     const MapDesc&) noexcept {
    return state_->OpenWorld(world);
}

void ActorExtensionSubsystem::OnWorldClosing(GameInstance&, World& world) noexcept {
    state_->CloseWorld(world);
}

void ActorExtensionSubsystem::OnInstanceTick(GameInstance&) noexcept {
    state_->Settle();
}

bool ActorExtensionSubsystem::IsAttachedTo(const World& world) const noexcept {
    return state_->IsAttachedTo(world);
}

Result<void> ActorExtensionSubsystem::AddReceiver(World& world, ObjectHandle actor) noexcept {
    return state_->AddReceiver(world, actor);
}

Result<void> ActorExtensionSubsystem::RemoveReceiver(World& world, ObjectHandle actor) noexcept {
    return state_->RemoveReceiver(world, actor);
}

bool ActorExtensionSubsystem::IsReceiver(ObjectHandle actor) const noexcept {
    return state_->IsReceiver(actor);
}

Result<ComponentRequestHandle>
ActorExtensionSubsystem::AddComponentRequest(TypeId receiverClass, TypeId componentClass,
                                             ComponentRequestFlags flags) noexcept {
    if (auto added = state_->AddRequest(receiverClass, componentClass, flags); !added) {
        return Result<ComponentRequestHandle>::Failure(added.Error());
    }

    ComponentRequestHandle handle;
    handle.state_ = state_;
    handle.receiverClass_ = receiverClass;
    handle.componentClass_ = componentClass;
    return Result<ComponentRequestHandle>::Success(Move(handle));
}

Result<ExtensionHandlerHandle>
ActorExtensionSubsystem::AddExtensionHandler(TypeId receiverClass,
                                             ExtensionHandler&& handler) noexcept {
    auto added = state_->AddHandler(receiverClass, Move(handler));
    if (!added) {
        return Result<ExtensionHandlerHandle>::Failure(added.Error());
    }

    ExtensionHandlerHandle handle;
    handle.state_ = state_;
    handle.receiverClass_ = receiverClass;
    handle.serial_ = added.Value();
    return Result<ExtensionHandlerHandle>::Success(Move(handle));
}

Result<void> ActorExtensionSubsystem::SendExtensionEvent(World& world, ObjectHandle actor,
                                                         tags::TagId event) noexcept {
    return state_->SendEvent(world, actor, event);
}

Result<void> ActorExtensionSubsystem::Describe(StringBuilderBase& text) const noexcept {
    return state_->Describe(text);
}

// --- Actor 쪽 도우미 ---

namespace {

// actor의 World가 확장을 받는 게임 World면 그 관리자다. 아니면(미리보기 등) null이다.
ActorExtensionSubsystem* FindExtensions(World& world) noexcept {
    auto* extensions = GetGameInstanceSubsystem<ActorExtensionSubsystem>(world);
    return extensions != nullptr && extensions->IsAttachedTo(world) ? extensions : nullptr;
}

} // namespace

Result<void> AddExtensionReceiver(Actor& actor) noexcept {
    World& world = actor.GetWorld();
    auto* extensions = FindExtensions(world);
    return extensions != nullptr ? extensions->AddReceiver(world, actor.Handle())
                                 : Result<void>::Success();
}

Result<void> RemoveExtensionReceiver(Actor& actor) noexcept {
    World& world = actor.GetWorld();
    auto* extensions = FindExtensions(world);
    return extensions != nullptr ? extensions->RemoveReceiver(world, actor.Handle())
                                 : Result<void>::Success();
}

} // namespace rocks

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::ActorExtensionSubsystem)

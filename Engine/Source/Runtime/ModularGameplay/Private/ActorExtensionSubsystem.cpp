#include "ActorExtensionCommands.h"
#include "ActorExtensionState.h"
#include "ActorInitStates.h"
#include "AttachedExtensions.h"
#include "ModularGameplayLog.h"

#include <Config/ConfigContext.h>
#include <Engine/Engine.h>
#include <Gameplay/GameInstance.generated.h>
#include <ModularGameplay/ActorExtensionReceiver.h>
#include <ModularGameplay/ActorExtensionSubsystem.h>
#include <ModularGameplay/IInitStateParticipant.generated.h>
#include <ModularGameplay/IInitStateParticipant.h>
#include <Object/Interface.h>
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

    auto states = SharedPtr<detail::ActorInitStates>::TryMake(engine.GetAllocator(), engine.Types(),
                                                              engine.GetAllocator());
    if (!states) {
        return Result<void>::Failure(states.Error());
    }

    allocator_ = &engine.GetAllocator();
    tags_ = &engine.Tags();
    state_ = Move(made.Value());
    initStates_ = Move(states.Value());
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
    initStates_.Reset();
}

Result<void> ActorExtensionSubsystem::OnWorldOpening(GameInstance&, World& world,
                                                     const MapDesc&) noexcept {
    if (auto opened = initStates_->OpenWorld(world); !opened) {
        return opened;
    }

    auto opened = state_->OpenWorld(world);
    if (!opened) {
        initStates_->CloseWorld(world);
    }

    return opened;
}

void ActorExtensionSubsystem::OnWorldClosing(GameInstance&, World& world) noexcept {
    // 수신 끝을 듣는 처리기가 아직 상태를 물을 수 있다.
    state_->CloseWorld(world);
    initStates_->CloseWorld(world);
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
    if (auto removed = state_->RemoveReceiver(world, actor); !removed) {
        return removed;
    }

    // 끝 알림 안에서 World가 닫혔거나 다시 수신을 시작했으면 지울 것이 없다. 재생성으로 끝나는
    // Actor는 새 Actor로 옮겨진다.
    return IsAttachedTo(world) && !state_->IsReceiver(actor) && !world.IsEndedForRegeneration(actor)
               ? initStates_->RemoveActor(world, actor)
               : Result<void>::Success();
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
    if (auto described = state_->Describe(text); !described) {
        return described;
    }

    return initStates_->Describe(text, *tags_);
}

// --- 초기화 상태 ---

Result<void> ActorExtensionSubsystem::RegisterInitState(tags::TagId state,
                                                        InitStatePlacement placement,
                                                        tags::TagId relativeTo) noexcept {
    return initStates_->RegisterState(state, placement, relativeTo);
}

bool ActorExtensionSubsystem::IsInitStateAtOrAfter(tags::TagId state,
                                                   tags::TagId relative) const noexcept {
    return initStates_->IsAtOrAfter(state, relative);
}

Result<void>
ActorExtensionSubsystem::RegisterFeatureImplementer(World& world, ObjectHandle actor, Name feature,
                                                    ObjectHandle implementer) noexcept {
    return initStates_->RegisterFeature(world, actor, feature, implementer);
}

Result<void> ActorExtensionSubsystem::ChangeFeatureInitState(World& world, ObjectHandle actor,
                                                             Name feature, ObjectHandle implementer,
                                                             tags::TagId state) noexcept {
    return initStates_->ChangeState(world, actor, feature, implementer, state);
}

Result<void> ActorExtensionSubsystem::RemoveFeatureImplementer(World& world, ObjectHandle actor,
                                                               ObjectHandle implementer) noexcept {
    return initStates_->RemoveImplementer(world, actor, implementer);
}

Result<void> ActorExtensionSubsystem::RemoveActorFeatures(World& world,
                                                          ObjectHandle actor) noexcept {
    return initStates_->RemoveActor(world, actor);
}

tags::TagId ActorExtensionSubsystem::InitStateOf(ObjectHandle actor, Name feature) const noexcept {
    return initStates_->StateOf(actor, feature);
}

bool ActorExtensionSubsystem::HasFeatureReachedInitState(ObjectHandle actor, Name feature,
                                                         tags::TagId state) const noexcept {
    return initStates_->IsAtOrAfter(initStates_->StateOf(actor, feature), state);
}

bool ActorExtensionSubsystem::HaveAllFeaturesReachedInitState(ObjectHandle actor, tags::TagId state,
                                                              Name excluding) const noexcept {
    return initStates_->HaveAllReached(actor, state, excluding);
}

ObjectHandle ActorExtensionSubsystem::ImplementerOf(ObjectHandle actor, Name feature,
                                                    tags::TagId required) const noexcept {
    return initStates_->ImplementerOf(actor, feature, required);
}

Result<void> ActorExtensionSubsystem::FeatureImplementers(ObjectHandle actor, tags::TagId required,
                                                          Name excluding,
                                                          Array<ObjectHandle>& out) const noexcept {
    return initStates_->CollectImplementers(actor, required, excluding, out);
}

Result<void> ActorExtensionSubsystem::CheckInitStateParticipants(World& world, ObjectHandle actor,
                                                                 Name excluding) noexcept {
    if (!IsAttachedTo(world)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 참여자가 서로를 부르면 끝나지 않으므로 안쪽 부름은 여기서 돌아가고, 그 사이 나아간 것이
    // 있으면 바깥 부름이 모두를 다시 돈다.
    const uint64 checking = initStates_->BeginCheckingOthers(actor);
    if (checking == 0) {
        return Result<void>::Success();
    }

    Result<void> checked = CheckParticipantsOnce(world, actor, excluding);
    while (checked && initStates_->ShouldCheckOthersAgain(actor, checking)) {
        checked = CheckParticipantsOnce(world, actor, {});
    }

    initStates_->EndCheckingOthers(actor, checking);
    return checked;
}

Result<void> ActorExtensionSubsystem::CheckParticipantsOnce(World& world, ObjectHandle actor,
                                                            Name excluding) noexcept {
    Array<ObjectHandle> implementers(*allocator_);
    if (auto collected = initStates_->CollectImplementers(actor, {}, excluding, implementers);
        !collected) {
        return collected;
    }

    for (const ObjectHandle implementer : implementers) {
        // 앞의 참여자가 World를 닫았으면 남은 객체를 볼 수 없다.
        if (!IsAttachedTo(world)) {
            break;
        }

        // 앞의 참여자가 지웠거나, interface를 구현하지 않은 객체(스크립트)일 수 있다.
        if (world.GetOwningActor(implementer).IsNull() || world.IsDestroyRequested(implementer)) {
            continue;
        }

        auto borrow = world.Resolve<Object>(implementer);
        if (!borrow) {
            continue;
        }

        if (auto participant = ObjectCast<IInitStateParticipant>(borrow.Value());
            participant && participant.Value() != nullptr) {
            participant.Value()->CheckDefaultInitialization();
        }
    }

    return Result<void>::Success();
}

Result<void> ActorExtensionSubsystem::CheckInitStateStep(World& world, ObjectHandle actor,
                                                         Name feature, ObjectHandle implementer,
                                                         tags::TagId state) const noexcept {
    return initStates_->CheckStep(world, actor, feature, implementer, state);
}

Result<InitStateWatchHandle>
ActorExtensionSubsystem::MakeHandle(Result<SharedPtr<detail::InitStateWatch>>&& watch) noexcept {
    if (!watch) {
        return Result<InitStateWatchHandle>::Failure(watch.Error());
    }

    InitStateWatchHandle handle;
    handle.states_ = initStates_;
    handle.watch_ = watch.Value();
    return Result<InitStateWatchHandle>::Success(Move(handle));
}

Result<InitStateWatchHandle>
ActorExtensionSubsystem::WatchActorInitState(World& world, ObjectHandle actor, Name feature,
                                             tags::TagId required, InitStateHandler&& handler,
                                             bool callIfReached) noexcept {
    return MakeHandle(
        initStates_->WatchActor(world, actor, feature, required, Move(handler), callIfReached));
}

Result<InitStateWatchHandle>
ActorExtensionSubsystem::WatchClassInitState(TypeId actorClass, Name feature, tags::TagId required,
                                             InitStateHandler&& handler,
                                             bool callIfReached) noexcept {
    return MakeHandle(
        initStates_->WatchClass(actorClass, feature, required, Move(handler), callIfReached));
}

// --- Actor 쪽 도우미 ---

ActorExtensionSubsystem* detail::FindAttachedExtensions(World& world) noexcept {
    auto* extensions = GetGameInstanceSubsystem<ActorExtensionSubsystem>(world);
    return extensions != nullptr && extensions->IsAttachedTo(world) ? extensions : nullptr;
}

Result<void> AddExtensionReceiver(Actor& actor) noexcept {
    World& world = actor.GetWorld();
    auto* extensions = detail::FindAttachedExtensions(world);
    return extensions != nullptr ? extensions->AddReceiver(world, actor.Handle())
                                 : Result<void>::Success();
}

Result<void> RemoveExtensionReceiver(Actor& actor) noexcept {
    World& world = actor.GetWorld();
    auto* extensions = detail::FindAttachedExtensions(world);
    return extensions != nullptr ? extensions->RemoveReceiver(world, actor.Handle())
                                 : Result<void>::Success();
}

} // namespace rocks

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::ActorExtensionSubsystem)

// Sparks가 쓰는 확장 관리자의 World 객체다(Docs/Design/ModularGameplay 4.7절, MG4).
#include "../AttachedExtensions.h"
#include "../ModularGameplayLog.h"
#include "InitStateWaitRecord.h"

#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <ModularGameplay/ActorExtensionSubsystem.h>
#include <ModularGameplay/Script/ActorExtensionSystem.h>
#include <ModularGameplay/Script/InitStateWait.generated.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Tags/Tag.generated.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagValues.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks {

ActorExtensionSystem::ActorExtensionSystem(Allocator& allocator) noexcept
    : ScriptWorldSystem(allocator), initStateChanged(allocator), extensionEventSent(allocator),
      allocator_(&allocator), waits_(allocator), ended_(allocator) {
}

ActorExtensionSystem::~ActorExtensionSystem() noexcept = default;

Result<void> ActorExtensionSystem::OnBound() noexcept {
    ActorExtensionSubsystem* const extensions = Extensions();
    if (extensions == nullptr) {
        return Result<void>::Success();
    }

    // 이 객체는 OnReleased에서 둘을 놓은 뒤에만 사라진다.
    const TypeId everyActor = ObjectTypeIdOf<Actor>();
    auto changed = InitStateHandler::TryCreate(
        *allocator_, [this](const InitStateChange& change) noexcept { Forward(change); });
    if (!changed) {
        return Result<void>::Failure(changed.Error());
    }

    auto watching =
        extensions->WatchClassInitState(everyActor, {}, {}, Move(changed.Value()), false);
    if (!watching) {
        return Result<void>::Failure(watching.Error());
    }

    watch_ = Move(watching.Value());
    auto sent = ExtensionHandler::TryCreate(
        *allocator_, [this](World& world, ObjectHandle actor, tags::TagId event) noexcept {
            Forward(world, actor, event);
        });
    if (!sent) {
        return Result<void>::Failure(sent.Error());
    }

    auto added = extensions->AddExtensionHandler(everyActor, Move(sent.Value()));
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    handler_ = Move(added.Value());
    forwarding_ = true;
    return Result<void>::Success();
}

void ActorExtensionSystem::OnReleased() noexcept {
    forwarding_ = false;
    watch_.Reset();
    handler_.Reset();
    // 기다리던 스크립트는 World가 취소한다. 기록이 사라지면 감시도 풀린다.
    waits_.Clear();
    ended_.Clear();
}

void ActorExtensionSystem::OnFrame() const noexcept {
    // 지난 프레임에 끝을 알린 것들이다.
    ended_.Clear();
    usize kept = 0;
    for (usize index = 0; index < waits_.Size(); ++index) {
        const SharedPtr<detail::InitStateWaitRecord> record = waits_[index];
        const bool ended = record->reached || !record->watch.IsValid();
        // 자리를 얻지 못한 것은 다음 프레임에 알린다.
        if (!ended || !ended_.TryPushBack(record)) {
            waits_[kept++] = record;
        }
    }

    // 줄이기는 할당하지 않는다.
    static_cast<void>(waits_.TryResize(kept));
    World& world = *BoundWorld();
    // 알림을 받은 C++가 새로 시작한 것은 waits_에 붙고 다음 프레임에 본다.
    for (usize index = 0; index < ended_.Size(); ++index) {
        const SharedPtr<detail::InitStateWaitRecord> record = ended_[index];
        record->watch.Reset();
        const ObjectHandle handle = record->wait.Handle();
        // C++가 객체를 없앴으면 알릴 곳이 없다.
        static_cast<void>(world.With<InitStateWait>(handle, [&](InitStateWait& wait) noexcept {
            wait.finished_ = true;
            wait.reached_ = record->reached;
            wait.finished.Broadcast(EventContext{world.Objects(), world.Access(), handle});
        }));
    }
}

ActorExtensionSubsystem* ActorExtensionSystem::Extensions() const noexcept {
    World* const world = BoundWorld();
    ActorExtensionSubsystem* const extensions =
        world != nullptr ? detail::FindAttachedExtensions(*world) : nullptr;
    if (extensions == nullptr && !warnedMissing_) {
        warnedMissing_ = true;
        Log::Warning(LogModularGameplay, "Sparks 'ActorExtensionSystem' does nothing: {Reason}",
                     world != nullptr ? StringView("its world does not receive actor extensions")
                                      : StringView("its world was released"));
    }

    return extensions;
}

bool ActorExtensionSystem::Fail(StringView function, ErrorCode error) const noexcept {
    switch (error) {
    case ErrorCode::NotFound:
    case ErrorCode::AlreadyExists:
    case ErrorCode::StaleHandle:
    case ErrorCode::Destroyed:
        return false;
    default:
        break;
    }

    Log::Warning(LogModularGameplay, "Sparks 'ActorExtensionSystem.{Function}' failed: {Error}",
                 function, ErrorCodeName(error));
    return false;
}

Optional<tags::TagId> ActorExtensionSystem::ReadTag(StringView function,
                                                    const tags::Tag& tag) const noexcept {
    if (tag == tags::Tag{}) {
        return Optional<tags::TagId>(tags::TagId{});
    }

    const tags::TagDictionary* const dictionary = BoundWorld()->Tags();
    const tags::TagId id = dictionary != nullptr ? tags::Resolve(*dictionary, tag) : tags::TagId{};
    if (!id.IsValid()) {
        (void)Fail(function, ErrorCode::InvalidArgument);
        return Optional<tags::TagId>();
    }

    return Optional<tags::TagId>(id);
}

Optional<Name> ActorExtensionSystem::FindName(StringView text) const noexcept {
    const NamePool* const names = BoundWorld()->Objects().Names();
    const auto found =
        names != nullptr ? names->TryFind(text) : Result<Name>::Failure(ErrorCode::NotFound);
    return found ? Optional<Name>(found.Value()) : Optional<Name>();
}

Optional<Name> ActorExtensionSystem::MakeName(StringView function, StringView text) const noexcept {
    NamePool* const names = BoundWorld()->Objects().Names();
    const auto made =
        names != nullptr ? names->TryIntern(text) : Result<Name>::Failure(ErrorCode::NotReady);
    if (!made) {
        (void)Fail(function, made.Error());
        return Optional<Name>();
    }

    return Optional<Name>(made.Value());
}

// --- 수신과 확장 event ---

bool ActorExtensionSystem::AddReceiver(WeakObjectRef<Actor> actor) const noexcept {
    ActorExtensionSubsystem* const extensions = Extensions();
    return extensions != nullptr &&
           Check("AddReceiver", extensions->AddReceiver(*BoundWorld(), actor.Handle()));
}

bool ActorExtensionSystem::RemoveReceiver(WeakObjectRef<Actor> actor) const noexcept {
    ActorExtensionSubsystem* const extensions = Extensions();
    return extensions != nullptr &&
           Check("RemoveReceiver", extensions->RemoveReceiver(*BoundWorld(), actor.Handle()));
}

bool ActorExtensionSystem::IsReceiver(WeakObjectRef<Actor> actor) const noexcept {
    const ActorExtensionSubsystem* const extensions = Extensions();
    return extensions != nullptr && extensions->IsReceiver(actor.Handle());
}

bool ActorExtensionSystem::SendEvent(WeakObjectRef<Actor> actor,
                                     const tags::Tag& tag) const noexcept {
    constexpr StringView Function("SendEvent");
    ActorExtensionSubsystem* const extensions = Extensions();
    if (extensions == nullptr) {
        return false;
    }

    const Optional<tags::TagId> event = ReadTag(Function, tag);
    return event.HasValue() && Check(Function, extensions->SendExtensionEvent(
                                                   *BoundWorld(), actor.Handle(), event.Value()));
}

// --- 상태 순서 ---

bool ActorExtensionSystem::RegisterInitState(const tags::Tag& state,
                                             const tags::Tag& after) const noexcept {
    constexpr StringView Function("RegisterInitState");
    ActorExtensionSubsystem* const extensions = Extensions();
    if (extensions == nullptr) {
        return false;
    }

    const Optional<tags::TagId> added = ReadTag(Function, state);
    const Optional<tags::TagId> relative = ReadTag(Function, after);
    if (!added.HasValue() || !relative.HasValue()) {
        return false;
    }

    const InitStatePlacement placement =
        relative.Value().IsValid() ? InitStatePlacement::After : InitStatePlacement::Last;
    return Check(Function,
                 extensions->RegisterInitState(added.Value(), placement, relative.Value()));
}

bool ActorExtensionSystem::IsAtOrAfter(const tags::Tag& state,
                                       const tags::Tag& relative) const noexcept {
    constexpr StringView Function("IsAtOrAfter");
    const ActorExtensionSubsystem* const extensions = Extensions();
    if (extensions == nullptr) {
        return false;
    }

    const Optional<tags::TagId> left = ReadTag(Function, state);
    const Optional<tags::TagId> right = ReadTag(Function, relative);
    return left.HasValue() && right.HasValue() &&
           extensions->IsInitStateAtOrAfter(left.Value(), right.Value());
}

// --- 기능 ---

bool ActorExtensionSystem::RegisterFeature(WeakObjectRef<Actor> actor, StringView feature,
                                           WeakObjectRef<Object> implementer) const noexcept {
    constexpr StringView Function("RegisterFeature");
    ActorExtensionSubsystem* const extensions = Extensions();
    if (extensions == nullptr) {
        return false;
    }

    const Optional<Name> name = MakeName(Function, feature);
    return name.HasValue() &&
           Check(Function, extensions->RegisterFeatureImplementer(
                               *BoundWorld(), actor.Handle(), name.Value(), implementer.Handle()));
}

bool ActorExtensionSystem::ChangeInitState(WeakObjectRef<Actor> actor, StringView feature,
                                           WeakObjectRef<Object> implementer,
                                           const tags::Tag& state) const noexcept {
    constexpr StringView Function("ChangeInitState");
    ActorExtensionSubsystem* const extensions = Extensions();
    if (extensions == nullptr) {
        return false;
    }

    const Optional<tags::TagId> desired = ReadTag(Function, state);
    if (!desired.HasValue()) {
        return false;
    }

    const Optional<Name> name = MakeName(Function, feature);
    return name.HasValue() && Check(Function, extensions->ChangeFeatureInitState(
                                                  *BoundWorld(), actor.Handle(), name.Value(),
                                                  implementer.Handle(), desired.Value()));
}

bool ActorExtensionSystem::RemoveFeatures(WeakObjectRef<Actor> actor,
                                          WeakObjectRef<Object> implementer) const noexcept {
    ActorExtensionSubsystem* const extensions = Extensions();
    return extensions != nullptr &&
           Check("RemoveFeatures", extensions->RemoveFeatureImplementer(
                                       *BoundWorld(), actor.Handle(), implementer.Handle()));
}

tags::Tag ActorExtensionSystem::InitState(WeakObjectRef<Actor> actor,
                                          StringView feature) const noexcept {
    const ActorExtensionSubsystem* const extensions = Extensions();
    if (extensions == nullptr) {
        return {};
    }

    const Optional<Name> name = FindName(feature);
    const tags::TagId state =
        name.HasValue() ? extensions->InitStateOf(actor.Handle(), name.Value()) : tags::TagId{};
    // 상태가 있으면 이 사전의 번호다.
    return state.IsValid() ? tags::FromTagId(*BoundWorld()->Tags(), state) : tags::Tag{};
}

bool ActorExtensionSystem::HasReached(WeakObjectRef<Actor> actor, StringView feature,
                                      const tags::Tag& state) const noexcept {
    const ActorExtensionSubsystem* const extensions = Extensions();
    if (extensions == nullptr) {
        return false;
    }

    const Optional<tags::TagId> desired = ReadTag("HasReached", state);
    const Optional<Name> name = FindName(feature);
    return desired.HasValue() && name.HasValue() &&
           extensions->HasFeatureReachedInitState(actor.Handle(), name.Value(), desired.Value());
}

bool ActorExtensionSystem::HaveAllReached(WeakObjectRef<Actor> actor, const tags::Tag& state,
                                          StringView excluding) const noexcept {
    const ActorExtensionSubsystem* const extensions = Extensions();
    if (extensions == nullptr) {
        return false;
    }

    // 없는 이름이면 뺄 기능도 없다.
    const Optional<tags::TagId> desired = ReadTag("HaveAllReached", state);
    const Optional<Name> name = FindName(excluding);
    return desired.HasValue() &&
           extensions->HaveAllFeaturesReachedInitState(actor.Handle(), desired.Value(),
                                                       name.HasValue() ? name.Value() : Name());
}

WeakObjectRef<Object> ActorExtensionSystem::Implementer(WeakObjectRef<Actor> actor,
                                                        StringView feature) const noexcept {
    const ActorExtensionSubsystem* const extensions = Extensions();
    if (extensions == nullptr) {
        return {};
    }

    const Optional<Name> name = FindName(feature);
    return name.HasValue()
               ? WeakObjectRef<Object>(extensions->ImplementerOf(actor.Handle(), name.Value()))
               : WeakObjectRef<Object>();
}

WeakObjectRef<InitStateWait>
ActorExtensionSystem::WaitForInitState(WeakObjectRef<Actor> actor, StringView feature,
                                       const tags::Tag& state) const noexcept {
    constexpr StringView Function("WaitForInitState");
    using Started = WeakObjectRef<InitStateWait>;
    using Record = detail::InitStateWaitRecord;
    ActorExtensionSubsystem* const extensions = Extensions();
    if (extensions == nullptr) {
        return Started();
    }

    const Optional<tags::TagId> required = ReadTag(Function, state);
    if (!required.HasValue()) {
        return Started();
    }

    const Optional<Name> name = MakeName(Function, feature);
    if (!name.HasValue()) {
        return Started();
    }

    const auto fail = [&](ErrorCode error) noexcept {
        static_cast<void>(Fail(Function, error));
        return Started();
    };
    auto made = SharedPtr<Record>::TryMake(*allocator_);
    if (!made) {
        return fail(made.Error());
    }

    const SharedPtr<Record> record = made.Value();
    auto handler = InitStateHandler::TryCreate(
        *allocator_, [target = WeakPtr<Record>(record)](const InitStateChange&) noexcept {
            if (const SharedPtr<Record> waiting = target.Lock()) {
                waiting->reached = true;
            }
        });
    if (!handler) {
        return fail(handler.Error());
    }

    World& world = *BoundWorld();
    auto wait = world.Objects().NewObject<InitStateWait>(world.Access(), TypeIdOf<InitStateWait>());
    if (!wait) {
        return fail(wait.Error());
    }

    const ObjectHandle handle = wait.Value().Handle();
    record->wait = Move(wait.Value());
    auto watching = extensions->WatchActorInitState(world, actor.Handle(), name.Value(),
                                                    required.Value(), Move(handler.Value()), true);
    if (!watching) {
        return fail(watching.Error());
    }

    record->watch = Move(watching.Value());
    if (auto listed = waits_.TryPushBack(record); !listed) {
        return fail(listed.Error());
    }

    static_cast<void>(world.With<InitStateWait>(
        handle, [&record](InitStateWait& value) noexcept { value.record_ = record; }));
    return Started(handle);
}

// --- event ---

void ActorExtensionSystem::Forward(const InitStateChange& change) noexcept {
    // 맵을 바꾸는 동안 다음 World의 변화가 올 수 있다. 듣는 스크립트가 없으면 이름도 읽지 않는다.
    if (!forwarding_ || BoundWorld() != &change.world || !initStateChanged.IsBound()) {
        return;
    }

    World& world = change.world;
    NamePool* const names = world.Objects().Names();
    String feature(*allocator_);
    auto lease = names != nullptr ? names->Acquire(change.feature)
                                  : Result<NameLease>::Failure(ErrorCode::NotReady);
    if (!lease) {
        (void)Fail("InitStateChanged", lease.Error());
        return;
    }

    if (!Check("InitStateChanged", feature.TryAppend(lease.Value().View()))) {
        return;
    }

    initStateChanged.Broadcast(EventContext{world.Objects(), world.Access(), Handle()},
                               WeakObjectRef<Actor>(change.actor), feature,
                               WeakObjectRef<Object>(change.implementer),
                               tags::FromTagId(*world.Tags(), change.state));
}

void ActorExtensionSystem::Forward(World& world, ObjectHandle actor, tags::TagId event) noexcept {
    if (!forwarding_ || BoundWorld() != &world || !extensionEventSent.IsBound()) {
        return;
    }

    extensionEventSent.Broadcast(EventContext{world.Objects(), world.Access(), Handle()},
                                 WeakObjectRef<Actor>(actor),
                                 tags::FromTagId(*world.Tags(), event));
}

} // namespace rocks

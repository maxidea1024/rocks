#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldLog.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>

// 외부 instance 수명 통로(Docs/Design/ScriptRuntime/11-EI3-Plan.ko.md 14절 EI3b1a): 타입 함수표의
// 수명 칸을 World 수명 dispatch에 잇는 공용 도우미다. 통로는 Sparks를 모른다.

namespace rocks {

namespace {

// 클래스 Tick 기본값의 단계다(범위 밖은 읽기 계약 위반).
TickPhase ExternalTickPhaseOf(ExternalTickPhase phase) noexcept {
    switch (phase) {
    case ExternalTickPhase::PrePhysics:
        return TickPhase::PrePhysics;
    case ExternalTickPhase::PostPhysics:
        return TickPhase::PostPhysics;
    case ExternalTickPhase::PreRender:
        return TickPhase::PreRender;
    case ExternalTickPhase::Count:
        break;
    }

    platform::Fatal("World read an out-of-range external tick phase");
}

// 클래스 지정이 만드는 phase·interval·priority다: 지정하지 않은 값은 TickSettings 기본값이다
// (ScriptRuntime 29장 32.9절 b2-D3 — 엔진 C++ 클래스는 이 세 기본값을 바꾸지 않는다).
TickSettings ExternalRevisionTicksOf(const ExternalTickDefaults& defaults) noexcept {
    TickSettings settings;
    if ((defaults.set & ExternalTickPhaseSet) != 0) {
        settings.phase = ExternalTickPhaseOf(defaults.phase);
    }

    if ((defaults.set & ExternalTickIntervalSet) != 0) {
        settings.intervalSeconds = defaults.intervalSeconds;
    }

    if ((defaults.set & ExternalTickPrioritySet) != 0) {
        settings.priority = defaults.priority;
    }

    return settings;
}

const char* ExternalHookName(ExternalLifecycleHook hook) noexcept {
    switch (hook) {
    case ExternalLifecycleHook::Awake:
        return "Awake";
    case ExternalLifecycleHook::Enable:
        return "Enable";
    case ExternalLifecycleHook::Start:
        return "Start";
    case ExternalLifecycleHook::Tick:
        return "Tick";
    case ExternalLifecycleHook::FixedTick:
        return "FixedTick";
    case ExternalLifecycleHook::LateTick:
        return "LateTick";
    case ExternalLifecycleHook::Disable:
        return "Disable";
    case ExternalLifecycleHook::Destroy:
        return "Destroy";
    case ExternalLifecycleHook::Construct:
        return "Construct";
    case ExternalLifecycleHook::Count:
        break;
    }

    return "Unknown";
}

} // namespace

ExternalLifecycleHook World::ExternalTickHookOf(uint8 hook) noexcept {
    switch (hook) {
    case detail::TickHookFixed:
        return ExternalLifecycleHook::FixedTick;
    case detail::TickHookLate:
        return ExternalLifecycleHook::LateTick;
    default:
        return ExternalLifecycleHook::Tick;
    }
}

ExternalEndReason World::ToExternalEndReason(EndPlayReason reason) noexcept {
    switch (reason) {
    case EndPlayReason::Destroyed:
        return ExternalEndReason::Destroyed;
    case EndPlayReason::LevelTransition:
        return ExternalEndReason::LevelTransition;
    case EndPlayReason::RemovedFromWorld:
        return ExternalEndReason::RemovedFromWorld;
    case EndPlayReason::Quit:
        return ExternalEndReason::Quit;
    case EndPlayReason::TryoutEnded:
        return ExternalEndReason::TryoutEnded;
    }

    platform::Fatal("World could not map an end-play reason for an external lifecycle hook");
}

uint16 World::ExternalTickBit(uint8 hook) noexcept {
    return static_cast<uint16>(ExternalLifecycleHookBit(ExternalTickHookOf(hook)));
}

uint16 World::ExternalHooksOf(const Object& value) noexcept {
    const TypeLease type = value.GetType();
    const RuntimeExternalInstanceOps& ops = type.Ops().externalInstance;
    return ops.lifecycle != nullptr ? static_cast<uint16>(ops.lifecycleHooks) : uint16{0};
}

bool World::ApplyExternalTickDefaults(const Object& value, ObjectHandle object,
                                      TickSettings& settings) noexcept {
    // 함수표는 타입 레코드에 있고 그 타입의 객체가 사는 동안 해제되지 않는다.
    const TypeLease type = value.GetType();
    const ExternalTickDefaults& defaults = type.Ops().externalInstance.tickDefaults;
    if (defaults.set == 0) {
        return false;
    }

    TickSettings changed = settings;
    if ((defaults.set & ExternalTickPhaseSet) != 0) {
        changed.phase = ExternalTickPhaseOf(defaults.phase);
    }

    if ((defaults.set & ExternalTickIntervalSet) != 0) {
        changed.intervalSeconds = defaults.intervalSeconds;
    }

    if ((defaults.set & ExternalTickPrioritySet) != 0) {
        changed.priority = defaults.priority;
    }

    if (!IsValidTickSettings(changed)) {
        // 같은 타입은 생성마다 같은 결과라 경고는 타입마다 한 번이다(장부를 못 늘리면 다시 알린다).
        const TypeId id = type.Schema().id;
        for (const TypeId& warned : invalidTickDefaultTypes_) {
            if (warned == id) {
                return false;
            }
        }

        static_cast<void>(invalidTickDefaultTypes_.TryPushBack(id));
        LogContextScope context("World", Name());
        Log::Warning(LogWorld,
                     "Class tick defaults of {Type} (object #{Slot}) do not make valid tick "
                     "settings (phase {Phase}, interval {Interval}); objects of this type keep "
                     "their own (phase {OwnPhase}, interval {OwnInterval}) ({Code})",
                     StringView(type.Schema().toolName.Data(), type.Schema().toolName.Size()),
                     object.slot, TickPhaseName(changed.phase), changed.intervalSeconds,
                     TickPhaseName(settings.phase), settings.intervalSeconds,
                     DiagExternalTickDefaultsInvalid);
        return false;
    }

    // 직접 쓴다(setter·통지 없음): 생성 경로가 Tick 등록·관찰자보다 앞에서 부르기 때문이다 — 이
    // 자리(RecordComponent·FinishSpawning 앞)를 지킨다.
    settings = changed;
    return true;
}

const RuntimeExternalInstanceOps* World::ExternalLifecycleOf(const Object& value,
                                                             ExternalLifecycleHook hook) noexcept {
    // 함수표는 타입 레코드에 있고 그 타입의 객체가 사는 동안 해제되지 않는다(TypeRegistry가 객체가
    // 남은 타입의 해제를 Busy로 거부한다).
    const TypeLease type = value.GetType();
    const RuntimeExternalInstanceOps& ops = type.Ops().externalInstance;
    if (ops.lifecycle == nullptr || (ops.lifecycleHooks & ExternalLifecycleHookBit(hook)) == 0) {
        return nullptr;
    }

    return &ops;
}

ExternalLifecycleCall World::ExternalCall(ExternalLifecycleHook hook) const noexcept {
    ExternalLifecycleCall call;
    call.hook = hook;
    // Tick 프레임(WorldTicks.cpp)과 같은 판정이다: 디버그 단일 스텝 프레임은 pause가 아니다.
    call.paused = IsFramePaused();
    call.phase = static_cast<uint8>(TickPhase::PrePhysics);
    call.frameIndex = lastStep_.frameIndex;
    return call;
}

ExternalLifecycleOutcome World::RunExternalLifecycle(ObjectHandle object,
                                                     const RuntimeExternalInstanceOps& ops,
                                                     const ExternalLifecycleCall& call,
                                                     bool* failed) noexcept {
    // 생성의 실패가 되는 hook이다(SL 5.1절 SD43 — Awake·Construct와 생성 중 Enable).
    const bool creation = call.hook == ExternalLifecycleHook::Awake ||
                          call.hook == ExternalLifecycleHook::Construct ||
                          (call.hook == ExternalLifecycleHook::Enable && call.spawning);
    auto result = ops.lifecycle(ops, object, call);
    if (!result) {
        // 기반 오류는 문맥과 무관하게 센다. 생성 hook이면 그 생성의 실패다.
        LogContextScope context("World", Name());
        Log::Warning(LogWorld,
                     "External lifecycle hook {Hook} of object #{Slot} failed: {Error} ({Code})",
                     ExternalHookName(call.hook), object.slot, ErrorCodeName(result.Error()),
                     DiagExternalLifecycleFailed);
        ++externalLifecycleFailures_;
        if (failed != nullptr) {
            *failed = true;
        }

        return creation ? ExternalLifecycleOutcome::Faulted : ExternalLifecycleOutcome::Done;
    }

    const ExternalLifecycleOutcome outcome = result.Value();
    const bool allowed = outcome == ExternalLifecycleOutcome::Done ||
                         (outcome == ExternalLifecycleOutcome::Pending &&
                          call.hook == ExternalLifecycleHook::Start) ||
                         (outcome == ExternalLifecycleOutcome::Faulted && creation);
    if (!allowed) {
        LogContextScope context("World", Name());
        Log::Error(LogWorld,
                   "External lifecycle hook {Hook} of object #{Slot} returned {Outcome}, which "
                   "only {Allowed} may return; treating it as done ({Code})",
                   ExternalHookName(call.hook), object.slot,
                   outcome == ExternalLifecycleOutcome::Pending ? "Pending" : "Faulted",
                   outcome == ExternalLifecycleOutcome::Pending
                       ? "Start"
                       : "Awake, Construct and spawning Enable",
                   DiagExternalLifecycleContract);
        return ExternalLifecycleOutcome::Done;
    }

    return outcome;
}

bool World::ConstructExternalActor(ObjectHandle actor) noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return true;
    }

    if (!record->decoded) {
        const RuntimeExternalInstanceOps* constructOps = nullptr;
        auto read = With<Actor>(actor, [&](Actor& value) noexcept {
            constructOps = ExternalLifecycleOf(value, ExternalLifecycleHook::Construct);
        });
        if (read && constructOps != nullptr) {
            ExternalLifecycleCall call = ExternalCall(ExternalLifecycleHook::Construct);
            call.fresh = true;
            call.spawning = true;
            if (RunExternalLifecycle(actor, *constructOps, call) ==
                ExternalLifecycleOutcome::Faulted) {
                return false;
            }
        }
    }

    // 초기화가 Component를 더하면 배열이 길어지므로 크기를 매번 다시 읽는다(더한 Component는
    // AddComponent가 이미 했다 — 표지가 막는다).
    for (usize index = 0;; ++index) {
        const ComponentSlot slot = ComponentSlotAt(actor, index);
        if (index >= slot.count) {
            return true;
        }

        if (!slot.component.IsNull() && !ConstructExternalComponent(slot.component)) {
            return false;
        }
    }
}

bool World::ConstructExternalComponent(ObjectHandle component) noexcept {
    const RuntimeExternalInstanceOps* constructOps = nullptr;
    auto pending = With<Component>(component, [&](Component& value) noexcept {
        if (value.externalConstructed_ || value.externalDecoded_ || !value.registered_ ||
            value.state_ == ComponentState::PendingDestroy) {
            return false;
        }

        value.externalConstructed_ = true;
        constructOps = ExternalLifecycleOf(value, ExternalLifecycleHook::Construct);
        return constructOps != nullptr;
    });
    if (!pending || !pending.Value()) {
        return true;
    }

    ExternalLifecycleCall call = ExternalCall(ExternalLifecycleHook::Construct);
    call.fresh = true;
    call.spawning = true;
    if (RunExternalLifecycle(component, *constructOps, call) != ExternalLifecycleOutcome::Faulted) {
        return true;
    }

    auto destroyed = MarkComponentDestroy(component);
    (void)destroyed;
    return false;
}

TickSettings World::EffectiveTickSettings(uint16 hooks, const TickSettings& settings,
                                          uint8& externalOnly) noexcept {
    TickSettings effective = settings;
    externalOnly = 0;
    bool* wanted[detail::TickHookCount] = {&effective.tick, &effective.fixedTick,
                                           &effective.lateTick};
    for (uint8 hook = 0; hook < detail::TickHookCount; ++hook) {
        if ((hooks & ExternalTickBit(hook)) != 0 && !*wanted[hook]) {
            *wanted[hook] = true;
            externalOnly = static_cast<uint8>(externalOnly | (1u << hook));
        }
    }

    return effective;
}

uint16 World::LiveExternalHooks(uint16 hooks, bool ticksStopped) noexcept {
    if (!ticksStopped) {
        return hooks;
    }

    for (uint8 hook = 0; hook < detail::TickHookCount; ++hook) {
        hooks = static_cast<uint16>(hooks & ~ExternalTickBit(hook));
    }

    return hooks;
}

bool World::TicksActive(const Component& component) noexcept {
    return component.enabledApplied_ && component.tickEnabled_ && !component.externalStartHeld_;
}

void World::RunComponentDestroyHooks(ObjectHandle component) noexcept {
    bool awake = false;
    const RuntimeExternalInstanceOps* ops = nullptr;
    EndPlayReason reason = EndPlayReason::Destroyed;
    auto read = With<Component>(component, [&](Component& value) noexcept {
        awake = value.awake_;
        value.awake_ = false;
        if (value.externalAwake_) {
            value.externalAwake_ = false;
            ops = ExternalLifecycleOf(value, ExternalLifecycleHook::Destroy);
        }

        reason = value.endReason_;
    });
    if (!read) {
        return;
    }

    // 정리 hook은 통로(파생) → C++(기반) 순이다.
    if (ops != nullptr) {
        ExternalLifecycleCall call = ExternalCall(ExternalLifecycleHook::Destroy);
        call.endReason = ToExternalEndReason(reason);
        (void)RunExternalLifecycle(component, *ops, call);
    }

    if (awake) {
        auto called = With<Component>(
            component, [](Component& value) noexcept { value.OnDestroy(value.endReason_); });
        (void)called;
    }
}

void World::BeginExternalStart(ObjectHandle object) noexcept {
    if (ComponentRecord* component = FindComponentRecord(object)) {
        component->startHookBegun = true;
    } else if (ActorRecord* actor = FindActorRecord(object)) {
        actor->startHookBegun = true;
    }
}

Result<void> World::CompleteExternalStart(ObjectHandle object) noexcept {
    ObjectAccessScope scope(Access());
    if (ActorRecord* record = FindActorRecord(object)) {
        if (record->state == ActorState::PendingDestroy) {
            return Result<void>::Success();
        }

        if (!record->startHeld) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        record->startHeld = false;
        auto wanted = With<Actor>(object, [](Actor& value) noexcept { return value.tickEnabled_; });
        record = FindActorRecord(object);
        if (record != nullptr) {
            SetTicksEnabled(record->ticks, TicksActive(*record, wanted && wanted.Value()));
        }

        return Result<void>::Success();
    }

    auto completed = With<Component>(object, [this, object](Component& value) noexcept {
        if (value.world_ != this) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }

        if (value.state_ == ComponentState::PendingDestroy) {
            return Result<void>::Success();
        }

        if (!value.externalStartHeld_) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        value.externalStartHeld_ = false;
        SetTicksEnabled(value.ticks_, TicksActive(value));
        SyncTickFunctionsEnabled(object, value.enabledApplied_);
        return Result<void>::Success();
    });
    if (!completed && completed.Error() == ErrorCode::Destroyed) {
        return Result<void>::Success();
    }

    if (!completed && completed.Error() != ErrorCode::InvalidArgument) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    return completed;
}

Result<void> World::StopExternalTicks(ObjectHandle object) noexcept {
    ObjectAccessScope scope(Access());
    if (ActorRecord* record = FindActorRecord(object)) {
        if (!record->externalTicksStopped) {
            record->externalTicksStopped = true;
            RefreshTicks(object); // 시작 전이면 시작이 표지를 보고 등록한다
        }

        return Result<void>::Success();
    }

    auto marked = With<Component>(object, [this](Component& value) noexcept {
        if (value.world_ != this) {
            return Result<bool>::Failure(ErrorCode::StaleHandle);
        }

        const bool changed = !value.externalTicksStopped_;
        value.externalTicksStopped_ = true;
        return Result<bool>::Success(changed);
    });
    if (!marked) {
        return Result<void>::Failure(
            marked.Error() == ErrorCode::Destroyed ? ErrorCode::Destroyed : ErrorCode::StaleHandle);
    }

    if (marked.Value()) {
        RefreshTicks(object); // 시작 전이면 시작 등록이 표지를 본다
    }

    return Result<void>::Success();
}

Result<void> World::RestoreExternalTicks(ObjectHandle object) noexcept {
    ObjectAccessScope scope(Access());
    if (ActorRecord* record = FindActorRecord(object)) {
        if (record->externalTicksStopped) {
            record->externalTicksStopped = false;
            RefreshTicks(object);
        }

        return Result<void>::Success();
    }

    auto cleared = With<Component>(object, [this](Component& value) noexcept {
        if (value.world_ != this) {
            return Result<bool>::Failure(ErrorCode::StaleHandle);
        }

        const bool changed = value.externalTicksStopped_;
        value.externalTicksStopped_ = false;
        return Result<bool>::Success(changed);
    });
    if (!cleared) {
        return Result<void>::Failure(cleared.Error() == ErrorCode::Destroyed
                                         ? ErrorCode::Destroyed
                                         : ErrorCode::StaleHandle);
    }

    if (cleared.Value()) {
        RefreshTicks(object);
    }

    return Result<void>::Success();
}

template <class Target>
uint16 World::ReviseExternalTicks(Target& value, ObjectHandle object,
                                  const ExternalTickDefaults& previous) noexcept {
    // 함수표는 타입 레코드에 있고 그 타입의 객체가 사는 동안 해제되지 않는다.
    const TypeLease type = value.GetType();
    const TickSettings before = ExternalRevisionTicksOf(previous);
    const TickSettings after = ExternalRevisionTicksOf(type.Ops().externalInstance.tickDefaults);
    const TickSettings stored = value.tickSettings_;
    TickSettings changed = stored;
    if (stored.phase == before.phase) {
        changed.phase = after.phase;
    }

    if (stored.intervalSeconds == before.intervalSeconds) {
        changed.intervalSeconds = after.intervalSeconds;
    }

    if (stored.priority == before.priority) {
        changed.priority = after.priority;
    }

    const bool differs = changed.phase != stored.phase ||
                         changed.intervalSeconds != stored.intervalSeconds ||
                         changed.priority != stored.priority;
    if (differs && !IsValidTickSettings(changed)) {
        LogContextScope context("World", Name());
        Log::Warning(LogWorld,
                     "The new revision of {Type} (object #{Slot}) gives tick defaults that do not "
                     "make valid tick settings (phase {Phase}, interval {Interval}); the object "
                     "keeps its own (phase {OwnPhase}, interval {OwnInterval}) ({Code})",
                     StringView(type.Schema().toolName.Data(), type.Schema().toolName.Size()),
                     object.slot, TickPhaseName(changed.phase), changed.intervalSeconds,
                     TickPhaseName(stored.phase), stored.intervalSeconds,
                     DiagExternalTickDefaultsInvalid);
    } else if (differs) {
        // 생성 setter로 쓴다(변경 통지 하나). 다시 등록은 호출자가 바로 한다(편집 효과는 잡아
        // 둔다).
        value.HoldEditEffect(EditEffect::Ticks);
        auto assigned = value.AssignTickSettings(changed);
        value.ReleaseEditEffect(EditEffect::Ticks);
        if (!assigned) {
            LogContextScope context("World", Name());
            Log::Warning(LogWorld,
                         "Object #{Slot} could not take the tick defaults of its new type revision "
                         "({Error})",
                         object.slot, ErrorCodeName(assigned.Error()));
        }
    }

    return ExternalHooksOf(value);
}

Result<void> World::ApplyExternalRevision(ObjectHandle object,
                                          const ExternalTickDefaults& previous) noexcept {
    ObjectAccessScope scope(Access());
    if (ActorRecord* record = FindActorRecord(object)) {
        if (record->state == ActorState::PendingDestroy) {
            return Result<void>::Success();
        }

        auto hooks = With<Actor>(object, [&](Actor& value) noexcept {
            return ReviseExternalTicks(value, object, previous);
        });
        record = FindActorRecord(object);
        if (!hooks || record == nullptr) {
            return Result<void>::Failure(ErrorCode::Destroyed);
        }

        // 깨기 전이면 Awake가 지금 타입에서 읽는다.
        if (record->awake) {
            record->externalHooks = hooks.Value();
        }

        RefreshTicks(object);
        return Result<void>::Success();
    }

    auto revised = With<Component>(object, [&](Component& value) noexcept {
        if (value.world_ != this) {
            return Result<bool>::Failure(ErrorCode::StaleHandle);
        }

        if (value.state_ == ComponentState::PendingDestroy) {
            return Result<bool>::Success(false);
        }

        const uint16 hooks = ReviseExternalTicks(value, object, previous);
        if (value.awake_) {
            value.externalHooks_ = hooks;
        }

        return Result<bool>::Success(true);
    });
    if (!revised) {
        return Result<void>::Failure(revised.Error() == ErrorCode::Destroyed
                                         ? ErrorCode::Destroyed
                                         : ErrorCode::StaleHandle);
    }

    if (revised.Value()) {
        RefreshTicks(object);
    }

    return Result<void>::Success();
}

} // namespace rocks

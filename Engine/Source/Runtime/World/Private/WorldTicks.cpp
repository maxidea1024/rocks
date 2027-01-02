#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Clock.h>
#include <TraceCapture/TraceCpuScope.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/Physics/PhysicsScene.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldLog.h>

namespace rocks {

namespace {

// hook별 실행 단계다. OnTick은 설정한 단계, OnFixedTick은 Physics, OnLateTick은 LateUpdate다.
TickPhase HookPhase(uint8 hook, const TickSettings& settings) noexcept {
    switch (hook) {
    case detail::TickHookFixed:
        return TickPhase::Physics;
    case detail::TickHookLate:
        return TickPhase::LateUpdate;
    default:
        return settings.phase;
    }
}

bool HookWanted(uint8 hook, const TickSettings& settings) noexcept {
    switch (hook) {
    case detail::TickHookFixed:
        return settings.fixedTick;
    case detail::TickHookLate:
        return settings.lateTick;
    default:
        return settings.tick;
    }
}

} // namespace

// --- Tick 등록 ---

void World::RegisterTicks(ObjectHandle object, uint8 kind, const TickSettings& settings,
                          bool enabled, TickHandle (&handles)[detail::TickHookCount],
                          uint8 externalOnly) noexcept {
    for (uint8 hook = 0; hook < detail::TickHookCount; ++hook) {
        if (!handles[hook].IsNull() || !HookWanted(hook, settings)) {
            continue;
        }

        TickRegistration registration;
        registration.target = {object, kind, hook};
        registration.phase = HookPhase(hook, settings);
        registration.priority = settings.priority;
        registration.intervalSeconds = settings.intervalSeconds;
        registration.tickWhenPaused = settings.tickWhenPaused && ((externalOnly >> hook) & 1) == 0;
        registration.enabled = enabled;
        // 설정은 FinishSpawning·AddComponent에서 검증했다. 할당 실패만 남으며 그 hook은 Tick 없이
        // 동작한다.
        auto registered = ticks_.Register(registration);
        if (registered) {
            handles[hook] = registered.Value();
            // 시작 전에 선언했거나 상대가 먼저 등록하며 남긴 의존을 건다(15.3절 ERD5).
            ApplyTickDeclarations({object, static_cast<TickHook>(hook)}, handles[hook], handles);
        }
    }
}

void World::UnregisterTicks(TickHandle (&handles)[detail::TickHookCount]) noexcept {
    for (TickHandle& handle : handles) {
        if (!handle.IsNull()) {
            auto removed = ticks_.Unregister(handle);
            (void)removed;
            handle = {};
        }
    }
}

void World::SetTicksEnabled(TickHandle (&handles)[detail::TickHookCount], bool enabled) noexcept {
    for (TickHandle& handle : handles) {
        if (!handle.IsNull()) {
            auto changed = ticks_.SetEnabled(handle, enabled);
            (void)changed;
        }
    }
}

void World::RefreshTicks(ObjectHandle object) noexcept {
    if (ActorRecord* record = FindActorRecord(object); record != nullptr) {
        // 시작 전이면 시작(ProcessStarts)이 지금 설정으로 등록한다.
        if (record->state != ActorState::Playing) {
            return;
        }

        TickSettings settings;
        bool tickEnabled = false;
        uint8 externalOnly = 0;
        const uint16 hooks = LiveExternalHooks(record->externalHooks, record->externalTicksStopped);
        auto read = With<Actor>(object, [&](Actor& value) noexcept {
            settings = EffectiveTickSettings(hooks, value.tickSettings_, externalOnly);
            tickEnabled = value.tickEnabled_;
        });
        record = FindActorRecord(object);
        if (!read || record == nullptr) {
            return;
        }

        RefreshTickHandles(object, detail::TickKindActor, settings,
                           TicksActive(*record, tickEnabled), record->ticks, externalOnly);
        return;
    }

    TickSettings settings;
    bool enabled = false;
    uint8 externalOnly = 0;
    ObjectHandle owner;
    TickHandle handles[detail::TickHookCount];
    auto read = With<Component>(object, [&](Component& value) noexcept {
        settings = EffectiveTickSettings(
            LiveExternalHooks(value.externalHooks_, value.externalTicksStopped_),
            value.tickSettings_, externalOnly);
        enabled = TicksActive(value);
        owner = value.owner_;
        for (uint32 hook = 0; hook < detail::TickHookCount; ++hook) {
            handles[hook] = value.ticks_[hook];
        }

        return value.state_ == ComponentState::Playing;
    });
    const ActorRecord* record = FindActorRecord(owner);
    // 시작 전이면 시작(RegisterComponentTicks)이 지금 설정으로 등록한다.
    if (!read || !read.Value() || record == nullptr || record->state != ActorState::Playing) {
        return;
    }

    RefreshTickHandles(object, detail::TickKindComponent, settings, enabled, handles, externalOnly);
    auto stored = With<Component>(object, [&](Component& value) noexcept {
        for (uint32 hook = 0; hook < detail::TickHookCount; ++hook) {
            value.ticks_[hook] = handles[hook];
        }
    });
    if (!stored) {
        UnregisterTicks(handles);
        return;
    }

    // Component 색인의 사본도 맞춘다. 다시 등록한 주 hook handle을 보조 항목 의존(RegisteredTick)과
    // 우회 파괴 정리가 읽는다(15.6절).
    ComponentRecord* entry = componentRecords_.Find(object.slot);
    if (entry != nullptr && entry->component == object) {
        for (uint32 hook = 0; hook < detail::TickHookCount; ++hook) {
            entry->ticks[hook] = handles[hook];
        }
    }
}

void World::RefreshTickHandles(ObjectHandle object, uint8 kind, const TickSettings& settings,
                               bool enabled, TickHandle (&handles)[detail::TickHookCount],
                               uint8 externalOnly) noexcept {
    for (uint8 hook = 0; hook < detail::TickHookCount; ++hook) {
        TickHandle& handle = handles[hook];
        if (handle.IsNull()) {
            continue;
        }

        auto current = ticks_.RegistrationOf(handle);
        // 꺼진 hook과 제자리에서 바꿀 수 없는 tickWhenPaused 변경은 풀고 아래에서 다시 등록한다.
        const bool whenPaused = settings.tickWhenPaused && ((externalOnly >> hook) & 1) == 0;
        if (!current || !HookWanted(hook, settings) ||
            current.Value().tickWhenPaused != whenPaused) {
            (void)ticks_.Unregister(handle);
            handle = {};
            continue;
        }

        const TickRegistration& registered = current.Value();
        const TickPhase phase = HookPhase(hook, settings);
        Result<void> changed = Result<void>::Success();
        if (registered.phase != phase) {
            changed = ticks_.SetPhase(handle, phase);
        }

        if (changed && registered.priority != settings.priority) {
            changed = ticks_.SetPriority(handle, settings.priority);
        }

        if (changed && registered.intervalSeconds != settings.intervalSeconds) {
            changed = ticks_.SetInterval(handle, settings.intervalSeconds);
        }

        if (!changed) {
            Log::Warning(LogWorld, "Object #{Slot} could not update its tick hook {Hook} ({Error})",
                         object.slot, hook, ErrorCodeName(changed.Error()));
        }
    }

    RegisterTicks(object, kind, settings, enabled, handles, externalOnly);
}

void World::RegisterComponentTicks(ObjectHandle component) noexcept {
    TickSettings settings;
    bool enabled = false;
    uint8 externalOnly = 0;
    ObjectHandle owner;
    TickHandle handles[detail::TickHookCount];
    auto read = With<Component>(component, [&](Component& value) noexcept {
        settings = EffectiveTickSettings(
            LiveExternalHooks(value.externalHooks_, value.externalTicksStopped_),
            value.tickSettings_, externalOnly);
        enabled = TicksActive(value);
        owner = value.owner_;
        for (uint32 hook = 0; hook < detail::TickHookCount; ++hook) {
            handles[hook] = value.ticks_[hook];
        }

        return value.state_ == ComponentState::Playing;
    });
    const ActorRecord* record = FindActorRecord(owner);
    if (!read || !read.Value() || record == nullptr || record->state != ActorState::Playing) {
        return;
    }

    // 소유 Actor 뒤에 두는 자동 간선은 없다(UE에 Actor → Component 기본 의존이 없다 — 15.3절 ERD1).
    // Actor Tick이 먼저 등록되므로 같은 priority면 등록 순서로 Actor가 먼저다.
    RegisterTicks(component, detail::TickKindComponent, settings, enabled, handles, externalOnly);

    auto stored = With<Component>(component, [&](Component& value) noexcept {
        for (uint32 hook = 0; hook < detail::TickHookCount; ++hook) {
            value.ticks_[hook] = handles[hook];
        }
    });
    if (!stored) {
        UnregisterTicks(handles);
        return;
    }

    // Component 색인의 사본도 맞춘다(우회 파괴된 Component의 등록을 정리 단계가 해제한다).
    ComponentRecord* entry = componentRecords_.Find(component.slot);
    if (entry == nullptr || entry->component != component) {
        return;
    }

    for (uint32 hook = 0; hook < detail::TickHookCount; ++hook) {
        entry->ticks[hook] = handles[hook];
    }

    // 보조 Tick 항목을 등록할 자리다(15.6절 — UE RegisterComponentTickFunctions(true)). 시작
    // 처리의 두 길(StartComponent·소유 Actor 시작)이 모두 여기로 오므로 한 번만 부른다.
    if (entry->tickFunctionsOffered) {
        return;
    }

    entry->tickFunctionsOffered = true;
    auto offered = With<Component>(
        component, [](Component& value) noexcept { value.OnRegisterTickFunctions(); });
    (void)offered;
}

// --- 보조 Tick 항목(15.6절 ERD148) ---

Result<void> World::RegisterTickFunction(ObjectHandle component, uint8 function,
                                         const TickFunctionSettings& settings) noexcept {
    ComponentRecord* entry = componentRecords_.Find(component.slot);
    if (entry == nullptr || entry->component != component) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    const ActorRecord* owner = FindActorRecord(entry->actor);
    if (owner == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (entry->pendingDestroy || owner->state == ActorState::PendingDestroy ||
        IsTickTargetDestroying(component)) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    // 고정 스텝 보조 항목은 없다(UE에도 없다). 그 밖의 단계는 받는다.
    const bool phaseValid = static_cast<uint32>(settings.phase) < TickPhaseCount &&
                            settings.phase != TickPhase::Physics;
    if (function >= ComponentTickFunctionCount || !phaseValid ||
        !math::IsFinite(settings.intervalSeconds) || settings.intervalSeconds < 0.0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    bool declared = false;
    bool playing = false;
    bool active = false;
    auto read = With<Component>(component, [&](Component& value) noexcept {
        declared = (value.declaredTickFunctions_ & (1u << function)) != 0;
        playing = value.state_ == ComponentState::Playing;
        // 보조 항목은 Component 활성과 Start 보류만 따른다(주 Tick 켜짐과 따로 — 15.6절).
        active = value.enabledApplied_ && !value.externalStartHeld_;
    });
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    if (!declared) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    owner = FindActorRecord(entry->actor);
    if (!playing || owner == nullptr || owner->state != ActorState::Playing) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    entry = componentRecords_.Find(component.slot);
    if (ticks_.IsRegistered(entry->functions[function])) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    TickRegistration registration;
    registration.target = {component, detail::TickKindComponent,
                           static_cast<uint8>(detail::TickHookFunctionFirst + function)};
    registration.phase = settings.phase;
    registration.priority = settings.priority;
    registration.intervalSeconds = settings.intervalSeconds;
    registration.tickWhenPaused = settings.tickWhenPaused;
    registration.enabled = active;
    auto registered = ticks_.Register(registration);
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    entry->functions[function] = registered.Value();
    // 시작 전에 선언했거나 상대가 먼저 등록하며 남긴 의존을 건다(ERD5와 같다).
    ApplyTickDeclarations({component, TickFunctionHook(function)}, registered.Value(), nullptr);
    return Result<void>::Success();
}

Result<void> World::UnregisterTickFunction(ObjectHandle component, uint8 function) noexcept {
    ComponentRecord* entry = componentRecords_.Find(component.slot);
    if (entry == nullptr || entry->component != component) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (function >= ComponentTickFunctionCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    TickHandle& handle = entry->functions[function];
    if (!ticks_.IsRegistered(handle)) {
        handle = {};
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto removed = ticks_.Unregister(handle);
    handle = {};
    return removed;
}

bool World::IsTickFunctionRegistered(ObjectHandle component, uint8 function) const noexcept {
    const ComponentRecord* entry = componentRecords_.Find(component.slot);
    if (entry == nullptr || entry->component != component ||
        function >= ComponentTickFunctionCount) {
        return false;
    }

    return ticks_.IsRegistered(entry->functions[function]);
}

void World::UnregisterTickFunctions(ObjectHandle component) noexcept {
    ComponentRecord* entry = componentRecords_.Find(component.slot);
    if (entry == nullptr || entry->component != component) {
        return;
    }

    for (TickHandle& handle : entry->functions) {
        if (!handle.IsNull()) {
            auto removed = ticks_.Unregister(handle);
            (void)removed;
            handle = {};
        }
    }
}

void World::SyncTickFunctionsEnabled(ObjectHandle component, bool active) noexcept {
    ComponentRecord* entry = componentRecords_.Find(component.slot);
    if (entry == nullptr || entry->component != component) {
        return;
    }

    for (TickHandle handle : entry->functions) {
        if (ticks_.IsRegistered(handle)) {
            auto changed = ticks_.SetEnabled(handle, active);
            (void)changed;
        }
    }
}

// --- 프레임 ---

void World::ExecuteTick(const TickTarget& target, const TickContext& context) noexcept {
    if (target.kind == detail::TickKindActor) {
        const ActorRecord* record = FindActorRecord(target.object);
        if (record == nullptr || record->state != ActorState::Playing || !record->enabledApplied) {
            ++skippedTicks_;
            return;
        }

        // 외부 통로 Tick은 C++ hook 뒤, Borrow 밖이다(EI3b1a). pause 중에는 없다.
        const bool external =
            (LiveExternalHooks(record->externalHooks, record->externalTicksStopped) &
             ExternalTickBit(target.hook)) != 0 &&
            !context.paused;
        const RuntimeExternalInstanceOps* ops = nullptr;
        auto called = With<Actor>(target.object, [&](Actor& actor) noexcept {
            if (external) {
                ops = ExternalLifecycleOf(actor, ExternalTickHookOf(target.hook));
            }

            // 통로만 원한 hook이면 C++ 가상 함수를 부르지 않는다.
            if (!HookWanted(target.hook, actor.tickSettings_)) {
                return;
            }

            switch (target.hook) {
            case detail::TickHookFixed:
                actor.OnFixedTick(context);
                break;
            case detail::TickHookLate:
                actor.OnLateTick(context);
                break;
            default:
                actor.OnTick(context);
                break;
            }
        });
        if (called && ops != nullptr) {
            // C++ hook이 자기를 파괴·비활성화했으면 통로를 부르지 않는다.
            const ActorRecord* after = FindActorRecord(target.object);
            if (after != nullptr && after->state == ActorState::Playing && after->enabledApplied) {
                ExternalLifecycleCall call = ExternalCall(ExternalTickHookOf(target.hook));
                call.deltaSeconds = context.deltaSeconds;
                call.paused = context.paused;
                call.phase = static_cast<uint8>(context.phase);
                call.frameIndex = context.frameIndex;
                (void)RunExternalLifecycle(target.object, *ops, call);
            }
        }

        if (!called) {
            // Registry를 직접 조작해 우회 파괴된 Actor다. 레코드를 정리 대기로 돌린다(hook은 받지
            // 못한다).
            ++skippedTicks_;
            ++repairedBypasses_;
            auto removed = ticks_.Unregister(context.handle);
            (void)removed;
            DestroyBypassedActor(target.object);
        }

        return;
    }

    if (target.kind == detail::TickKindSubsystem) {
        ExecuteSubsystemTick(target, context);
        return;
    }

    ROCKS_ASSERT(target.kind == detail::TickKindComponent);
    const RuntimeExternalInstanceOps* ops = nullptr;
    auto called = With<Component>(target.object, [&](Component& component) noexcept {
        // 파괴 대기·비활성 Component와 소유 Actor가 활성 Playing이 아닌 경우는 건너뛴다.
        const ActorRecord* owner = FindActorRecord(component.owner_);
        if (component.state_ != ComponentState::Playing || !component.enabledApplied_ ||
            owner == nullptr || owner->state != ActorState::Playing || !owner->enabledApplied) {
            return false;
        }

        // 보조 Tick 항목이다(15.6절 — 스크립트 통로가 없다).
        if (target.hook >= detail::TickHookFunctionFirst) {
            component.OnTickFunction(
                static_cast<uint8>(target.hook - detail::TickHookFunctionFirst), context);
            return true;
        }

        // 외부 통로 Tick은 C++ hook 뒤, Borrow 밖이다(EI3b1a). pause 중에는 없다.
        if ((LiveExternalHooks(component.externalHooks_, component.externalTicksStopped_) &
             ExternalTickBit(target.hook)) != 0 &&
            !context.paused) {
            ops = ExternalLifecycleOf(component, ExternalTickHookOf(target.hook));
        }

        // 통로만 원한 hook이면 C++ 가상 함수를 부르지 않는다.
        if (!HookWanted(target.hook, component.tickSettings_)) {
            return true;
        }

        switch (target.hook) {
        case detail::TickHookFixed:
            component.OnFixedTick(context);
            break;
        case detail::TickHookLate:
            component.OnLateTick(context);
            break;
        default:
            component.OnTick(context);
            break;
        }

        return true;
    });
    if (called && called.Value() && ops != nullptr) {
        // C++ hook이 자기(또는 소유 Actor)를 파괴·비활성화했으면 통로를 부르지 않는다.
        auto live = With<Component>(target.object, [this](Component& component) noexcept {
            const ActorRecord* owner = FindActorRecord(component.owner_);
            return component.state_ == ComponentState::Playing && component.enabledApplied_ &&
                   owner != nullptr && owner->state == ActorState::Playing && owner->enabledApplied;
        });
        if (live && live.Value()) {
            ExternalLifecycleCall call = ExternalCall(ExternalTickHookOf(target.hook));
            call.deltaSeconds = context.deltaSeconds;
            call.paused = context.paused;
            call.phase = static_cast<uint8>(context.phase);
            call.frameIndex = context.frameIndex;
            (void)RunExternalLifecycle(target.object, *ops, call);
        }
    }

    if (!called) {
        // 우회 파괴된 Component다. 등록을 해제하고 소유 Actor의 간선 정리를 예약한다(복구와 같은
        // 큐 — 한 번만 넣는다).
        auto removed = ticks_.Unregister(context.handle);
        (void)removed;
        if (QueueBypassedComponent(target.object)) {
            ++repairedBypasses_;
        }
    }

    if (!called || !called.Value()) {
        ++skippedTicks_;
    }
}

Result<void> World::UpdateEditorFrame(double realDeltaSeconds) noexcept {
    // 진입 검사는 Settle과 같다(Tick 밖에서 Tick의 정리 일부를 하는 길).
    if (auto entered = CheckSettle(); !entered) {
        return entered;
    }

    // 시간만 진행한다(Rocks Strata 37.18절 STD278 — UE LEVELTICK_TimeOnly). Tick과 같이
    // WorldSettings 시간 범위를 먼저 읽는다. 고정 스텝은 돌리지 않는다.
    RefreshWorldSettingsValues();
    auto plan = clock_.Advance(realDeltaSeconds);
    if (!plan) {
        return Result<void>::Failure(plan.Error());
    }

    lastStep_ = plan.Value();
    ObjectAccessScope scope(Access());
    // Tick과 같은 순서다: 편집 효과(Tick 시작) → 넘긴 지연 변경(7.4절 ERD104 고정 지점) → 편집
    // World에서 도는 Subsystem(16장 ERD202) → 시스템 상태 다시 보내기(PreRender 끝 — UE
    // SendAllEndOfFrameUpdates). 처리 중 hook이 남긴 표시는 다음 프레임 몫이다(Tick과 같다).
    FlushDeferredEditEffects();
    ApplyDeferredChangesAtBoundary();
    RunEditorTickableSubsystems();
    // 방금 돈 subsystem이 미룬 변경도 이번 장면에 싣는다.
    ApplyDeferredChangesAtBoundary();
    FlushSystemStateUpdates();
    // Tick의 끝과 같은 정리다. 남기면 다음 저장이 Settle할 때까지 지운 것이 장면에 남는다.
    if (destroyComponents_.Size() != 0 || destroyActors_.Size() != 0) {
        uint32 rounds = MaxFrameDestroyRounds;
        bool emptied = FlushDestroys(rounds);
        if (RepairBypassedObjects()) {
            emptied = FlushDestroys(rounds);
        }

        NoteCarriedDestroys(emptied);
    }

    return Result<void>::Success();
}

Result<void> World::SetViewLocations(Span<const Vec3d> locations) noexcept {
    viewLocations_.Clear();
    for (const Vec3d& location : locations) {
        if (!location.IsFinite()) {
            continue;
        }

        if (auto added = viewLocations_.TryPushBack(location); !added) {
            viewLocations_.Clear();
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> World::Tick(double realDeltaSeconds) noexcept {
    if (inTick_ || hookDepth_ != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!CanMutate()) {
        return Result<void>::Failure(state_ == WorldState::Created ? ErrorCode::InvalidArgument
                                                                   : ErrorCode::ShuttingDown);
    }

    // 편집·undo가 미룬 효과(변환 전파·가시성·활성 전환·Tick 다시 맞추기)를 먼저 끝낸다
    // (Docs/Design/WorldEditing.ko.md 3.1절 3항).
    FlushDeferredEditEffects();
    ResumeEntityLinks();
    // 이 프레임의 WorldSettings 값(중력·KillZ·시간 범위)을 읽는다(Docs/Design/WorldSettings
    // 3.4.2절 3항 — 편집 효과 뒤, 시계 진행 전).
    RefreshWorldSettingsValues();
    auto plan = clock_.Advance(realDeltaSeconds);
    if (!plan) {
        return Result<void>::Failure(plan.Error());
    }

    const uint64 start = platform::MonotonicNanoseconds();
    inTick_ = true;
    framePhysicsDone_ = false;
    ObjectAccessScope scope(Access());
    HookScope hooks(*this);
    lastStep_ = plan.Value();
    // GC 주기 간격은 실제 경과 시간으로 센다(일시정지·시간 배율과 무관 — GC 설계 17.3절).
    lastRealDeltaSeconds_ = realDeltaSeconds;
    ticks_.BeginFrame();
    skippedTicks_ = 0;
    for (uint64& value : phaseNanoseconds_) {
        value = 0;
    }

    for (uint64& value : engineStageNanoseconds_) {
        value = 0;
    }

    Result<void> outcome = Result<void>::Success();
    TickPhaseFrame frame;
    frame.deltaSeconds = lastStep_.deltaSeconds;
    frame.unscaledDeltaSeconds = lastStep_.unscaledDeltaSeconds;
    frame.frameIndex = lastStep_.frameIndex;
    // 디버그 단일 스텝 프레임은 pause가 아닌 것처럼 실행한다(일반 게임플레이 Tick도 돈다).
    frame.paused = IsFramePaused();
    // Subsystem 프레임 처음(12.14.3절 — UE OnWorldTickStart): 네트워크 수신보다 앞이다.
    RunFrameBeginSubsystems(frame);
    // 네트워크 수신(44.2절 ERD171): 입력보다 앞이다.
    if (auto received = RunEngineStage(EngineStage::NetReceive, TickPhase::PrePhysics, frame);
        !received) {
        outcome = Move(received);
    }

    // 받은 상태로 예측을 바로잡고 남의 객체를 놓는다(44.2절). 수신이 실패해도 돈다.
    for (const EngineStage stage : {EngineStage::NetReconcile, EngineStage::NetInterpolate}) {
        auto ran = RunEngineStage(stage, TickPhase::PrePhysics, frame);
        if (!ran && outcome) {
            outcome = Move(ran);
        }
    }

    // 스크립트 입력 batch(15.4절 ERD102): 시작 처리 앞이라 여기서 Spawn한 Actor는 이번 시작
    // 처리에서 시작한다.
    if (auto input = RunEngineStage(EngineStage::ScriptInput, TickPhase::PrePhysics, frame);
        !input && outcome) {
        outcome = Move(input);
    }

    ProcessStarts();
    // 스크립트가 시작을 기다리게 한 일이다(44.2절): OnStart 뒤, 첫 Tick 앞이다.
    if (auto begun = RunEngineStage(EngineStage::ScriptStarted, TickPhase::PrePhysics, frame);
        !begun && outcome) {
        outcome = Move(begun);
    }

    // 시작을 기다린 네트워크 요청이다(44.2절 ERD252): OnStart 뒤, 첫 Tick 앞이다.
    if (auto started = RunEngineStage(EngineStage::NetStarted, TickPhase::PrePhysics, frame);
        !started && outcome) {
        outcome = Move(started);
    }

    // TickPhase의 차례와 같다.
    static TraceScopeName phaseNames[] = {
        TraceScopeName{"World.PrePhysics"}, TraceScopeName{"World.Physics"},
        TraceScopeName{"World.PostPhysics"}, TraceScopeName{"World.LateUpdate"},
        TraceScopeName{"World.PreRender"}};
    static_assert(sizeof(phaseNames) / sizeof(phaseNames[0]) == TickPhaseCount);
    for (uint32 phaseIndex = 0; phaseIndex < TickPhaseCount; ++phaseIndex) {
        const CpuScope traced(phaseNames[phaseIndex]);
        const TickPhase phase = static_cast<TickPhase>(phaseIndex);
        const uint64 phaseStart = platform::MonotonicNanoseconds();
        // Subsystem 단계 시작(12.14.3절): 그 단계의 엔진 단계·tick보다 앞이다. Physics는 프레임에
        // 한 번, 고정 스텝 앞이다.
        RunPhaseSubsystems(phase, frame, true);
        if (phase == TickPhase::Physics) {
            TickPhaseFrame fixed = frame;
            fixed.deltaSeconds = lastStep_.fixedStepSeconds;
            fixed.unscaledDeltaSeconds = lastStep_.fixedStepSeconds;
            fixed.fixedStepCount = lastStep_.fixedSteps;
            // 미룬 kinematic 갱신은 물리 진행 전 프레임에 한 번 반영한다(UE StartPhysics —
            // pause 중에는 돌지 않는다, PhysicsModule 9.9.6절). 뼈 body 반영은 늘 순간이동이다
            // (UE SetX·SetR).
            if (!frame.paused) {
                FlushDeferredKinematicUpdates();
            }

            inFixedSteps_ = true;
            if (PhysicsScene* scene = GetPhysicsScene(); scene != nullptr) {
                scene->SetFixedStepLoop(true);
            }

            for (uint32 step = 0; step < lastStep_.fixedSteps; ++step) {
                fixed.fixedStepIndex = lastStep_.firstFixedStepIndex + step;
                // 네트워크가 스텝을 시작한다(44.2절 ERD171): 받은 요청을 스크립트보다 먼저 돌린다.
                auto begun = RunEngineStage(EngineStage::NetStepBegin, phase, fixed);
                if (!begun && outcome) {
                    outcome = Move(begun);
                }

                // 그 스텝의 사용자 Fixed hook 앞 스크립트 고정 재개(15.4절 ERD102).
                auto resumed = RunEngineStage(EngineStage::ScriptFixedResume, phase, fixed);
                if (!resumed && outcome) {
                    outcome = Move(resumed);
                }

                // 예측하는 객체의 스텝이다(44.2절). 모든 Fixed hook이 옮겨진 뒤의 위치를 본다.
                auto stepped = RunEngineStage(EngineStage::StepSimulate, phase, fixed);
                if (!stepped && outcome) {
                    outcome = Move(stepped);
                }

                // phase dispatch가 스크립트 단계다(7.4절 ERD104 — 그 안의 스크립트 요청은 끝에
                // 적용한다). Physics는 고정 스텝마다다.
                {
                    ChangeWindow window(*this);
                    RetrySkippedTickEdges();
                    auto ran = ticks_.RunPhase(phase, fixed, *this);
                    if (!ran && outcome) {
                        outcome = Move(ran);
                    }
                }

                // Fixed hook이 한 kinematic 갱신 표시는 그 스텝에 닿게 반영한다(9.9.6절).
                FlushDeferredKinematicUpdates();
                // 그 스텝의 사용자 Fixed hook 뒤 물리 진행(15.4절 — 고정 스텝마다).
                auto simulated = RunEngineStage(EngineStage::PhysicsSimulate, phase, fixed);
                if (!simulated && outcome) {
                    outcome = Move(simulated);
                }

                // 네트워크가 스텝을 끝낸다(44.2절): 그 스텝의 모든 것이 움직인 뒤다.
                auto ended = RunEngineStage(EngineStage::NetStepEnd, phase, fixed);
                if (!ended && outcome) {
                    outcome = Move(ended);
                }
            }

            inFixedSteps_ = false;
            framePhysicsDone_ = true;
            if (PhysicsScene* scene = GetPhysicsScene(); scene != nullptr) {
                scene->SetFixedStepLoop(false);
            }

            // Physics 끝 엔진 단계: 고정 스텝 수와 무관하게 프레임에 한 번(15.4절).
            for (EngineStage stage : {EngineStage::PhysicsResults, EngineStage::StepView,
                                      EngineStage::SkeletalPhysicsFinalize}) {
                auto ran = RunEngineStage(stage, TickPhase::Physics, frame);
                if (!ran && outcome) {
                    outcome = Move(ran);
                }
            }
        } else {
            // PrePhysics 시작 엔진 단계: Navigation crowd 계산(15.4절 ERD121 — UE UCrowdManager가
            // PrePhysics Actor Tick 앞에 도는 것). 시작 처리 뒤라 이번 프레임에 시작한 Actor도
            // 든다.
            if (phase == TickPhase::PrePhysics) {
                auto crowd = RunEngineStage(EngineStage::CrowdUpdate, phase, frame);
                if (!crowd && outcome) {
                    outcome = Move(crowd);
                }
            }

            // PostPhysics 시작 엔진 단계: 물리 이벤트 batch → 스크립트 재개(15.4절 ERD102).
            if (phase == TickPhase::PostPhysics) {
                auto resumed = RunEngineStage(EngineStage::ScriptResume, phase, frame);
                if (!resumed && outcome) {
                    outcome = Move(resumed);
                }
            }

            // LateUpdate 시작 엔진 단계: 타이머 → tickable Subsystem → 카메라(UE LevelTick 순서).
            // pause 중 카메라는 갱신하지 않는다(UE ShouldPerformFullTickWhenPaused 기본 거짓).
            if (phase == TickPhase::LateUpdate) {
                for (EngineStage stage : {EngineStage::Timers, EngineStage::TickableSubsystems,
                                          EngineStage::CameraUpdate}) {
                    if (stage == EngineStage::CameraUpdate && frame.paused) {
                        continue;
                    }

                    // Timers 자리는 World의 LifeSpan 만료를, TickableSubsystems 자리는 tickable
                    // Subsystem을 먼저 처리하고 그다음 등록된 콜백을 부른다(16.5·17.5절).
                    if (stage == EngineStage::Timers) {
                        ExpireLifeSpans();
                    }

                    if (stage == EngineStage::TickableSubsystems) {
                        RunTickableSubsystems(frame);
                    }

                    auto ran = RunEngineStage(stage, TickPhase::LateUpdate, frame);
                    if (!ran && outcome) {
                        outcome = Move(ran);
                    }
                }
            }

            {
                ChangeWindow window(*this);
                RetrySkippedTickEdges();
                auto ran = ticks_.RunPhase(phase, frame, *this);
                if (!ran && outcome) {
                    outcome = Move(ran);
                }
            }
        }

        // Subsystem 단계 끝(12.14.3절): 그 단계의 tick(Physics는 단계 끝 엔진 단계) 뒤다.
        RunPhaseSubsystems(phase, frame, false);
        phaseNanoseconds_[phaseIndex] += platform::MonotonicNanoseconds() - phaseStart;
    }

    // PreRender 끝: 다시 만들 시스템 상태(UE SendAllEndOfFrameUpdates 자리) → 파괴 정리 → 우회 파괴
    // 복구와 그 정리 → Subsystem 프레임 끝(OnFrameEnd) → 스크립트 프레임 끝 → GC 조각(7.4·15.4절
    // ERD102). 두 정리는 프레임 예산
    // MaxFrameDestroyRounds를 나눠 쓰고, 남은 항목은 다음 프레임으로 넘긴다. 우회 파괴 복구는 매
    // 프레임 한다(cycle 시작 전에만 보면 다른 World 파괴가 없을 때 GC가 돌지 않아 영영 정리하지
    // 않는다). 복구 자체는 예산과 무관하게 대상을 큐에 넣는다.
    // 넘긴 지연 변경의 고정 지점이다(7.4절 ERD104 — 스크립트 진입이 다시 없어도 남지 않는다).
    ApplyDeferredChangesAtBoundary();
    // 한도를 넘어 남은 요청도 마찬가지다(ERD221).
    RunAfterScriptCalls();
    FlushSystemStateUpdates();
    uint32 rounds = MaxFrameDestroyRounds;
    bool emptied = FlushDestroys(rounds);
    if (RepairBypassedObjects()) {
        emptied = FlushDestroys(rounds);
    }

    NoteCarriedDestroys(emptied);
    // Subsystem 프레임 끝(15.4절 — UE OnWorldPostActorTick·FinishAsyncTrace 자리): 그 프레임에
    // 파괴된 body가 장면 질의에 맞지 않도록 파괴 정리 뒤다.
    RunFrameEndSubsystems(frame);
    // 그 프레임의 수명 hook은 여기까지다. 이 자리에서 요청한 파괴는 다음 프레임 정리 몫이다.
    frameEndHookDepth_ = hookDepth_;
    auto ended = RunEngineStage(EngineStage::ScriptFrameEnd, TickPhase::PreRender, frame);
    frameEndHookDepth_ = NoEngineStageDepth;
    if (!ended && outcome) {
        outcome = Move(ended);
    }

    // 레벨 편입 자리(15.4절 ERD169 — UE가 World Tick 뒤 UpdateLevelStreaming으로 편입하는 자리):
    // 그 프레임의 수명 hook·파괴 정리 뒤라 이 콜백 안에서만 AdoptLevel을 받는다. 편입한 Actor의
    // 시작은 다음 프레임 시작 처리다.
    levelStreamingHookDepth_ = hookDepth_;
    auto streamed = RunEngineStage(EngineStage::LevelStreaming, TickPhase::PreRender, frame);
    levelStreamingHookDepth_ = NoEngineStageDepth;
    if (!streamed && outcome) {
        outcome = Move(streamed);
    }

    // 네트워크 송신(44.2절 ERD171): 이 프레임에 편입한 레벨의 객체도 보낸다.
    auto sent = RunEngineStage(EngineStage::NetSend, TickPhase::PreRender, frame);
    if (!sent && outcome) {
        outcome = Move(sent);
    }

    StepGarbageCollection();
    framePhysicsDone_ = false;
    inTick_ = false;
    tickNanoseconds_ = platform::MonotonicNanoseconds() - start;
    return outcome;
}

void World::FlushDeferredKinematicUpdates() noexcept {
    PhysicsScene* scene = GetPhysicsScene();
    if (scene == nullptr) {
        return;
    }

    // 꺼낸 span은 다음 Take까지 그대로다(반영 hook이 한 새 표시는 다음 반영 몫).
    for (const DeferredKinematicUpdate& update : scene->TakeDeferredKinematicUpdates()) {
        // 반영 hook은 장면을 떼면 안 된다 — 떼었으면 남은 표시를 버리고 크게 알린다.
        if (GetPhysicsScene() != scene) {
            Log::Error(LogWorld,
                       "A deferred kinematic update detached the physics scene; the remaining "
                       "deferred kinematic updates were dropped");
            return;
        }

        // 사라진 컴포넌트는 건너뛴다(UE weak 포인터).
        (void)With<PrimitiveComponent>(
            update.component, [&](PrimitiveComponent& primitive) noexcept {
                primitive.OnDeferredKinematicUpdate(update.teleport, update.needsSkinning);
            });
    }
}

} // namespace rocks

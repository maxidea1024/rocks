#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks {

// --- 활성 ---

void World::EnableActor(ObjectHandle actor, bool enabled, bool spawning) noexcept {
    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr || record->transitioning || record->enabledApplied == enabled ||
        !record->awake) {
        return;
    }

    ActivationScope activation(*this);
    // 전환 중에는 hook이 활성 상태를 다시 바꿔도 중간 상태를 노출하지 않는다(끝난 뒤 맞춘다).
    record->transitioning = true;
    if (enabled) {
        record->enabledApplied = true;
        // 꺼진 채 시작을 기다리던 Actor는 다시 시작 큐에 넣는다(ProcessStarts가 뺐다 — 용량은
        // Spawn에서 Actor마다 확보했다).
        if (record->startDeferred && record->state == ActorState::Initialized) {
            record->startDeferred = false;
            auto queued = pendingStart_.TryPushBack(actor);
            (void)queued;
        }

        auto tickEnabled =
            With<Actor>(actor, [](Actor& value) noexcept { return value.tickEnabled_; });
        SetTicksEnabled(record->ticks, TicksActive(*record, tickEnabled && tickEnabled.Value()));
        const RuntimeExternalInstanceOps* ops = nullptr;
        auto called = With<Actor>(actor, [&](Actor& value) noexcept {
            value.OnEnable();
            ops = ExternalLifecycleOf(value, ExternalLifecycleHook::Enable);
        });
        (void)called;
        // 외부 통로 Enable은 C++ 뒤, 그때도 활성이고 통로 Awake가 끝났고 파괴 대기가 아닐 때만이다
        // (EI3b1a 짝 — C++ OnEnable이 자기 Actor를 즉시 파괴했으면 부르지 않는다, ScriptRuntime
        // 12장 15절 b2-D7).
        record = FindActorRecord(actor);
        if (record != nullptr && record->externalAwake && record->enabledApplied &&
            !record->externalEnabled && record->state != ActorState::PendingDestroy) {
            ExternalLifecycleOutcome outcome = ExternalLifecycleOutcome::Done;
            bool failed = false;
            if (ops != nullptr) {
                ExternalLifecycleCall call = ExternalCall(ExternalLifecycleHook::Enable);
                call.spawning = spawning;
                outcome = RunExternalLifecycle(actor, *ops, call, &failed);
            }

            record = FindActorRecord(actor);
            if (record != nullptr) {
                if (outcome == ExternalLifecycleOutcome::Faulted) {
                    // 생성 중 Enable fault: ActivateActor가 Spawn 실패로 정리한다(Component는
                    // 켜지 않는다).
                    record->spawnFaulted = true;
                    record->transitioning = false;
                    return;
                }

                // 통로가 오류를 돌려줬으면 Enable이 전달되지 않았다 — 짝 없는 Disable이 없게
                // 표지를 세우지 않는다(ScriptRuntime 11장 14절 EI3b1b).
                record->externalEnabled = record->enabledApplied && !failed;
            }
        }

        for (usize index = 0;; ++index) {
            const ComponentSlot slot = ComponentSlotAt(actor, index);
            if (index >= slot.count) {
                break;
            }

            const ObjectHandle component = slot.component;
            if (component.IsNull()) {
                continue;
            }

            auto wants = With<Component>(component, [](Component& value) noexcept {
                return value.awake_ && value.enabled_ &&
                       value.state_ != ComponentState::PendingDestroy;
            });
            // spawn 묶음이면 Component의 spawning Enable fault도 Spawn 실패다(SL 5.1절 SD43). 레벨
            // 배치 객체는 그 Component만 제거된다(EnableComponent).
            if (wants && wants.Value() && !EnableComponent(component, true, spawning)) {
                record = FindActorRecord(actor);
                if (record != nullptr && InSpawnBundle(*record)) {
                    record->spawnFaulted = true;
                    record->transitioning = false;
                    return;
                }
            }
        }
    } else {
        // 비활성화는 Component(역순) -> Actor 순이다.
        for (usize index = ComponentCountOf(actor); index > 0; --index) {
            const ObjectHandle component = ComponentAt(actor, index - 1);
            if (!component.IsNull()) {
                EnableComponent(component, false);
            }
        }

        record = FindActorRecord(actor);
        bool externalDisable = false;
        if (record != nullptr) {
            record->enabledApplied = false;
            SetTicksEnabled(record->ticks, false);
            externalDisable = record->externalEnabled;
            record->externalEnabled = false;
        }

        // 외부 통로 Disable은 C++ 앞, 통로 Enable이 전달된 경우만이다(EI3b1a 짝).
        if (externalDisable) {
            const RuntimeExternalInstanceOps* ops = nullptr;
            auto read = With<Actor>(actor, [&](Actor& value) noexcept {
                ops = ExternalLifecycleOf(value, ExternalLifecycleHook::Disable);
            });
            if (read && ops != nullptr) {
                ExternalLifecycleCall call = ExternalCall(ExternalLifecycleHook::Disable);
                (void)RunExternalLifecycle(actor, *ops, call);
            }
        }

        auto called = With<Actor>(actor, [](Actor& value) noexcept { value.OnDisable(); });
        (void)called;
    }

    record = FindActorRecord(actor);
    if (record != nullptr) {
        record->transitioning = false;
    }
}

bool World::EnableComponent(ObjectHandle component, bool enabled, bool spawning) noexcept {
    ActivationScope activation(*this);
    // 기록을 먼저 바꾸고 hook을 부른다(hook이 다시 활성 상태를 바꿔도 같은 hook이 중복되지 않는다).
    // 끌 때는 외부 통로 Enable이 전달된 경우에만 통로 Disable을 C++ 앞에 부른다(EI3b1a 짝).
    const RuntimeExternalInstanceOps* disableOps = nullptr;
    auto changed = With<Component>(component, [&](Component& value) noexcept {
        if (value.enabledApplied_ == enabled || !value.awake_) {
            return false;
        }

        value.enabledApplied_ = enabled;
        SetTicksEnabled(value.ticks_, TicksActive(value));
        SyncTickFunctionsEnabled(component, value.enabledApplied_ && !value.externalStartHeld_);
        if (!enabled && value.externalEnabled_) {
            value.externalEnabled_ = false;
            disableOps = ExternalLifecycleOf(value, ExternalLifecycleHook::Disable);
        }

        return true;
    });
    if (!changed || !changed.Value()) {
        return true;
    }

    if (disableOps != nullptr) {
        ExternalLifecycleCall call = ExternalCall(ExternalLifecycleHook::Disable);
        (void)RunExternalLifecycle(component, *disableOps, call);
    }

    auto called = With<Component>(component, [enabled](Component& value) noexcept {
        if (enabled) {
            value.OnEnable();
        } else {
            value.OnDisable();
        }
    });
    (void)called;

    // 켤 때 외부 통로 Enable은 C++ 뒤, 그때도 활성이고 통로 Awake가 끝났고 파괴 대기(자기·소유
    // Actor)가 아닐 때만이다(b2-D7).
    if (enabled && !IsPendingDestroy(component)) {
        const RuntimeExternalInstanceOps* enableOps = nullptr;
        auto eligible = With<Component>(component, [&](Component& value) noexcept {
            if (!value.externalAwake_ || !value.enabledApplied_ || value.externalEnabled_ ||
                value.state_ == ComponentState::PendingDestroy) {
                return false;
            }

            enableOps = ExternalLifecycleOf(value, ExternalLifecycleHook::Enable);
            return true;
        });
        if (eligible && eligible.Value()) {
            ExternalLifecycleOutcome outcome = ExternalLifecycleOutcome::Done;
            bool failed = false;
            if (enableOps != nullptr) {
                ExternalLifecycleCall call = ExternalCall(ExternalLifecycleHook::Enable);
                call.spawning = spawning;
                outcome = RunExternalLifecycle(component, *enableOps, call, &failed);
            }

            if (outcome == ExternalLifecycleOutcome::Faulted) {
                // 생성 중 Enable fault: 그 Component를 제거한다(C++ OnAwake 실패 규칙 — 통로
                // Enable이 끝나지 않았으므로 Disable은 없다).
                auto destroyed = MarkComponentDestroy(component);
                (void)destroyed;
                return false;
            }

            auto marked = With<Component>(component, [failed](Component& value) noexcept {
                value.externalEnabled_ = value.enabledApplied_ && !failed;
            });
            (void)marked;
        }
    }

    // 비활성이라 시작을 미뤘던 Component는 소유 Actor가 Playing이면 다음 프레임 시작에 시작한다.
    if (enabled) {
        auto owner = With<Component>(component, [](Component& value) noexcept {
            return value.state_ == ComponentState::Initialized ? value.owner_ : ObjectHandle{};
        });
        const ActorRecord* record = owner ? FindActorRecord(owner.Value()) : nullptr;
        if (record != nullptr && record->state == ActorState::Playing) {
            QueueComponentStart(component);
        }
    }

    return true;
}

// Actor::enabled_가 원하는 값이다(인자는 호출자가 막 쓴 그 값 — 지연 적용도 적용 때 값을 읽는다).
Result<void> World::SetActorEnabled(ObjectHandle actor, bool enabled) noexcept {
    (void)enabled;
    const ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    // 적용할 hook이 없는 상태(Spawning 등)는 값만 바뀐다 — 큐에도 넣지 않는다.
    if (record->state != ActorState::Initialized && record->state != ActorState::Playing) {
        return Result<void>::Success();
    }

    // 스크립트 진입 안(또는 적용 중)이면 스크립트 단계 끝에 적용한다(7.4절 ERD104).
    if (DefersChanges()) {
        return DeferChange(actor, DeferredChangeKind::Enable, true);
    }

    return ApplyActorEnabled(actor);
}

Result<void> World::ApplyActorEnabled(ObjectHandle actor) noexcept {
    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (record->state != ActorState::Initialized && record->state != ActorState::Playing) {
        return Result<void>::Success();
    }

    ObjectAccessScope scope(Access());
    HookScope hooks(*this);
    ActivationScope activation(*this);
    // Actor::enabled_가 원하는 상태다. 전환 hook이 다시 바꾸면 끝난 뒤 최종 값에 맞춘다(반복 상한).
    // 그 바꿈이 지연 큐에 있으면(스크립트 진입·적용 중 요청) 큐 차례에 맡긴다 — 적용 중 요청은 다음
    // round다(b2a).
    for (uint32 attempt = 0; attempt < 4; ++attempt) {
        record = FindActorRecord(actor);
        if (record == nullptr || record->transitioning ||
            (attempt != 0 &&
             (record->changeQueued & ChangeQueuedBit(DeferredChangeKind::Enable)) != 0)) {
            break;
        }

        auto wanted = With<Actor>(actor, [](Actor& value) noexcept { return value.enabled_; });
        if (!wanted || wanted.Value() == record->enabledApplied) {
            break;
        }

        EnableActor(actor, wanted.Value());
    }

    return Result<void>::Success();
}

// Component::enabled_가 원하는 값이다(SetActorEnabled와 같다).
Result<void> World::SetComponentEnabled(ObjectHandle component, bool enabled) noexcept {
    (void)enabled;
    if (!DefersChanges()) {
        return ApplyComponentEnabled(component);
    }

    // 적용할 hook이 없는 상태(파괴 대기·Awake 전·소유 레코드 없음)는 큐에 넣지 않는다.
    ObjectAccessScope scope(Access());
    auto owner = With<Component>(component, [](Component& value) noexcept {
        return value.state_ == ComponentState::PendingDestroy || !value.awake_ ? ObjectHandle{}
                                                                               : value.owner_;
    });
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    if (FindActorRecord(owner.Value()) == nullptr) {
        return Result<void>::Success();
    }

    return DeferChange(component, DeferredChangeKind::Enable, false);
}

// Actor와 달리 최종 값 맞추기 반복이 없다: EnableComponent가 기록을 먼저 바꾸고 자기
// ActivationScope를 가지므로 hook이 낸 다음 전환은 큐 차례(전환이 끝난 뒤)에 적용된다(의도한 비대칭
// — b2d).
Result<void> World::ApplyComponentEnabled(ObjectHandle component) noexcept {
    ObjectAccessScope scope(Access());
    bool enabled = false;
    auto owner = With<Component>(component, [&enabled](Component& value) noexcept {
        enabled = value.enabled_;
        return value.state_ == ComponentState::PendingDestroy || !value.awake_ ? ObjectHandle{}
                                                                               : value.owner_;
    });
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    const ActorRecord* record = FindActorRecord(owner.Value());
    if (record == nullptr) {
        return Result<void>::Success();
    }

    // 소유 Actor가 비활성(또는 전환 중)이면 Component 자체 플래그만 바뀌고 Actor 활성화 때
    // 반영된다.
    if (!enabled || (record->enabledApplied && !record->transitioning)) {
        HookScope hooks(*this);
        EnableComponent(component, enabled);
    }

    return Result<void>::Success();
}

Result<void> World::SetActorTickEnabled(ObjectHandle actor, bool enabled) noexcept {
    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    // Start 보류 중이면 켜지 않는다(EI3b1a — CompleteExternalStart가 켠다).
    SetTicksEnabled(record->ticks, TicksActive(*record, enabled));
    return Result<void>::Success();
}

// 호출자(Component::SetTickEnabled)가 tickEnabled_를 먼저 저장한다 — TicksActive가 그 값을 읽는다.
Result<void> World::SetComponentTickEnabled(ObjectHandle component, bool enabled) noexcept {
    return With<Component>(component, [this, enabled](Component& value) noexcept {
        // Start 보류 중이면 켜지 않는다(EI3b1a — CompleteExternalStart가 켠다).
        SetTicksEnabled(value.ticks_, enabled && TicksActive(value));
    });
}

} // namespace rocks

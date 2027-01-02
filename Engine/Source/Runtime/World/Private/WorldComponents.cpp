#include <Object/ConstructionContext.h>
#include <Object/ObjectSlotHold.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/ScriptCreationScope.h>
#include <World/World.h>
#include <World/WorldLog.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Core/Text/NameComponent.h>
#include <Core/Text/String.h>

namespace rocks {

namespace {

// Component 이름 번호(uint64 십진)의 최대 자릿수다.
constexpr usize MaxComponentNameDigits = 20;

// 타입 규칙 검사(23.2절)에 쓰는 Component 하나의 값이다.
struct RuleCandidate {
    TypeLease type;
    ComponentTypeRules rules;
    bool editorOnly = false;
    // 파괴를 요청했다(스크립트 진입 안에서 미뤄진 것 포함). 없는 것으로 본다.
    bool leaving = false;
};

bool HasTypeRules(const ComponentTypeRules& rules) noexcept {
    return rules.unique || !rules.required.IsEmpty() || !rules.excluded.IsEmpty();
}

Result<RuleCandidate> ReadRuleCandidate(World& world, ObjectHandle component) noexcept {
    const bool leaving = world.IsDestroyRequested(component);
    return world.With<Component>(component, [leaving](Component& value) noexcept {
        RuleCandidate candidate;
        candidate.type = value.GetType();
        candidate.rules = value.TypeRules();
        candidate.editorOnly = HasFlag(candidate.type.Schema().flags, TypeFlags::EditorOnly);
        candidate.leaving = leaving;
        return candidate;
    });
}

// added의 required 수가 상한 안인지다(missing 배열 크기).
Result<void> CheckRequiredCount(const RuleCandidate& added) noexcept {
    return added.rules.required.Size() > MaxRequiredComponentTypes
               ? Result<void>::Failure(ErrorCode::InvalidArgument)
               : Result<void>::Success();
}

// added를 같은 Actor의 existing과 대조한다(양쪽 규칙). unique는 같은 타입과 그 파생을 한 묶음으로
// 본다(Unity DisallowMultipleComponent — 새 타입이 unique면 기존이 그 타입(파생)인지, 기존이
// unique면 새 것이 기존 타입(파생)인지 — 기반 타입과는 겹치지 않는다): AlreadyExists. 어느 쪽
// excluded든 걸리면 InvalidArgument. existing이 채우는 added.required 칸은 missing에서 지운다.
Result<void> CheckRulePair(const RuleCandidate& added, const RuleCandidate& existing,
                           bool* missing) noexcept {
    const ComponentTypeRules& rules = added.rules;
    if (rules.unique || existing.rules.unique) {
        const bool newCovers = rules.unique && existing.type.IsA(added.type.Id());
        const bool existingCovers = existing.rules.unique && added.type.IsA(existing.type.Id());
        if (newCovers || existingCovers) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    for (usize index = 0; index < rules.required.Size(); ++index) {
        if (existing.type.IsA(rules.required[index])) {
            missing[index] = false;
        }
    }

    for (const TypeId& forbidden : rules.excluded) {
        if (existing.type.IsA(forbidden)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (const TypeId& forbidden : existing.rules.excluded) {
        if (added.type.IsA(forbidden)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

// names에 name이 있는지다(ASCII 대소문자 무시).
bool ContainsName(Span<const String> names, StringView name) noexcept {
    for (const String& other : names) {
        if (EqualsIgnoringAsciiCase(other.View(), name)) {
            return true;
        }
    }

    return false;
}

// required 칸이 하나라도 남았으면 DependencyFailed다.
Result<void> CheckMissing(const bool* missing, usize count) noexcept {
    for (usize index = 0; index < count; ++index) {
        if (missing[index]) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }
    }

    return Result<void>::Success();
}

} // namespace

// --- Component ---

Result<ObjectHandle> World::AddComponent(ObjectHandle actor, TypeId type) noexcept {
    return AddComponentAt(actor, type, AppendComponentPosition, true, {}, nullptr);
}

Result<ObjectHandle> World::AddComponent(ObjectHandle actor, TypeId type,
                                         const ComponentCreateOptions& options) noexcept {
    return AddComponentAt(actor, type, AppendComponentPosition, true, options, nullptr);
}

Result<ObjectHandle> World::AddComponentDeferred(ObjectHandle actor, TypeId type) noexcept {
    return AddComponentAt(actor, type, AppendComponentPosition, false, {}, nullptr);
}

Result<void> World::HoldComponentStart(ObjectHandle component) noexcept {
    ComponentRecord* record = FindComponentRecord(component);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (IsPendingDestroy(component)) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    auto waiting = With<Component>(component, [](Component& value) noexcept {
        return value.state_ == ComponentState::Constructed && !value.registered_;
    });
    if (!waiting || !waiting.Value()) {
        return Result<void>::Failure(waiting ? ErrorCode::InvalidArgument : waiting.Error());
    }

    record->startHeld = true;
    return Result<void>::Success();
}

bool World::IsComponentStartHeld(ObjectHandle component) const noexcept {
    const ComponentRecord* record = FindComponentRecord(component);
    return record != nullptr && record->startHeld;
}

Result<void> World::FinishAddingComponent(ObjectHandle component) noexcept {
    // AddComponent와 같은 막기다(종료 중·소유 Actor 파괴 대기).
    if (!CanMutate()) {
        return Result<void>::Failure(state_ == WorldState::Created ? ErrorCode::InvalidArgument
                                                                   : ErrorCode::ShuttingDown);
    }

    ComponentRecord* entry = FindComponentRecord(component);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    const ObjectHandle actor = entry->actor;
    const ActorRecord* owner = FindActorRecord(actor);
    if (owner == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (owner->state == ActorState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    // 편집 World는 등록만 하고 상태를 Constructed로 두므로 등록 여부로도 끝냈는지 본다.
    ObjectAccessScope scope(Access());
    auto pending = With<Component>(component, [](Component& value) noexcept {
        return value.state_ == ComponentState::Constructed && !value.registered_;
    });
    if (!pending) {
        return Result<void>::Failure(pending.Error());
    }

    if (!pending.Value()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    entry->startHeld = false;
    // 소유 Actor가 아직 깨지 않았으면 그 FinishSpawning이 OnAwake 뒤에 진행한다(AddComponent와
    // 같다).
    if (!(owner->awake || owner->registeredOnly)) {
        return Result<void>::Success();
    }

    const ScriptCreationScope creation(*this);
    if (creation.Refusal() != ErrorCode::None) {
        // 진행 실패와 같이 Component를 정리 대기로 둔다.
        (void)DestroyComponent(component);
        return Result<void>::Failure(creation.Refusal());
    }

    HookScope hooks(*this);
    return AdvanceComponent(actor, component);
}

Result<ObjectHandle>
World::AddComponentAt(ObjectHandle actor, TypeId type, usize position, bool advance,
                      const ComponentCreateOptions& options,
                      const ComponentRegenerationRecord* regeneration) noexcept {
    if (!CanMutate()) {
        return Result<ObjectHandle>::Failure(
            state_ == WorldState::Created ? ErrorCode::InvalidArgument : ErrorCode::ShuttingDown);
    }

    if (auto allowed = CheckEditorButtonChange("Adding a component"); !allowed) {
        return Result<ObjectHandle>::Failure(allowed.Error());
    }

    // 스크립트 안에서 부른 생성이면 새 객체의 생성 hook이 그 조각 안에서 돈다(17.11절).
    const ScriptCreationScope creation(*this);
    if (creation.Refusal() != ErrorCode::None) {
        return Result<ObjectHandle>::Failure(creation.Refusal());
    }

    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::StaleHandle);
    }

    if (record->state == ActorState::PendingDestroy) {
        return Result<ObjectHandle>::Failure(ErrorCode::Destroyed);
    }

    // 레벨 스크립트에는 충돌체가 없다(LD18 — Docs/Design/LevelScript 11.4절, 재생성 포함).
    if (auto allowed = CheckLevelScriptComponentType(actor, type); !allowed) {
        return Result<ObjectHandle>::Failure(allowed.Error());
    }

    // Component 하나는 각 큐에 많아야 한 번 들어간다. Actor 레코드의 Component 목록도 먼저 늘린다.
    if (!destroyComponents_.TryEnsureCapacity(componentCount_ + 1) ||
        !pendingComponentStart_.TryEnsureCapacity(componentCount_ + 1) ||
        !record->components.TryEnsureCapacity(record->components.Size() + 1) ||
        !ReserveDeferredChanges(1)) {
        return Result<ObjectHandle>::Failure(ErrorCode::OutOfMemory);
    }

    ObjectAccessScope scope(Access());
    // Outer는 소유 Actor이고 이름은 `<타입 도구 이름>_<n>`이다(Docs/Design/Prefab 10.7절 — 생성
    // 실패가 트랜잭션을 고정하므로 빈 이름을 먼저 고른다).
    // 재생성은 옛 이름을 잇는다(비어 있을 때 — 32.75절 c6a-D5).
    StringView chosen;
    if (regeneration != nullptr && !regeneration->name.IsEmpty()) {
        auto taken = objects_.IsNameTaken(Access(), actor, regeneration->name.View());
        if (!taken) {
            return Result<ObjectHandle>::Failure(taken.Error());
        }

        // 선언 subobject·prefab 노드의 이름은 정체다(선언 칸·override 경로 키) — 새 이름이면 다른
        // 객체가 되므로 만들지 않는다(32.77절 c6a3-D5).
        const bool nameIsIdentity = regeneration->origin == ObjectOrigin::ClassSubobject ||
                                    regeneration->origin == ObjectOrigin::PrefabNode;
        if (!taken.Value()) {
            chosen = regeneration->name.View();
        } else if (nameIsIdentity) {
            LogContextScope context("World", Name());
            Log::Error(LogWorld,
                       "Regenerated component #{Component} could not keep its name '{Name}' on "
                       "Actor #{Actor}; another object has it and the name is its identity, so it "
                       "is not made again",
                       regeneration->component.slot, regeneration->name.View(), actor.slot);
            return Result<ObjectHandle>::Failure(ErrorCode::AlreadyExists);
        } else {
            LogContextScope context("World", Name());
            Log::Warning(LogWorld,
                         "Regenerated component #{Component} could not keep its name '{Name}' on "
                         "Actor #{Actor}; another object has it, so it gets a new name",
                         regeneration->component.slot, regeneration->name.View(), actor.slot);
        }
    } else if (regeneration == nullptr && !options.name.IsEmpty()) {
        // 부른 쪽이 정한 이름은 정체라 다른 이름으로 바꾸지 않는다.
        auto taken = objects_.IsNameTaken(Access(), actor, options.name);
        if (!taken) {
            return Result<ObjectHandle>::Failure(taken.Error());
        }

        if (taken.Value()) {
            return Result<ObjectHandle>::Failure(ErrorCode::AlreadyExists);
        }

        chosen = options.name;
    }

    char name[MaxNameComponentBytes];
    if (chosen.IsEmpty()) {
        auto named = ComposeComponentName(actor, type, Span<char>(name, MaxNameComponentBytes));
        if (!named) {
            return Result<ObjectHandle>::Failure(named.Error());
        }

        chosen = StringView(name, named.Value());
    }

    // Actor가 Level 클러스터 소속이면 Component도 같은 클러스터에 가입한다(13.3절 — Actor가 소속이
    // 아니면 Component의 소유 간선이 클러스터 밖이라 넣지 않는다).
    Result<RootRef<Object>> created = Result<RootRef<Object>>::Failure(ErrorCode::InvalidArgument);
    {
        ConstructionContext transaction(objects_, Access(), CreationKey());
        // 게임 실행 중 생성은 Runtime 출처다(Docs/Design/Prefab 14.4절). 재생성은 옛 출처를 잇는다
        // (선언 subobject면 ClassSubobject — 되쓰기가 새 component를 그 선언 칸에 넣는다, 32.76절
        // c6a2-D6).
        if (regeneration != nullptr) {
            if (auto set = transaction.SetRegenerationOrigin(regeneration->origin); !set) {
                return Result<ObjectHandle>::Failure(set.Error());
            }
        } else if (CreatesRuntimeObjects()) {
            if (auto set = transaction.SetCreationOrigin(ObjectOrigin::Runtime); !set) {
                return Result<ObjectHandle>::Failure(set.Error());
            }
        }

        auto pending = transaction.Create<Component>(type, actor, chosen);
        if (!pending) {
            return Result<ObjectHandle>::Failure(pending.Error());
        }

        if (record->clustered) {
            auto joined = transaction.JoinCluster(pending.Value(), record->level);
            if (!joined) {
                return Result<ObjectHandle>::Failure(joined.Error());
            }
        }

        if (regeneration == nullptr && options.prepare != nullptr) {
            if (auto prepared = options.prepare(transaction, pending.Value(), options.user);
                !prepared) {
                return Result<ObjectHandle>::Failure(prepared.Error());
            }
        }

        created = transaction.Commit();
        if (!created) {
            return Result<ObjectHandle>::Failure(created.Error());
        }
    }

    const ObjectHandle handle = created.Value().Handle();
    auto rollback = [&](ErrorCode error) noexcept {
        RequestDestroyOwned(handle);
        created.Value().Reset();
        return Result<ObjectHandle>::Failure(error);
    };

    // 클래스 Tick 기본값(EI3b1d)은 공개 직후, 호출자와 hook 앞에 쓴다.
    auto defaulted = With<Component>(handle, [this, handle](Component& component) noexcept {
        ApplyExternalTickDefaults(component, handle, component.tickSettings_);
    });
    if (!defaulted) {
        return rollback(defaulted.Error());
    }

    // 타입 규칙·EditorOnly(23.2절) — 등록 전이라 hook을 하나도 부르지 않는다.
    if (auto allowed = CheckComponentRules(actor, handle); !allowed) {
        return rollback(allowed.Error());
    }

    if (auto recorded = RecordComponent(actor, handle); !recorded) {
        return rollback(recorded.Error());
    }

    // 레코드 목록과 Actor 배열은 같은 순서다(Actor 배열엔 로드된 null 원소가 더 있을 수 있다).
    // RecordComponent가 끝에 넣은 것을 자리로 옮기고(용량 안의 이동이라 실패하지 않는다) Actor
    // 배열에는 그 뒤 레코드 원소 바로 앞에 넣는다.
    record = FindActorRecord(actor);
    const usize last = record->components.Size() - 1;
    const usize at = position < last ? position : last;
    ObjectHandle next;
    if (at != last) {
        (void)record->components.TryRemoveAt(last);
        (void)record->components.TryInsert(handle, at);
        next = record->components[at + 1];
    }

    // Actor의 강한 간선으로 소유를 넘긴다. 이후 임시 루트를 놓아도 Actor가 살아 있는 동안 보존된다.
    auto owned = With<Actor>(actor, [&](Actor& owner) noexcept {
        if (next.IsNull()) {
            return objects_.AddReference(Access(), actor, owner.components_, handle);
        }

        const Span<const ObjectHandle> listed = owner.Components();
        usize index = 0;
        while (index < listed.Size() && listed[index] != next) {
            ++index;
        }

        return objects_.InsertReferenceAt(Access(), actor, owner.components_, index, handle);
    });
    if (!owned) {
        ForgetRecordedComponent(actor, handle);
        return rollback(owned.Error());
    }

    created.Value().Reset();

    // Actor가 이미 깨어 있으면(OnAwake 이후) 지금 Actor 단계까지 진행한다. 아직 Constructed이거나
    // OnAwake 실행 중이면 FinishSpawning이 OnAwake 뒤에 진행한다.
    record = FindActorRecord(actor);
    if (advance && record != nullptr && (record->awake || record->registeredOnly)) {
        HookScope hooks(*this);
        auto advanced = AdvanceComponent(actor, handle);
        if (!advanced) {
            return Result<ObjectHandle>::Failure(advanced.Error());
        }
    }

    return Result<ObjectHandle>::Success(handle);
}

Result<void> World::AdvanceComponent(ObjectHandle actor, ObjectHandle component,
                                     bool* externalFault) noexcept {
    // 1) 엔진 등록.
    auto needsRegister = With<Component>(component, [](Component& value) noexcept {
        return !value.registered_ && value.state_ == ComponentState::Constructed;
    });
    if (!needsRegister) {
        return Result<void>::Failure(needsRegister.Error());
    }

    if (needsRegister.Value()) {
        if (auto registered = RegisterComponentNow(component); !registered) {
            FailComponent(component);
            return registered;
        }
    }

    // 편집 World 모드는 등록까지만 한다(LevelPackage 6.6절 LP-W9 — 게임 hook 없음). Tick 설정
    // 검증은 hook이 아니라 데이터 검증이라 같이 한다(게임 편입에서 떨어질 값을 편집기가 받아
    // 저장하지 않게).
    if (!RunsGameplayHooks()) {
        auto valid = With<Component>(component, [](Component& value) noexcept {
            return value.state_ == ComponentState::PendingDestroy ||
                   IsValidTickSettings(value.tickSettings_);
        });
        if (!valid) {
            return Result<void>::Failure(valid.Error());
        }

        if (!valid.Value()) {
            FailComponent(component);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 새 Component의 생성 초기화(통로 Construct — ScriptRuntime 35장 32.110절 f3c-D2). Spawn
        // 묶음에서 이미 등록된 Component는 ConstructExternalActor가 Actor 뒤에 한다.
        if (!ConstructExternalComponent(component)) {
            if (externalFault != nullptr) {
                *externalFault = true;
            }

            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        return Result<void>::Success();
    }

    // 2) OnAwake와 Tick 설정 검증.
    auto needsAwake = With<Component>(component, [](Component& value) noexcept {
        return value.registered_ && !value.awake_ && value.state_ == ComponentState::Constructed;
    });
    if (!needsAwake || !needsAwake.Value()) {
        return Result<void>::Success();
    }

    // 외부 수명 통로 hook 비트를 C++ OnAwake 앞에 담는다(Actor와 같다 — EI3b1a).
    auto awoke = With<Component>(component, [](Component& value) noexcept {
        value.externalHooks_ = ExternalHooksOf(value);
        return value.OnAwake();
    });
    if (!awoke) {
        FailComponent(component);
        return awoke;
    }

    auto initialized = With<Component>(component, [](Component& value) noexcept {
        value.awake_ = true;
        if (value.state_ == ComponentState::PendingDestroy) {
            return Result<bool>::Success(false);
        }

        if (!IsValidTickSettings(value.tickSettings_)) {
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        value.state_ = ComponentState::Initialized;
        return Result<bool>::Success(value.enabled_);
    });
    if (!initialized) {
        FailComponent(component);
        return Result<void>::Failure(initialized.Error());
    }

    // 외부 instance 수명 통로 Awake(C++ OnAwake 뒤 — ScriptRuntime 11장 14절 EI3b1a). Faulted면
    // C++ OnAwake 실패와 같이 그 Component를 제거한다(C++ OnAwake는 끝났으므로 C++ OnDestroy만
    // 받는다).
    const RuntimeExternalInstanceOps* awakeOps = nullptr;
    bool fresh = true;
    auto hooks = With<Component>(component, [&](Component& value) noexcept {
        awakeOps = ExternalLifecycleOf(value, ExternalLifecycleHook::Awake);
        fresh = !value.externalDecoded_;
        return value.externalHooks_ != 0 && value.state_ != ComponentState::PendingDestroy;
    });
    if (hooks && hooks.Value()) {
        ExternalLifecycleOutcome outcome = ExternalLifecycleOutcome::Done;
        if (awakeOps != nullptr) {
            ExternalLifecycleCall call = ExternalCall(ExternalLifecycleHook::Awake);
            call.fresh = fresh;
            call.spawning = true;
            outcome = RunExternalLifecycle(component, *awakeOps, call);
        }

        if (outcome == ExternalLifecycleOutcome::Faulted) {
            FailComponent(component);
            if (externalFault != nullptr) {
                *externalFault = true;
            }

            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        auto marked = With<Component>(component, [](Component& value) noexcept {
            value.externalAwake_ = true;
            return value.state_ != ComponentState::PendingDestroy && value.enabled_;
        });
        if (!marked) {
            return Result<void>::Failure(marked.Error());
        }

        initialized = Result<bool>::Success(initialized.Value() && marked.Value());
    }

    // 3) 소유 Actor가 활성이면 OnEnable, Playing이면 다음 프레임 시작에 OnStart. 생성 중
    //    Enable이므로 외부 통로 Faulted면 EnableComponent가 그 Component를 제거한다.
    const ActorRecord* owner = FindActorRecord(actor);
    if (owner != nullptr && owner->enabledApplied && !owner->transitioning && initialized.Value() &&
        !EnableComponent(component, true, true)) {
        if (externalFault != nullptr) {
            *externalFault = true;
        }

        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    owner = FindActorRecord(actor);
    if (owner != nullptr && owner->state == ActorState::Playing) {
        QueueComponentStart(component);
    }

    // 위 hook이 Component를 다시 없앴으면 ComponentRemoving만 온다.
    if (!IsPendingDestroy(component)) {
        NoticeAnnouncedActor(ActorNoticeKind::ComponentAdded, actor, component);
    }

    return Result<void>::Success();
}

bool World::AdvanceComponents(ObjectHandle actor) noexcept {
    // hook이 Component를 추가하면 배열이 길어지므로 크기를 매번 다시 읽는다. null 원소는 건너뛴다.
    for (usize index = 0;; ++index) {
        const ActorRecord* record = FindActorRecord(actor);
        if (record == nullptr || record->state == ActorState::PendingDestroy) {
            return false;
        }

        const ComponentSlot slot = ComponentSlotAt(actor, index);
        if (index >= slot.count) {
            return false;
        }

        if (slot.component.IsNull() || IsComponentStartHeld(slot.component)) {
            continue;
        }

        bool externalFault = false;
        auto advanced = AdvanceComponent(actor, slot.component, &externalFault);
        if (externalFault) {
            return true;
        }

        // 외부 통로 fault는 그 경로가 로그를 낸다. 나머지 실패는 정리된 component다(ScriptRuntime
        // 31장 32.64절 c5c4-D4 — 조용히 사라지지 않게).
        if (!advanced) {
            LogContextScope context("World", Name());
            Log::Warning(LogWorld,
                         "Component #{Component} of Actor #{Actor} did not finish spawning "
                         "({Error})",
                         slot.component.slot, actor.slot, ErrorCodeName(advanced.Error()));
        }
    }
}

Result<void> World::DestroyComponent(ObjectHandle component) noexcept {
    if (auto allowed = CheckEditorButtonChange("Destroying a component"); !allowed) {
        return allowed;
    }

    if (!DefersChanges()) {
        return MarkComponentDestroy(component);
    }

    // 스크립트 진입 안(또는 적용 중)이면 검사만 하고 스크립트 단계 끝에 적용한다(7.4절 ERD104).
    auto checked = CheckComponentDestroy(component);
    if (!checked) {
        return Result<void>::Failure(checked.Error());
    }

    if (!checked.Value()) {
        return Result<void>::Success();
    }

    // 아직 생성 중인 Component(Awake 전)는 즉시다(Actor와 같다).
    {
        ObjectAccessScope scope(Access());
        auto state = ReadComponentState(component);
        if (state && state.Value() == ComponentState::Constructed) {
            return MarkComponentDestroy(component);
        }
    }

    return DeferChange(component, DeferredChangeKind::Destroy, false);
}

Result<bool> World::CheckComponentDestroy(ObjectHandle component) noexcept {
    ObjectAccessScope scope(Access());
    auto state = ReadComponentState(component);
    if (!state) {
        return Result<bool>::Failure(
            state.Error() == ErrorCode::Destroyed ? ErrorCode::Destroyed : ErrorCode::StaleHandle);
    }

    // 이 registry에 있지만 AddComponent를 거치지 않은 객체(직접 생성·그래프 로드)는 수명 기록과
    // 소유 Actor가 없어 정리할 수 없다(정리 단계의 계층 분리가 World를 요구한다).
    auto ledger = With<Component>(
        component, [this](Component& value) noexcept { return value.world_ == this; });
    if (!ledger || !ledger.Value()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    // 소유 Actor의 파괴로 이미 대기 중이면 Actor 정리에서 함께 처리한다.
    return Result<bool>::Success(state.Value() != ComponentState::PendingDestroy);
}

void World::FailComponent(ObjectHandle component) noexcept {
    // hook 안에서 게임이 먼저 없앴으면 실패로 치지 않는다.
    auto live = CheckComponentDestroy(component);
    if (!live || !live.Value()) {
        return;
    }

    if (ComponentRecord* entry = componentRecords_.Find(component.slot);
        entry != nullptr && entry->component == component) {
        entry->failed = true;
    }

    (void)MarkComponentDestroy(component);
}

bool World::DidComponentFail(ObjectHandle component) const noexcept {
    const ComponentRecord* entry = componentRecords_.Find(component.slot);
    return entry != nullptr && entry->component == component && entry->failed;
}

Result<void> World::MarkComponentDestroy(ObjectHandle component) noexcept {
    auto checked = CheckComponentDestroy(component);
    if (!checked) {
        return Result<void>::Failure(checked.Error());
    }

    if (!checked.Value()) {
        return Result<void>::Success();
    }

    ObjectAccessScope scope(Access());
    // 용량은 AddComponent에서 확보했다.
    auto queued = destroyComponents_.TryPushBack(component);
    if (!queued) {
        return queued;
    }

    if (ComponentRecord* entry = componentRecords_.Find(component.slot);
        entry != nullptr && entry->component == component) {
        entry->pendingDestroy = true;
        placedRevision_ += entry->placedLayout != 0 ? 1 : 0;
    }

    DestroyChildActorOf(component, EndPlayReason::Destroyed);
    ++moveMarks_; // 빌려 둔 것을 더 쓰지 않게 한다(MoveMarks)
    UnregisterTickFunctions(component);
    return With<Component>(component, [this](Component& value) noexcept {
        value.endReason_ = EndPlayReason::Destroyed;
        value.state_ = ComponentState::PendingDestroy;
        UnregisterTicks(value.ticks_);
    });
}

Result<void> World::DestroyComponent(ObjectHandle component, ObjectSlotHold& hold) noexcept {
    if (auto allowed = CheckEditorButtonChange("Destroying a component"); !allowed) {
        return allowed;
    }

    // DestroyActor(actor, hold)와 같다(스크립트 진입 안 WrongContext).
    if (scriptEntryDepth_ != 0) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    // 빈 hold만 받는다(DestroyActor와 같다).
    if (!hold.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ObjectAccessScope scope(Access());
    auto state = ReadComponentState(component);
    if (!state) {
        return Result<void>::Failure(
            state.Error() == ErrorCode::Destroyed ? ErrorCode::Destroyed : ErrorCode::StaleHandle);
    }

    // 소유 Actor의 파괴로 대기 중이어도 붙잡을 부분 트리는 Actor 쪽이 정한다.
    if (state.Value() == ComponentState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ComponentRecord* entry = componentRecords_.Find(component.slot);
    if (entry == nullptr || entry->component != component) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<ObjectHandle> subtree(allocator_);
    if (auto collected = CollectSubtree(component, subtree); !collected) {
        return collected;
    }

    auto held = objects_.HoldSlots(Access(), subtree.View());
    if (!held) {
        return Result<void>::Failure(held.Error());
    }

    if (auto destroyed = MarkComponentDestroy(component); !destroyed) {
        return destroyed;
    }

    componentRecords_.Find(component.slot)->discardOnDestroy = true;
    hold = Move(held.Value());

    return Result<void>::Success();
}

const char* SystemStateKindName(SystemStateKind kind) noexcept {
    switch (kind) {
    case SystemStateKind::Render:
        return "Render";
    case SystemStateKind::Physics:
        return "Physics";
    case SystemStateKind::Audio:
        return "Audio";
    case SystemStateKind::EditorSprite:
        return "EditorSprite";
    case SystemStateKind::Count:
        break;
    }

    return "Unknown";
}

Result<void> Component::MarkSystemStateDirty(SystemStateKind kind) noexcept {
    const uint32 index = static_cast<uint32>(kind);
    if (index >= SystemStateKindCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 등록 전·해제 뒤·파괴 대기·그 종류 없음은 할 일이 없다.
    if (world_ == nullptr || !registered_ || state_ == ComponentState::PendingDestroy ||
        (systemStates_ & (1u << index)) == 0) {
        return Result<void>::Success();
    }

    // 목록에 없을 때만 넣는다(한 Component는 목록에 많아야 한 번 — 23.2절).
    if (!systemStateQueued_) {
        if (auto queued = world_->systemStateUpdates_.TryPushBack(Handle()); !queued) {
            return queued;
        }

        systemStateQueued_ = true;
    }

    dirtySystemStates_ = static_cast<uint8>(dirtySystemStates_ | (1u << index));
    return Result<void>::Success();
}

Result<void> Component::RecreateSystemStateNow(SystemStateKind kind) noexcept {
    const uint32 index = static_cast<uint32>(kind);
    if (index >= SystemStateKindCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 등록 전·해제 뒤·파괴 대기는 할 일이 없다(등록이 그때 값으로 만든다).
    if (world_ == nullptr || !registered_ || state_ == ComponentState::PendingDestroy) {
        return Result<void>::Success();
    }

    const auto bit = static_cast<uint8>(1u << index);
    if ((recreatingSystemStates_ & bit) != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    bool destroyed = false;
    bool created = false;

    // hook 범위에서 부른다(Create·Destroy 안에서 World 진입점 Initialize·Tick 등은 Busy — 갱신
    // 지점과 같다).
    World::HookScope hooks(*world_);
    recreatingSystemStates_ = static_cast<uint8>(recreatingSystemStates_ | bit);
    dirtySystemStates_ = static_cast<uint8>(dirtySystemStates_ & ~bit);
    flushingSystemStates_ = static_cast<uint8>(flushingSystemStates_ & ~bit);
    if (HasSystemState(kind)) {
        DestroySystemState(kind);
        systemStates_ = static_cast<uint8>(systemStates_ & ~bit);
        destroyed = true;
    }

    Result<void> result = Result<void>::Success();
    if (WantsSystemState(kind)) {
        result = CreateSystemState(kind);
        if (result) {
            systemStates_ = static_cast<uint8>(systemStates_ | bit);
            created = true;
        } else {
            LogContextScope context("World", world_->Name());
            Log::Warning(LogWorld,
                         "Component system state {Kind} could not be recreated: {Error} ({Code})",
                         SystemStateKindName(kind), ErrorCodeName(result.Error()),
                         DiagSystemStateRecreateFailed);
        }
    }

    recreatingSystemStates_ = static_cast<uint8>(recreatingSystemStates_ & ~bit);
    // 진행 마커를 푼 뒤 통지한다(통지 안의 다시 만들기가 Busy가 되지 않게 — 7.1.19절).
    if (destroyed) {
        OnSystemStateChanged(kind, false);
    }

    if (created) {
        OnSystemStateChanged(kind, true);
    }

    return result;
}

Result<void> World::RegisterComponentNow(ObjectHandle component) noexcept {
    auto registered =
        With<Component>(component, [](Component& value) noexcept { return value.OnRegister(); });
    if (!registered) {
        // World가 이 Component만 정리하고 Actor는 그대로 둔다. 알리지 않으면 까닭을 알 길이 없다.
        Log::Warning(LogWorld,
                     "Component #{Slot} could not register ({Error}) and is removed from its actor",
                     component.slot, ErrorCodeName(registered.Error()));
        return registered;
    }

    // 시스템 상태(23.2절): Render → Physics → Audio → EditorSprite. 실패하면 만든 것을 역순으로
    // 지우고 OnUnregister.
    bool makesChild = false;
    auto created =
        With<Component>(component, [&makesChild](Component& value) noexcept -> Result<void> {
            for (uint32 index = 0; index < SystemStateKindCount; ++index) {
                const auto kind = static_cast<SystemStateKind>(index);
                if (!value.WantsSystemState(kind)) {
                    continue;
                }

                if (auto created = value.CreateSystemState(kind); !created) {
                    for (uint32 back = index; back > 0; --back) {
                        const auto made = static_cast<SystemStateKind>(back - 1);
                        if (value.HasSystemState(made)) {
                            value.DestroySystemState(made);
                        }
                    }

                    value.systemStates_ = 0;
                    value.OnUnregister();
                    return created;
                }

                value.systemStates_ = static_cast<uint8>(value.systemStates_ | (1u << index));
            }

            value.registered_ = true;
            // 상태 bit·등록 마커를 확정한 뒤 만든 순서로 통지한다(7.1.19절).
            for (uint32 index = 0; index < SystemStateKindCount; ++index) {
                const auto kind = static_cast<SystemStateKind>(index);
                if (value.HasSystemState(kind)) {
                    value.OnSystemStateChanged(kind, true);
                }
            }

            makesChild = value.MakesChildActor();
            if (makesChild) {
                // 등록 전에 미룬 클래스 변경은 지금 만드는 자식이 이미 담는다. 남겨 두면 다음
                // 프레임에 자식을 한 번 더 만든다.
                (void)value.TakeEditEffect(EditEffect::Rebuild);
            }

            return Result<void>::Success();
        });
    // 자식 Actor는 컴포넌트를 놓은 뒤 만든다. 그 hook이 이 컴포넌트를 없앨 수 있다(47.4절).
    if (created && makesChild) {
        MakeRegisteredChildActor(component);
    }

    return created;
}

void World::DestroySystemStates(Component& component) noexcept {
    const uint8 existed = component.systemStates_;
    for (uint32 index = SystemStateKindCount; index > 0; --index) {
        const auto kind = static_cast<SystemStateKind>(index - 1);
        if (component.HasSystemState(kind)) {
            component.DestroySystemState(kind);
        }
    }

    component.systemStates_ = 0;
    // bit를 비운 뒤 지운 순서로 통지한다(7.1.19절).
    for (uint32 index = SystemStateKindCount; index > 0; --index) {
        if ((existed & (1u << (index - 1))) != 0) {
            component.OnSystemStateChanged(static_cast<SystemStateKind>(index - 1), false);
        }
    }
}

void World::FlushSystemStateUpdates() noexcept {
    if (systemStateUpdates_.Size() == 0) {
        return;
    }

    HookScope hooks(*this);
    // 목록을 떼어 처리한다. 처리 중 hook이 남긴 표시는 다음 갱신 지점(다음 프레임)이다 — 종류 사이
    // 표시가 순환해도 한 지점에서 끝없이 돌지 않는다.
    // 이동한 원본은 같은 allocator의 빈 배열로 남아 그대로 다시 쓴다.
    Array<ObjectHandle> batch = Move(systemStateUpdates_);
    for (usize position = 0; position < batch.Size(); ++position) {
        const ObjectHandle component = batch[position];
        auto updated = With<Component>(component, [&](Component& value) noexcept {
            // 이번 지점에서 처리할 종류를 떼어 둔다(처리 중 hook의 새 표시는 다음 지점). 즉시 다시
            // 만들기가 처리 전에 그 종류를 만들면 이 비트도 지워 두 번 하지 않는다.
            value.flushingSystemStates_ = value.dirtySystemStates_;
            value.dirtySystemStates_ = 0;
            value.systemStateQueued_ = false;
            if (!value.registered_ || value.state_ == ComponentState::PendingDestroy) {
                value.flushingSystemStates_ = 0;
                return;
            }

            for (uint32 index = 0; index < SystemStateKindCount; ++index) {
                const auto kind = static_cast<SystemStateKind>(index);
                const auto bit = static_cast<uint8>(1u << index);
                if ((value.flushingSystemStates_ & bit) == 0) {
                    continue;
                }

                value.flushingSystemStates_ =
                    static_cast<uint8>(value.flushingSystemStates_ & ~bit);
                if (!value.HasSystemState(kind)) {
                    continue;
                }

                // 이 Destroy·Create 안의 같은 종류 즉시 다시 만들기는 Busy다(23.2절).
                value.recreatingSystemStates_ =
                    static_cast<uint8>(value.recreatingSystemStates_ | bit);
                value.DestroySystemState(kind);
                value.systemStates_ = static_cast<uint8>(value.systemStates_ & ~bit);
                auto created = value.CreateSystemState(kind);
                value.recreatingSystemStates_ =
                    static_cast<uint8>(value.recreatingSystemStates_ & ~bit);
                // 진행 마커를 푼 뒤 Destroyed → Created 순으로 통지한다(7.1.19절).
                value.OnSystemStateChanged(kind, false);
                if (created) {
                    value.systemStates_ = static_cast<uint8>(value.systemStates_ | bit);
                    value.OnSystemStateChanged(kind, true);
                } else {
                    LogContextScope context("World", Name());
                    Log::Warning(LogWorld,
                                 "Component system state {Kind} could not be recreated: {Error} "
                                 "({Code})",
                                 SystemStateKindName(kind), ErrorCodeName(created.Error()),
                                 DiagSystemStateRecreateFailed);
                }
            }
        });
        (void)updated;
    }
}

Result<void> World::RecordComponent(ObjectHandle actor, ObjectHandle component) noexcept {
    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    ComponentRecord entry;
    entry.component = component;
    entry.actor = actor;
    entry.netClass = HasOwnNetMembers(component, false);
    auto indexed = componentRecords_.Insert(component.slot, entry);
    if (!indexed) {
        return Result<void>::Failure(indexed.Error());
    }

    // 목록 용량은 호출자가 확보했다.
    (void)record->components.TryPushBack(component);
    record->netBundle = record->netBundle || entry.netClass;
    ++componentCount_;
    (void)With<Component>(component, [this, actor](Component& value) noexcept {
        value.world_ = this;
        value.owner_ = actor;
    });
    if (With<LightComponent>(component, [](LightComponent&) noexcept {})) {
        ++lightRevision_;
    }

    return Result<void>::Success();
}

const Transform* World::FindComponentAnchor(ObjectHandle component) const noexcept {
    const ComponentRecord* entry = componentRecords_.Find(component.slot);
    if (entry == nullptr || entry->component != component) {
        return nullptr;
    }

    return componentAnchors_.Find(component.slot);
}

const ComponentAnchorFrame* World::FindComponentAnchorFrame(ObjectHandle component) const noexcept {
    const ComponentRecord* entry = componentRecords_.Find(component.slot);
    if (entry == nullptr || entry->component != component) {
        return nullptr;
    }

    return componentAnchorFrames_.Find(component.slot);
}

void World::EraseComponentAnchor(uint32 slot) noexcept {
    (void)componentAnchors_.Erase(slot);
    (void)componentAnchorFrames_.Erase(slot);
}

Result<void> World::CheckComponentAnchorRecord(ObjectHandle component) const noexcept {
    const ComponentRecord* entry = componentRecords_.Find(component.slot);
    if (entry == nullptr || entry->component != component) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (IsPendingDestroy(component)) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    return Result<void>::Success();
}

Result<void> World::CheckComponentAnchorTarget(ObjectHandle component) noexcept {
    if (auto recorded = CheckComponentAnchorRecord(component); !recorded) {
        return recorded;
    }

    auto movable = With<SceneComponent>(component, [](SceneComponent& scene) noexcept {
        return scene.CheckMovable("move anchor");
    });
    if (!movable) {
        const ErrorCode error = movable.Error() == ErrorCode::TypeMismatch
                                    ? ErrorCode::InvalidArgument
                                    : movable.Error();
        return Result<void>::Failure(error);
    }

    return Result<void>::Success();
}

Result<void> World::SetComponentAnchor(ObjectHandle component, const Transform& anchor) noexcept {
    return SetComponentAnchors(Span<const ObjectHandle>(&component, 1), anchor);
}

Result<void> World::SetComponentAnchor(ObjectHandle component, const Transform& anchor,
                                       const ComponentAnchorFrame& frame) noexcept {
    if (!frame.identity && !frame.components.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 앵커 설정이 실패할 검사를 frame을 건드리기 전에 한다 — 그 뒤 SetComponentAnchors의
    // 실패는 앵커 테이블 새 키 삽입의 할당뿐이다. frame은 앵커 통지(Transform 효과)보다 먼저 바뀌어
    // 있어야 한다(통지가 월드 행렬을 읽는다).
    if (!anchor.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto target = CheckComponentAnchorTarget(component); !target) {
        return target;
    }

    if (frame.identity) {
        // frame이 있으면 앵커도 있다(불변식) — 아래 앵커 설정은 덮어쓰기라 실패하지 않으므로
        // 지운 frame을 되살릴 일이 없다.
        (void)componentAnchorFrames_.Erase(component.slot);
    } else if (auto inserted = componentAnchorFrames_.InsertOrAssign(component.slot, frame);
               !inserted) {
        return Result<void>::Failure(inserted.Error());
    }

    auto anchored = SetComponentAnchors(Span<const ObjectHandle>(&component, 1), anchor);
    if (!anchored) {
        // 새 앵커 키 삽입 실패다 — 앵커가 없었으니 frame도 없었다(불변식). 넣은 frame만 지운다.
        (void)componentAnchorFrames_.Erase(component.slot);
    }

    return anchored;
}

Result<ComponentAnchorFrame> World::GetComponentAnchorFrame(ObjectHandle component) const noexcept {
    if (FindComponentAnchor(component) == nullptr) {
        return Result<ComponentAnchorFrame>::Failure(ErrorCode::NotFound);
    }

    const ComponentAnchorFrame* frame = FindComponentAnchorFrame(component);
    return Result<ComponentAnchorFrame>::Success(frame != nullptr ? *frame
                                                                  : ComponentAnchorFrame{});
}

Result<ComponentAnchorFrame> MakeComponentAnchorFrame(Span<const Transform> chain) noexcept {
    ComponentAnchorFrame frame;
    Transform3d components = Transform3d::Identity();
    const Transform identity = Transform::Identity();
    for (const Transform& step : chain) {
        if (!step.IsValid()) {
            return Result<ComponentAnchorFrame>::Failure(ErrorCode::InvalidArgument);
        }

        if (step.rotation == identity.rotation && step.translation == identity.translation &&
            step.scale == identity.scale) {
            continue;
        }

        // 먼저 적용하는 것이 앞이다(행 벡터 — 상대 × 안쪽 × 바깥).
        frame.matrix = frame.matrix * step.ToMatrix();
        components = Transform3d::MultiplyDiscardShear(components, step.ToTransform3d());
        frame.identity = false;
    }

    frame.components = components.ToTransform();
    return Result<ComponentAnchorFrame>::Success(frame);
}

Result<Transform> BakeAnchoredRelative(const Transform& relative, const ComponentAnchorFrame* frame,
                                       const Transform& transform) noexcept {
    auto baked =
        frame != nullptr && !frame->identity
            ? Transform::TryFromMatrix(relative.ToMatrix() * frame->matrix * transform.ToMatrix())
            : Transform::TryMultiply(relative, transform);
    if (!baked) {
        return Result<Transform>::Failure(ErrorCode::Unsupported);
    }

    return baked;
}

Result<void> World::SetComponentAnchors(Span<const ObjectHandle> components,
                                        const Transform& anchor) noexcept {
    if (!anchor.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 1) 모두 검사한다(레코드·파괴 대기·SceneComponent·Mobility) — 실패하면 아무것도 바꾸지
    // 않고 통지도 없다. 앵커는 월드 Transform을 바꾸므로 이동과 같은 Mobility 검사다.
    for (const ObjectHandle component : components) {
        if (auto target = CheckComponentAnchorTarget(component); !target) {
            return target;
        }
    }

    // 2) 테이블을 바꾼다 — 새 키 삽입은 Reserve 뒤에도 삭제 칸 정리로 할당할 수 있어 실패하면 앞
    // 항목을 거꾸로 되돌린다(같은 handle이 두 번 있어도 처음 값으로 돌아간다). 이미 있는 키
    // 덮어쓰기·지우기는 할당하지 않는다.
    struct PreviousAnchor {
        Transform value;
        bool present = false;
    };

    Array<PreviousAnchor> previous(allocator_);
    if (!previous.TryReserve(components.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < components.Size(); ++index) {
        const uint32 slot = components[index].slot;
        const Transform* existing = componentAnchors_.Find(slot);
        PreviousAnchor before;
        if (existing != nullptr) {
            before.value = *existing;
            before.present = true;
        }

        (void)previous.TryPushBack(before);
        if (auto inserted = componentAnchors_.InsertOrAssign(slot, anchor); !inserted) {
            for (usize undo = index; undo-- > 0;) {
                const uint32 undoSlot = components[undo].slot;
                if (previous[undo].present) {
                    (void)componentAnchors_.InsertOrAssign(undoSlot, previous[undo].value);
                } else {
                    (void)componentAnchors_.Erase(undoSlot);
                }
            }

            return Result<void>::Failure(inserted.Error());
        }
    }

    // 3) 마커·효과(상대 Transform 변경과 같다 — 자손까지 dirty·Transform 통지). 통지가 부른
    // 코드가 뒤 component의 앵커를 지웠으면(부착 변경) 마커를 세우지 않는다.
    for (const ObjectHandle component : components) {
        (void)With<SceneComponent>(component, [&](SceneComponent& scene) noexcept {
            if (componentAnchors_.Find(component.slot) == nullptr) {
                return;
            }

            scene.anchored_ = true;
            scene.ApplyEditEffects(EditEffectBit(EditEffect::Transform));
        });
    }

    return Result<void>::Success();
}

Result<void> World::ClearComponentAnchor(ObjectHandle component) noexcept {
    if (auto recorded = CheckComponentAnchorRecord(component); !recorded) {
        return recorded;
    }

    auto cleared =
        With<SceneComponent>(component, [&](SceneComponent& scene) noexcept -> Result<void> {
            if (!scene.anchored_) {
                return Result<void>::Success();
            }

            if (auto movable = scene.CheckMovable("move anchor"); !movable) {
                return movable;
            }

            EraseComponentAnchor(component.slot);
            scene.anchored_ = false;
            scene.ApplyEditEffects(EditEffectBit(EditEffect::Transform));
            return Result<void>::Success();
        });
    if (!cleared && cleared.Error() == ErrorCode::TypeMismatch) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return cleared;
}

Result<Transform> World::GetComponentAnchor(ObjectHandle component) const noexcept {
    const Transform* anchor = FindComponentAnchor(component);
    return anchor != nullptr ? Result<Transform>::Success(*anchor)
                             : Result<Transform>::Failure(ErrorCode::NotFound);
}

void World::ForgetRecordedComponent(ObjectHandle actor, ObjectHandle component) noexcept {
    placedRevision_ += GetPlacedLayout(component) != 0 ? 1 : 0;
    if (!componentRecords_.Erase(component.slot)) {
        return;
    }

    EraseComponentAnchor(component.slot);

    --componentCount_;
    if (ActorRecord* record = FindActorRecord(actor)) {
        const usize at = record->components.Find(component);
        if (at != Array<ObjectHandle>::NotFound) {
            (void)record->components.TryRemoveAt(at);
            RefreshNetBundle(*record);
        }
    }

    (void)With<Component>(component, [](Component& value) noexcept {
        value.world_ = nullptr;
        value.owner_ = ObjectHandle{};
    });
}

Result<void> World::RecordDeclaredSubobjects(ObjectHandle actor,
                                             Span<const ObjectHandle> subobjects) noexcept {
    const usize count = subobjects.Size();
    if (count == 0) {
        return Result<void>::Success();
    }

    if (count > MaxClassSubobjects) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    // Component 하나는 각 큐에 많아야 한 번 들어간다(AddComponent와 같다).
    if (!destroyComponents_.TryEnsureCapacity(componentCount_ + count) ||
        !pendingComponentStart_.TryEnsureCapacity(componentCount_ + count) ||
        !record->components.TryEnsureCapacity(record->components.Size() + count) ||
        !ReserveDeferredChanges(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    usize recorded = 0;
    auto undo = [&](ErrorCode error) noexcept {
        for (usize index = recorded; index > 0; --index) {
            ForgetRecordedComponent(actor, subobjects[index - 1]);
        }

        return Result<void>::Failure(error);
    };

    for (; recorded < count; ++recorded) {
        if (auto inserted = RecordComponent(actor, subobjects[recorded]); !inserted) {
            return undo(inserted.Error());
        }
    }

    for (const ObjectHandle subobject : subobjects) {
        if (auto allowed = CheckComponentRules(actor, subobject); !allowed) {
            return undo(allowed.Error());
        }
    }

    // 부착 부모는 테이블의 앞쪽 subobject다(등록 검사 — 순환이 없다). hook이 바꾼 값도 같은
    // 규칙으로 본다.
    struct Attachment {
        ObjectHandle parent;
        bool scene = false;
        bool staticMobility = false;
    };

    Attachment links[MaxClassSubobjects];
    for (usize index = 0; index < count; ++index) {
        auto read = With<SceneComponent>(subobjects[index], [](SceneComponent& value) noexcept {
            Attachment link;
            link.parent = value.attachParent_.Handle();
            link.scene = true;
            link.staticMobility = value.mobility_ == ComponentMobility::Static;
            return link;
        });
        if (!read) {
            if (read.Error() != ErrorCode::TypeMismatch) {
                return undo(read.Error());
            }

            continue;
        }

        links[index] = read.Value();
        const ObjectHandle parent = links[index].parent;
        if (parent.IsNull()) {
            continue;
        }

        usize at = index;
        for (usize scan = 0; scan < index; ++scan) {
            if (subobjects[scan] == parent) {
                at = scan;
            }
        }

        if (at == index || !links[at].scene) {
            return undo(ErrorCode::InvalidArgument);
        }

        if (links[index].staticMobility && !links[at].staticMobility) {
            String child(allocator_);
            String target(allocator_);
            (void)objects_.GetName(Access(), subobjects[index], child);
            (void)objects_.GetName(Access(), parent, target);
            LogContextScope context("World", Name());
            Log::Warning(LogWorld,
                         "Detached declared subobject {Child}: a static component cannot attach to "
                         "the non-static parent {Parent} ({Code})",
                         child.View(), target.View(), DiagSubobjectAttachDropped);
            (void)With<SceneComponent>(subobjects[index], [](SceneComponent& value) noexcept {
                value.attachParent_ = WeakObjectRef<SceneComponent>();
                value.attachSocket_.Clear();
            });
            links[index].parent = ObjectHandle{};
        }
    }

    // 부모마다 자식 수만큼 자식 목록 용량을 먼저 늘린다(연결이 실패하지 않게).
    for (usize index = 0; index < count; ++index) {
        uint32 children = 0;
        for (usize scan = index + 1; scan < count; ++scan) {
            children += links[scan].parent == subobjects[index] ? 1u : 0u;
        }

        if (children == 0) {
            continue;
        }

        auto reserved =
            With<SceneComponent>(subobjects[index], [children](SceneComponent& value) noexcept {
                return value.children_.TryEnsureCapacity(value.children_.Size() + children);
            });
        if (!reserved) {
            return undo(reserved.Error());
        }
    }

    return Result<void>::Success();
}

void World::LinkDeclaredSubobjects(Span<const ObjectHandle> subobjects) noexcept {
    for (const ObjectHandle subobject : subobjects) {
        auto parent = With<SceneComponent>(
            subobject, [](SceneComponent& value) noexcept { return value.attachParent_.Handle(); });
        if (parent && !parent.Value().IsNull()) {
            LinkAttachment(subobject, parent.Value());
        }
    }

    for (const ObjectHandle subobject : subobjects) {
        (void)With<SceneComponent>(subobject,
                                   [](SceneComponent& value) noexcept { value.MarkDirty(); });
    }
}

void World::LinkAttachment(ObjectHandle child, ObjectHandle parent) noexcept {
    (void)With<SceneComponent>(
        child, [parent](SceneComponent& value) noexcept { value.parent_ = parent; });
    // 용량은 호출자가 확보했다.
    (void)With<SceneComponent>(
        parent, [child](SceneComponent& value) noexcept { return value.AddChild(child); });
    UpdateAttachmentTicks(child, ObjectHandle{}, parent);
}

Result<usize> World::ComposeComponentName(ObjectHandle actor, TypeId type, Span<char> out,
                                          Span<const String> used) noexcept {
    if (out.Size() < MaxNameComponentBytes) {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    auto lease = objects_.Types().Acquire(type);
    if (!lease) {
        return Result<usize>::Failure(lease.Error());
    }

    // 도구 이름이 없는 수동 등록 타입은 C++ 이름이다. Sparks 타입 이름(`A.B`)·한정 이름은 마지막
    // 조각만 쓴다.
    const TypeSchema& schema = lease.Value().Schema();
    Span<const char> base = schema.toolName.Size() != 0 ? schema.toolName : schema.name;
    for (usize index = base.Size(); index > 0; --index) {
        if (base[index - 1] == '.' || base[index - 1] == ':') {
            base = Span<const char>(base.Data() + index, base.Size() - index);
            break;
        }
    }

    // 타입별 다음 번호다(Prefab 10.7절 — 번호가 올라가기만 해서 Component n개의 이름 짓기가 선형).
    auto counters = componentNameCounters_.FindOrAddWith(actor.slot, [this]() noexcept {
        return Result<Array<ComponentNameCounter>>::Success(
            Array<ComponentNameCounter>(allocator_));
    });
    if (!counters) {
        return Result<usize>::Failure(counters.Error());
    }

    Array<ComponentNameCounter>& list = *counters.Value().value;
    ComponentNameCounter* counter = nullptr;
    for (ComponentNameCounter& entry : list) {
        if (entry.type == type) {
            counter = &entry;
            break;
        }
    }

    if (counter == nullptr) {
        if (!list.TryPushBack(ComponentNameCounter{type, 0})) {
            return Result<usize>::Failure(ErrorCode::OutOfMemory);
        }

        counter = &list[list.Size() - 1];
    }

    for (uint64 number = counter->next;; ++number) {
        char digits[MaxComponentNameDigits];
        usize digitCount = 0;
        uint64 rest = number;
        do {
            digits[digitCount++] = static_cast<char>('0' + rest % 10);
            rest /= 10;
        } while (rest != 0);

        // 이름이 상한을 넘지 않게 base를 자른다(`_`와 번호 자리를 남긴다).
        const usize room = MaxNameComponentBytes - 1 - digitCount;
        const usize keep = base.Size() < room ? base.Size() : room;
        usize length = 0;
        for (usize index = 0; index < keep; ++index) {
            out[length++] = base[index];
        }

        out[length++] = '_';
        for (usize index = digitCount; index > 0; --index) {
            out[length++] = digits[index - 1];
        }

        const StringView made(out.Data(), length);
        if (ContainsName(used, made)) {
            continue;
        }

        auto taken = objects_.IsNameTaken(Access(), actor, made);
        if (!taken) {
            return Result<usize>::Failure(taken.Error());
        }

        if (!taken.Value()) {
            counter->next = number + 1;
            return Result<usize>::Success(length);
        }
    }
}

Result<void> World::CheckComponentRules(ObjectHandle actor, ObjectHandle component) noexcept {
    auto read = ReadRuleCandidate(*this, component);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const RuleCandidate& added = read.Value();
    // 편집 전용은 게임 World에 만들지 않는다(UE 게임 World에 EditorOnly Component가 없다).
    if (added.editorOnly && (Kind() == WorldKind::Game || Kind() == WorldKind::Tryout)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (auto counted = CheckRequiredCount(added); !counted) {
        return counted;
    }

    const ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    bool missing[MaxRequiredComponentTypes] = {};
    const usize requiredCount = added.rules.required.Size();
    for (usize index = 0; index < requiredCount; ++index) {
        missing[index] = true;
    }

    for (const ObjectHandle existing : record->components) {
        if (existing == component) {
            continue;
        }

        auto other = ReadRuleCandidate(*this, existing);
        if (!other) {
            return Result<void>::Failure(other.Error());
        }

        if (other.Value().leaving) {
            continue;
        }

        if (auto paired = CheckRulePair(added, other.Value(), missing); !paired) {
            return paired;
        }
    }

    return CheckMissing(missing, requiredCount);
}

Result<void> World::CheckActorComponentRules(ObjectHandle actor) noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    // 후보를 한 번씩 읽는다(Component마다 Borrow·TypeLease 하나 — CheckComponentRules를
    // Component마다 부르면 O(n^2)이다).
    Array<RuleCandidate> candidates(allocator_);
    if (!candidates.TryReserve(record->components.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Array<uint32> ruled(allocator_);
    for (const ObjectHandle component : record->components) {
        auto read = ReadRuleCandidate(*this, component);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        if (read.Value().editorOnly && (Kind() == WorldKind::Game || Kind() == WorldKind::Tryout)) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        if (auto counted = CheckRequiredCount(read.Value()); !counted) {
            return counted;
        }

        if (!read.Value().leaving && HasTypeRules(read.Value().rules) &&
            !ruled.TryPushBack(static_cast<uint32>(candidates.Size()))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        (void)candidates.TryPushBack(Move(read.Value()));
    }

    // 규칙 없는 Component끼리는 대조할 것이 없다. 규칙 있는 Component마다 나머지 전부를 본다(쌍
    // 대조가 양쪽 규칙을 보므로 규칙 없는 쪽에서 시작하는 방향도 덮인다).
    for (const uint32 index : ruled) {
        const RuleCandidate& added = candidates[index];
        bool missing[MaxRequiredComponentTypes] = {};
        const usize requiredCount = added.rules.required.Size();
        for (usize at = 0; at < requiredCount; ++at) {
            missing[at] = true;
        }

        for (usize other = 0; other < candidates.Size(); ++other) {
            if (other == index || candidates[other].leaving) {
                continue;
            }

            if (auto paired = CheckRulePair(added, candidates[other], missing); !paired) {
                return paired;
            }
        }

        if (auto present = CheckMissing(missing, requiredCount); !present) {
            return present;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

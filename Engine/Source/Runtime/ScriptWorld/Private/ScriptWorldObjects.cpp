#include "ScriptWorldHooks.h"
#include "ScriptWorldLog.h"
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Platform/Fatal.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <SparksVm/VmSession.h>

// 스크립트 객체 host다(Docs/Design/ScriptRuntime/46-ScriptObjects.ko.md 33.12절 so-D3–so-D9): World
// 범위 Sparks 객체를 만들고(`@cvar` 거울 → `$init` → prepare → Awake → Enable) 끝낸다(Disable →
// Destroy → 파괴 요청). 스크립트 호출 안의 파괴는 대기 중 비동기를 바로 취소하고 나머지를 session
// 진입 끝까지 미룬다.

namespace rocks {

namespace {

// 자동 이름(`<Class>_<n>`)의 byte 상한과 겹칠 때 다음 번호로 다시 짓는 횟수다.
constexpr usize ObjectNameBytes = 256;
constexpr uint32 MaxNameAttempts = 64;

// 객체가 사라졌다는 오류인지다(회수·파괴 — 할 일이 없는 정상 경합).
bool IsGone(ErrorCode error) noexcept {
    return error == ErrorCode::StaleHandle || error == ErrorCode::Destroyed;
}

} // namespace

Result<RootRef<Object>>
ScriptWorldSubsystem::CreateScriptObject(TypeId type, ObjectHandle outer,
                                         const ScriptObjectPrepare& prepare) noexcept {
    using Out = Result<RootRef<Object>>;
    // host는 묶은 동안만 꽂혀 있다(so-D3).
    World& world = *world_;
    ScriptRuntime& runtime = *session_->Runtime();
    // 1. 클래스 검사 — 아무것도 바꾸지 않는다.
    auto lease = world.Objects().Types().Acquire(type);
    if (!lease) {
        Log::Error(LogScriptWorld,
                   "World {World} could not create a script object of type {High:x}-{Low:x} "
                   "({Error})",
                   world.Name(), type.high, type.low, ErrorCodeName(lease.Error()));
        return Out::Failure(lease.Error());
    }

    const TypeSchema& schema = lease.Value().Schema();
    const StringView name(schema.name.Data(), schema.name.Size());
    const RuntimeExternalInstanceOps& ops = lease.Value().Ops().externalInstance;
    if (ops.lifecycle == nullptr) {
        Log::Error(LogScriptWorld,
                   "World {World} could not create script object {Class}: it is not a Sparks class",
                   world.Name(), name);
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    if ((ops.lifecycleHooks & detail::UnrunScriptObjectHooks) != 0 || ops.tickDefaults.set != 0) {
        Log::Error(LogScriptWorld,
                   "World {World} could not create script object {Class}: it declares Start or "
                   "tick hooks or @tick arguments, which a script object host does not run",
                   world.Name(), name);
        return Out::Failure(ErrorCode::Unsupported);
    }

    // 2. 추적 자리 — 만든 뒤 넣기가 되도록 먼저 잡는다.
    if (auto reserved = ReserveScriptObject(world); !reserved) {
        Log::Error(LogScriptWorld,
                   "World {World} could not reserve room for script object {Class} ({Error})",
                   world.Name(), name, ErrorCodeName(reserved.Error()));
        return Out::Failure(reserved.Error());
    }

    // 3. 스크립트 호출 안이면 spawn 범위에서 만든다(생성 hook이 그 조각 안에서 중첩으로 돈다).
    const bool nested = runtime.Session().Running();
    uint64 scope = 0;
    if (nested) {
        auto opened = runtime.BeginSpawnScope();
        if (!opened) {
            Log::Error(LogScriptWorld,
                       "World {World} could not create script object {Class} inside a script call "
                       "({Error})",
                       world.Name(), name, ErrorCodeName(opened.Error()));
            return Out::Failure(opened.Error());
        }

        scope = opened.Value();
    }

    auto made = MakeScriptObject(world, type, outer, prepare, name);
    if (nested) {
        if (auto ended = runtime.EndSpawnScope(scope); !ended) {
            // 범위는 짝을 맞춰 열고 닫았다: 실패는 runtime 계약 위반이다.
            Log::Error(LogScriptWorld,
                       "World {World} could not close the spawn scope of script object {Class} "
                       "({Error})",
                       world.Name(), name, ErrorCodeName(ended.Error()));
        }
    }

    return made;
}

Result<RootRef<Object>> ScriptWorldSubsystem::MakeScriptObject(World& world, TypeId type,
                                                               ObjectHandle outer,
                                                               const ScriptObjectPrepare& prepare,
                                                               StringView name) noexcept {
    using Out = Result<RootRef<Object>>;
    const ObjectAccessContext access = world.Access();
    // outer 아래 빈 이름은 대표 자식 하나뿐이다: `<Class>_<n>`으로 이름 짓고 겹치면 다음 번호다(UE
    // MakeUniqueObjectName 대응 — so-D4). outer가 없으면 이름 없는 객체다.
    auto made = Result<RootRef<Object>>::Failure(ErrorCode::AlreadyExists);
    for (uint32 attempt = 0; attempt < MaxNameAttempts; ++attempt) {
        StringBuilder<ObjectNameBytes> unique(allocator_);
        if (!outer.IsNull()) {
            if (auto named = unique.TryAppendFormat("{}_{}", name, nextScriptObjectName_++);
                !named) {
                made = Out::Failure(named.Error());
                break;
            }
        }

        made = world.Objects().NewObject<Object>(access, type, outer, unique.View());
        if (made || made.Error() != ErrorCode::AlreadyExists || outer.IsNull()) {
            break;
        }
    }

    if (!made) {
        Log::Error(LogScriptWorld, "World {World} could not create script object {Class} ({Error})",
                   world.Name(), name, ErrorCodeName(made.Error()));
        return Out::Failure(made.Error());
    }

    const ObjectHandle object = made.Value().Handle();
    // 실패는 원인을 담은 Error 한 줄 뒤 추적을 빼고 파괴를 요청한다(남은 instance는 회수의
    // release가 hook 없이 뗀다).
    const auto failed = [&](const char* cause, ErrorCode error) noexcept -> Out {
        Log::Error(LogScriptWorld,
                   "World {World} could not create script object {Class}: {Cause} ({Error})",
                   world.Name(), name, cause, ErrorCodeName(error));
        DropScriptObject(world, object);
        return Out::Failure(error);
    };

    if (auto tracked = TrackScriptObject(object); !tracked) {
        return failed("it could not be tracked", tracked.Error());
    }

    // `@cvar` 필드는 `$init`·hook 전에 World 범위 값을 받는다(WorldService와 같은 자리 — d4-D4).
    if (auto mirrored = session_->MirrorCVarFields(object, type); !mirrored) {
        return failed("its CVar fields could not be mirrored", mirrored.Error());
    }

    // `$init`을 prepare 앞에 둔다(so-D4 — 캡처하지 않는 클래스의 `$init`이 노드별 값을 덮지 않게).
    ExternalLifecycleCall construct = detail::ServiceCall(world, ExternalLifecycleHook::Construct);
    construct.fresh = true;
    auto initialized = RunObjectHook(world, object, construct);
    if (!initialized) {
        return failed("its field initializers could not run", initialized.Error());
    }

    if (initialized.Value() == ExternalLifecycleOutcome::Faulted) {
        return failed("its field initializers faulted", ErrorCode::DependencyFailed);
    }

    if (prepare.run != nullptr) {
        if (auto prepared = prepare.run(prepare.context, world, object); !prepared) {
            return failed("its prepare step failed", prepared.Error());
        }
    }

    ExternalLifecycleCall awake = detail::ServiceCall(world, ExternalLifecycleHook::Awake);
    awake.spawning = true;
    ExternalLifecycleCall enable = detail::ServiceCall(world, ExternalLifecycleHook::Enable);
    enable.spawning = true;
    for (const ExternalLifecycleCall& call : {awake, enable}) {
        // 생성 hook의 fault·오류는 그 생성의 실패다(통로가 instance를 이미 뗐다 — SD43).
        auto ran = RunObjectHook(world, object, call);
        if (!ran) {
            return failed(call.hook == ExternalLifecycleHook::Awake
                              ? "its Awake hook could not run"
                              : "its Enable hook could not run",
                          ran.Error());
        }

        if (ran.Value() == ExternalLifecycleOutcome::Faulted) {
            return failed(call.hook == ExternalLifecycleHook::Awake ? "its Awake hook faulted"
                                                                    : "its Enable hook faulted",
                          ErrorCode::DependencyFailed);
        }
    }

    // hook이 이 객체를 이미 끝냈을 수 있다(미룬 자기 파괴는 표에 남는다).
    if (ScriptObjectState* state = FindScriptObject(object); state != nullptr) {
        state->enabled = true;
    }

    return made;
}

void ScriptWorldSubsystem::DestroyScriptObject(ObjectHandle object) noexcept {
    World& world = *world_;
    ScriptObjectState* state = FindScriptObject(object);
    if (state == nullptr) {
        Log::Warning(LogScriptWorld,
                     "World {World} was asked to destroy object #{Slot}, which is not a live "
                     "script object it created",
                     world.Name(), object.slot);
        return;
    }

    if (state->queued) {
        return;
    }

    if (!session_->Runtime()->InEntry()) {
        DestroyScriptObjectNow(world, object);
        return;
    }

    // 스크립트 호출 안이면 Disable·Destroy를 부를 수 없다(통로가 거부한다). 대기 중 비동기는 지금
    // 취소하고(so-D5 — 같은 진입이 그 객체의 정지 실행을 재개하지 않게, 지금 조각은 남는다)
    // 나머지는 호출이 끝날 때까지 루트로 고정해 미룬다(그동안 객체는 산다).
    CancelPendingScriptCalls(object);
    auto pinned = world.Objects().TryPin<Object>(world.Access(), object);
    if (!pinned) {
        Log::Warning(LogScriptWorld,
                     "World {World} could not hold script object #{Slot} until the script call "
                     "ends ({Error}); it is dropped without its Disable and Destroy hooks",
                     world.Name(), object.slot, ErrorCodeName(pinned.Error()));
        DropScriptObject(world, object);
        return;
    }

    // 목록 용량은 표 용량 이상이고 목록 항목은 표의 queued 항목뿐이다(표에서 빼는 길이 목록에서도
    // 뺀다 — ForgetScriptObject).
    if (auto pushed = deferredDestroys_.TryPushBack(object); !pushed) {
        platform::Fatal("ScriptWorldSubsystem lost the reserved deferred destroy slot");
    }

    state->pin = Move(pinned.Value());
    state->queued = true;
}

void ScriptWorldSubsystem::CancelPendingScriptCalls(ObjectHandle object) noexcept {
    auto cancelled = session_->Runtime()->CancelPendingCalls(object);
    if (!cancelled) {
        Log::Warning(LogScriptWorld,
                     "World {World} could not cancel the pending script calls of object #{Slot} "
                     "({Error})",
                     world_->Name(), object.slot, ErrorCodeName(cancelled.Error()));
    }
}

Result<void> ScriptWorldSubsystem::ReserveScriptObject(World& world) noexcept {
    if (scriptObjects_.Size() == scriptObjects_.Capacity()) {
        // 소유자가 파괴 없이 놓아 회수된 객체의 항목을 걸러 낸다(so-D7). 미룬 항목은 루트라 보통
        // 남지만 남이 파괴했으면 함께 뺀다.
        const ObjectAccessContext access = world.Access();
        for (usize at = scriptObjects_.Size(); at > 0; --at) {
            const ObjectHandle object = scriptObjects_[at - 1].object;
            auto outer = world.Objects().GetOuter(access, object);
            if (!outer && IsGone(outer.Error())) {
                ForgetScriptObject(object);
            }
        }
    }

    const usize required = scriptObjects_.Size() + 1;
    if (auto grown = scriptObjects_.TryEnsureCapacity(required); !grown) {
        return grown;
    }

    if (auto indexed = scriptObjectIndex_.Reserve(required); !indexed) {
        return indexed;
    }

    return deferredDestroys_.TryEnsureCapacity(scriptObjects_.Capacity());
}

Result<void> ScriptWorldSubsystem::TrackScriptObject(ObjectHandle object) noexcept {
    ScriptObjectState state;
    state.object = object;
    // 표 자리는 ReserveScriptObject가 잡았다.
    if (auto pushed = scriptObjects_.TryPushBack(Move(state)); !pushed) {
        platform::Fatal("ScriptWorldSubsystem lost the reserved script object slot");
    }

    // 색인은 삭제 칸 정리로 다시 할당할 수 있다: 실패하면 방금 넣은 끝 원소를 뺀다.
    auto inserted =
        scriptObjectIndex_.Insert(object, static_cast<uint32>(scriptObjects_.Size() - 1));
    if (!inserted) {
        static_cast<void>(scriptObjects_.TryPopBack());
        return Result<void>::Failure(inserted.Error());
    }

    return Result<void>::Success();
}

ScriptWorldSubsystem::ScriptObjectState*
ScriptWorldSubsystem::FindScriptObject(ObjectHandle object) noexcept {
    const uint32* at = scriptObjectIndex_.Find(object);
    return at != nullptr ? &scriptObjects_[*at] : nullptr;
}

void ScriptWorldSubsystem::ForgetScriptObject(ObjectHandle object) noexcept {
    const uint32* found = scriptObjectIndex_.Find(object);
    if (found == nullptr) {
        return;
    }

    // 끝 원소를 빈자리로 옮긴다(할당 없음 — 표 순서는 만든 순과 달라질 수 있다, so-D6).
    const uint32 at = *found;
    const uint32 last = static_cast<uint32>(scriptObjects_.Size() - 1);
    static_cast<void>(scriptObjectIndex_.Erase(object));
    if (at != last) {
        scriptObjects_[at] = Move(scriptObjects_[last]);
        *scriptObjectIndex_.Find(scriptObjects_[at].object) = at;
    }

    static_cast<void>(scriptObjects_.TryPopBack());
    // 미룬 목록의 그 항목도 뺀다(목록 항목은 표의 queued 항목뿐이다).
    for (usize index = 0; index < deferredDestroys_.Size(); ++index) {
        if (deferredDestroys_[index] == object) {
            static_cast<void>(deferredDestroys_.TryRemoveAt(index));
            break;
        }
    }
}

uint32 ScriptWorldSubsystem::ScriptRevision() const noexcept {
    return session_->Runtime()->ReloadCount() + 1;
}

bool ScriptWorldSubsystem::IsScriptObjectIsolated(ObjectHandle object) const noexcept {
    return session_->Runtime()->RefusesCalls(object);
}

void ScriptWorldSubsystem::OnSavedValuesRestored(ObjectHandle object) noexcept {
    ScriptRuntime* const runtime = session_ != nullptr ? session_->Runtime() : nullptr;
    if (runtime == nullptr) {
        return;
    }

    if (auto clamped = runtime->ClampEditRanges(object); !clamped) {
        Log::Error(LogScriptWorld,
                   "The saved values of object #{Slot} could not be moved into their '@edit' "
                   "ranges ({Error})",
                   object.slot, ErrorCodeName(clamped.Error()));
    }
}

bool ScriptWorldSubsystem::MaySaveWithWorld(ObjectHandle object) const noexcept {
    auto type = world_->Objects().AcquireType(world_->Access(), object);
    if (!type) {
        return false;
    }

    const ScriptRuntime& runtime = *session_->Runtime();
    const StringView module = runtime.ClassModule(type.Value().Schema().id);
    return module.IsEmpty() || runtime.ModuleStanding(module) == ScriptModuleStanding::Game;
}

Result<usize> ScriptWorldSubsystem::EndModuleInstances(Span<const StringView> modules) noexcept {
    using Out = Result<usize>;
    const auto collect = [modules](const ScriptRuntime& runtime,
                                   Array<ObjectHandle>& out) noexcept -> Result<void> {
        out.Clear();
        for (const StringView module : modules) {
            if (auto listed = runtime.ModuleInstances(module, out); !listed) {
                return listed;
            }
        }

        return Result<void>::Success();
    };

    ScriptRuntime* runtime = session_ != nullptr ? session_->Runtime() : nullptr;
    if (runtime == nullptr) {
        return Out::Failure(ErrorCode::NotReady);
    }

    if (runtime->InEntry()) {
        return Out::Failure(ErrorCode::Busy);
    }

    World& world = *world_;
    // 프레임 사이에 부르므로 World가 연 접근 구간이 없다.
    ObjectAccessScope scope(world.Access());
    Array<ObjectHandle> instances(allocator_);
    if (auto listed = collect(*runtime, instances); !listed) {
        return Out::Failure(listed.Error());
    }

    // Actor와 Component의 정리는 World의 다음 정리 지점이다. 그때까지 서비스와 스크립트 객체는 산다
    // (그 정리 hook이 쓸 수 있다).
    bool placed = false;
    for (const ObjectHandle instance : instances) {
        const ObjectHandle actor = world.GetOwningActor(instance);
        if (actor.IsNull()) {
            continue;
        }

        placed = true;
        auto requested =
            actor == instance ? world.DestroyActor(instance) : world.DestroyComponent(instance);
        if (!requested && !IsGone(requested.Error())) {
            Log::Warning(LogScriptWorld,
                         "World {World} could not destroy object #{Slot} of a module that is being "
                         "unloaded ({Error})",
                         world.Name(), instance.slot, ErrorCodeName(requested.Error()));
        }
    }

    if (placed) {
        return Out::Success(instances.Size());
    }

    for (const ObjectHandle instance : instances) {
        // 추적하지 않는 객체면 할 일이 없다.
        DestroyScriptObjectNow(world, instance);
    }

    EndServices(world, instances.View());
    if (auto listed = collect(*runtime, instances); !listed) {
        return Out::Failure(listed.Error());
    }

    return Out::Success(instances.Size());
}

Result<uint64> ScriptWorldSubsystem::BeginCreation() noexcept {
    ScriptRuntime* const runtime = session_ != nullptr ? session_->Runtime() : nullptr;
    return runtime != nullptr ? runtime->BeginEngineSpawn()
                              : Result<uint64>::Success(ScriptRuntime::NoSpawnScope);
}

void ScriptWorldSubsystem::EndCreation(uint64 creation) noexcept {
    ScriptRuntime* const runtime = session_ != nullptr ? session_->Runtime() : nullptr;
    if (runtime == nullptr || creation == ScriptRuntime::NoSpawnScope) {
        return;
    }

    if (auto ended = runtime->EndSpawnScope(creation); !ended) {
        // 범위는 짝을 맞춰 열고 닫았다: 실패는 runtime 계약 위반이다.
        Log::Error(LogScriptWorld,
                   "World {World} could not close the spawn scope of a creation "
                   "({Error})",
                   world_->Name(), ErrorCodeName(ended.Error()));
    }
}

void ScriptWorldSubsystem::DropScriptObject(World& world, ObjectHandle object) noexcept {
    auto requested = world.Objects().RequestDestroy(world.Access(), object);
    if (!requested && !IsGone(requested.Error())) {
        Log::Warning(LogScriptWorld,
                     "World {World} could not destroy script object #{Slot} ({Error})",
                     world.Name(), object.slot, ErrorCodeName(requested.Error()));
    }

    // 파괴 요청 뒤 루트(미룬 파괴의 pin)를 놓는다.
    ForgetScriptObject(object);
}

void ScriptWorldSubsystem::DestroyScriptObjectNow(World& world, ObjectHandle object) noexcept {
    ScriptObjectState* state = FindScriptObject(object);
    if (state == nullptr) {
        return;
    }

    // hook은 오류여도 계속한다(파괴는 끝난다 — 원인은 RunObjectHook의 Warning).
    if (state->enabled) {
        state->enabled = false;
        static_cast<void>(RunObjectHook(
            world, object, detail::ServiceCall(world, ExternalLifecycleHook::Disable)));
    }

    // Destroy가 instance를 떼며 정지 실행을 취소한다(so-D5 — S3를 따로 부르지 않는다).
    ExternalLifecycleCall destroy = detail::ServiceCall(world, ExternalLifecycleHook::Destroy);
    destroy.endReason = ExternalEndReason::Destroyed;
    static_cast<void>(RunObjectHook(world, object, destroy));
    DropScriptObject(world, object);
}

Result<ExternalLifecycleOutcome>
ScriptWorldSubsystem::RunObjectHook(World& world, ObjectHandle object,
                                    const ExternalLifecycleCall& call) noexcept {
    using Out = Result<ExternalLifecycleOutcome>;
    const RuntimeExternalInstanceOps* ops = nullptr;
    StringView name;
    {
        auto borrowed = world.Objects().Resolve<Object>(world.Access(), object);
        auto pointer =
            borrowed ? borrowed.Value().Get() : Result<Object*>::Failure(borrowed.Error());
        if (!pointer) {
            // 회수·파괴된 객체(소유자가 놓음 — so-D7)는 부를 hook이 없다.
            if (!IsGone(pointer.Error())) {
                Log::Warning(LogScriptWorld,
                             "World {World} could not reach script object #{Slot} for its {Hook} "
                             "hook ({Error})",
                             world.Name(), object.slot, detail::ServiceHookName(call.hook),
                             ErrorCodeName(pointer.Error()));
            }

            return Out::Failure(pointer.Error());
        }

        // 함수표는 타입 레코드에 있고 그 타입의 객체가 사는 동안 해제되지 않는다(R2 뒤에도 부를
        // 때마다 지금 revision을 읽는다 — so-D7).
        const TypeLease type = pointer.Value()->GetType();
        ops = &type.Ops().externalInstance;
        const TypeSchema& schema = type.Schema();
        name = StringView(schema.name.Data(), schema.name.Size());
    }

    if (ops->lifecycle == nullptr ||
        (ops->lifecycleHooks & ExternalLifecycleHookBit(call.hook)) == 0) {
        return Out::Success(ExternalLifecycleOutcome::Done);
    }

    // Borrow 밖에서 부른다(hook이 Registry·엔진 API를 부를 수 있다).
    auto ran = ops->lifecycle(*ops, object, call);
    if (!ran) {
        Log::Warning(LogScriptWorld,
                     "World {World} script object {Class} could not run its {Hook} hook ({Error})",
                     world.Name(), name, detail::ServiceHookName(call.hook),
                     ErrorCodeName(ran.Error()));
    }

    return ran;
}

void ScriptWorldSubsystem::EndScriptObjects(World& world) noexcept {
    // 끝낸 뒤에는 만들기·파괴가 host 없는 World 경로다(so-D6). 다른 host는 건드리지 않는다.
    if (world.ScriptObjects() == this) {
        static_cast<void>(world.SetScriptObjectHost(nullptr));
    }

    if (session_ != nullptr) {
        session_->SetEntryEndWork(nullptr, nullptr);
    }

    // 모두 끈 뒤 모두 정리한다(표의 역순 — 표 순서는 so-D6).
    for (usize at = scriptObjects_.Size(); at > 0; --at) {
        ScriptObjectState& state = scriptObjects_[at - 1];
        if (state.enabled) {
            state.enabled = false;
            static_cast<void>(RunObjectHook(
                world, state.object, detail::ServiceCall(world, ExternalLifecycleHook::Disable)));
        }
    }

    ExternalLifecycleCall destroy = detail::ServiceCall(world, ExternalLifecycleHook::Destroy);
    destroy.endReason = world.Kind() == WorldKind::Tryout ? ExternalEndReason::TryoutEnded
                                                          : ExternalEndReason::Quit;
    for (usize at = scriptObjects_.Size(); at > 0; --at) {
        static_cast<void>(RunObjectHook(world, scriptObjects_[at - 1].object, destroy));
    }

    // 미룬 파괴는 요청대로 파괴까지 한다. 나머지는 소유자가 쥔 채 남는다(instance는 떨어졌다).
    for (const ScriptObjectState& state : scriptObjects_) {
        if (!state.queued) {
            continue;
        }

        auto requested = world.Objects().RequestDestroy(world.Access(), state.object);
        if (!requested && !IsGone(requested.Error())) {
            Log::Warning(LogScriptWorld,
                         "World {World} could not destroy script object #{Slot} at its end "
                         "({Error})",
                         world.Name(), state.object.slot, ErrorCodeName(requested.Error()));
        }
    }

    scriptObjects_.Clear();
    scriptObjectIndex_.Clear();
    deferredDestroys_.Clear();
}

void ScriptWorldSubsystem::ApplyDeferredDestroys(void* user) noexcept {
    auto* self = static_cast<ScriptWorldSubsystem*>(user);
    if (self->applyingDestroys_ || self->world_ == nullptr || self->deferredDestroys_.IsEmpty()) {
        return;
    }

    // 요청 순으로 앞에서 꺼낸다: hook 안에서 새로 미룬 요청은 같은 루프가 이어 받는다(그 진입 끝의
    // 호출은 위에서 돌아간다).
    self->applyingDestroys_ = true;
    while (!self->deferredDestroys_.IsEmpty()) {
        const ObjectHandle object = self->deferredDestroys_[0];
        // 앞 원소 빼기는 할당하지 않는다.
        static_cast<void>(self->deferredDestroys_.TryRemoveAt(0));
        self->DestroyScriptObjectNow(*self->world_, object);
    }

    self->applyingDestroys_ = false;
}

} // namespace rocks

// 소유 계층 Sparks 묶음(Docs/Design/ScriptRuntime/11-EI3-Plan.ko.md 14절 EI3b1c).
#include "ScriptWorldLog.h"

#include <Platform/Fatal.h>
#include <ScriptWorld/ScriptSession.h>
#include <World/Actor.generated.h>
#include <World/Physics/HitResult.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/World.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::ScriptSession)

namespace rocks {

ScriptSession::ScriptSession(Allocator& allocator) noexcept
    : allocator_(&allocator), modules_(allocator) {
}

ScriptSession::~ScriptSession() noexcept {
    if (runtime_) {
        Log::Error(LogScriptWorld,
                   "Script session destroyed while bound to a World; call EndWorld after "
                   "World::Shutdown first");
        platform::Fatal("Script session destroyed while bound to a World");
    }
}

Result<void> ScriptSession::Register(const sparks::BytecodeModule& module,
                                     StringBuilderBase& reason) noexcept {
    auto linked = runtime_->AddModule(module, reason);
    if (!linked) {
        return Result<void>::Failure(linked.Error());
    }

    auto registered = runtime_->RegisterClasses(*linked.Value(), reason);
    if (!registered) {
        // runtime은 링크를 되돌리지 않는다 — 모듈은 이 runtime이 끝날 때까지 남는다(session
        // 목록에는 넣지 않는다).
        Log::Warning(LogScriptWorld,
                     "Sparks module classes could not be registered ({Error}); the linked module "
                     "stays in the runtime until EndWorld: {Reason}",
                     ErrorCodeName(registered.Error()), reason.View());
    }

    return registered;
}

Result<void> ScriptSession::AddModule(const sparks::BytecodeModule& module,
                                      StringBuilderBase& reason) noexcept {
    if (runtime_ && runtime_->InEntry()) {
        reason.Append("modules cannot be added inside a script lifecycle entry");
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    // 자리를 먼저 잡는다(등록한 뒤 목록에 넣지 못하는 일이 없게).
    if (auto reserved = modules_.TryReserve(modules_.Size() + 1); !reserved) {
        return reserved;
    }

    if (runtime_) {
        if (auto registered = Register(module, reason); !registered) {
            return registered;
        }
    }

    return modules_.TryPushBack(&module);
}

Result<void> ScriptSession::BindWorld(World& world, StringBuilderBase& reason) noexcept {
    if (runtime_) {
        Log::Error(LogScriptWorld,
                   "Script session is already bound to World {Bound}; it cannot also bind World "
                   "{World} (one World per session until travel support)",
                   world_->Name(), world.Name());
        reason.Append("the script session is already bound to a World");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto created = UniquePtr<ScriptRuntime>::TryMake(*allocator_, *allocator_, world.Objects(),
                                                     world.Access());
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    runtime_ = Move(created.Value());
    // Actor 물리 이벤트는 링크가 보므로 모듈 등록보다 먼저 정의한다(15-EI3f 19.14절 f3e-D5).
    if (auto defined = DefineActorEvents(); !defined) {
        runtime_.Reset();
        reason.Append("the Actor physics events could not be defined");
        return defined;
    }

    for (const sparks::BytecodeModule* module : modules_) {
        auto registered = Register(*module, reason);
        if (registered) {
            continue;
        }

        // 아직 객체가 없으므로 해제는 성공해야 한다. 실패하면 runtime을 소멸할 수 없어 묶음으로
        // 남긴다(EndWorld가 다시 해제한다).
        if (auto unregistered = runtime_->UnregisterClasses(); !unregistered) {
            Log::Error(LogScriptWorld,
                       "Script session could not roll back the classes of a failed bind ({Error}); "
                       "it stays bound to World {World} until EndWorld",
                       ErrorCodeName(unregistered.Error()), world.Name());
            world_ = &world;
            return registered;
        }

        runtime_.Reset();
        return registered;
    }

    runtime_->SetStartObserver(&OnStartCompleted, &world);
    // Tick 계열 fault·격리는 그 객체의 외부 Tick 등록을 뺀다(EI3b2 D5 — C++ Tick은 남는다).
    runtime_->SetTickStopObserver(&OnTicksStopped, &world);
    // 스크립트 진입 안 파괴·활성 전환은 스크립트 단계 끝에 적용되고, 적용된 파괴 대기는 스크립트가
    // null로 읽는다(EI3b2 D2·D4 — EngineRuntime 7.4절 ERD104).
    runtime_->SetEntryBoundary(&OnEntryBegin, &OnEntryEnd, &world);
    runtime_->Host().SetPendingDestroyQuery(&QueryPendingDestroy, &world);
    runtime_->Host().SetLifetimeBundleQuery(&QueryOwningActor, &world);
    world_ = &world;
    return Result<void>::Success();
}

Result<void> ScriptSession::DefineActorEvents() noexcept {
    const TypeId actor = ObjectTypeIdOf<Actor>();
    const ScriptHostEventParameter trigger[] = {
        {ScriptHostEventArgument::Object, actor},
        {ScriptHostEventArgument::Object, ObjectTypeIdOf<PrimitiveComponent>()}};
    const ScriptHostEventParameter collision[] = {
        {ScriptHostEventArgument::Object, actor},
        {ScriptHostEventArgument::Struct, TypeIdOf<HitResult>()}};
    // ScriptPhysicsHook 순서다(ActorPhysicsEvent가 hook 값으로 찾는다).
    const ScriptHostEventDesc events[actor_physics_events::Count] = {
        {actor, actor_physics_events::TriggerEnteredId, "TriggerEntered", trigger},
        {actor, actor_physics_events::TriggerExitedId, "TriggerExited", trigger},
        {actor, actor_physics_events::CollisionEnteredId, "CollisionEntered", collision},
        {actor, actor_physics_events::CollisionExitedId, "CollisionExited", collision}};
    for (uint32 at = 0; at < actor_physics_events::Count; ++at) {
        auto defined = runtime_->DefineHostEvent(events[at]);
        if (!defined) {
            return Result<void>::Failure(defined.Error()); // 원인은 host 로그
        }

        actorEvents_[at] = defined.Value();
    }

    return Result<void>::Success();
}

Result<void> ScriptSession::EndWorld(World& world) noexcept {
    if (world_ != &world) {
        Log::Error(LogScriptWorld,
                   "Script session EndWorld got World {World}, which is not the bound World",
                   world.Name());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (world.State() != WorldState::Destroyed) {
        Log::Error(LogScriptWorld,
                   "Script session EndWorld called before World {World} finished Shutdown; its "
                   "registry is still open",
                   world.Name());
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    // World가 끝나 엔진 객체가 없으니 붙은 instance가 남았으면 bridge 버그다: 알리고 hook 없이
    // 뗀 뒤 잇는다(EI3b2 D6 — 순서: session 닫기 → 클래스 해제 → 콜백 해제 → runtime 소멸).
    auto closed = runtime_->CloseSession();
    if (!closed) {
        Log::Error(LogScriptWorld,
                   "Script session could not close the script runtime of World {World} ({Error}); "
                   "it stays bound",
                   world.Name(), ErrorCodeName(closed.Error()));
        return Result<void>::Failure(closed.Error());
    }

    if (closed.Value() != 0) {
        Log::Error(LogScriptWorld,
                   "Script session of World {World} still had {Count} script instances attached "
                   "after the World ended; they were detached without hooks ({Code})",
                   world.Name(), closed.Value(), DiagScriptInstancesLeftAtEndWorld);
    }

    if (auto unregistered = runtime_->UnregisterClasses(); !unregistered) {
        Log::Error(LogScriptWorld,
                   "Script session could not unregister the script classes of World {World} "
                   "({Error}); it stays bound",
                   world.Name(), ErrorCodeName(unregistered.Error()));
        return unregistered;
    }

    // World를 가리키는 콜백을 먼저 푼다(runtime 소멸 전 — D6 순서).
    runtime_->SetEntryBoundary(nullptr, nullptr, nullptr);
    runtime_->Host().SetPendingDestroyQuery(nullptr, nullptr);
    runtime_->Host().SetLifetimeBundleQuery(nullptr, nullptr);
    runtime_->SetStartObserver(nullptr, nullptr);
    runtime_->SetTickStopObserver(nullptr, nullptr);
    runtime_.Reset();
    world_ = nullptr;
    return Result<void>::Success();
}

void ScriptSession::OnStartCompleted(void* user, ObjectHandle handle) noexcept {
    World& world = *static_cast<World*>(user);
    // 파괴 대기·회수는 성공이다(World 계약 — Shutdown 정리 hook 중이어도). 그 밖은 bridge
    // 버그이거나 다른 World의 handle이다.
    if (auto completed = world.CompleteExternalStart(handle); !completed) {
        Log::Error(LogScriptWorld,
                   "World {World} refused the completed script Start of slot {Slot}: {Error}",
                   world.Name(), handle.slot, ErrorCodeName(completed.Error()));
    }
}

void ScriptSession::OnTicksStopped(void* user, ObjectHandle handle) noexcept {
    World& world = *static_cast<World*>(user);
    // 이미 파괴·회수된 객체는 멈출 Tick이 없다. 그 밖은 bridge 버그이거나 다른 World의 handle이다.
    auto stopped = world.StopExternalTicks(handle);
    if (!stopped && stopped.Error() != ErrorCode::StaleHandle &&
        stopped.Error() != ErrorCode::Destroyed) {
        Log::Warning(LogScriptWorld,
                     "World {World} could not stop the script ticks of slot {Slot}: {Error}",
                     world.Name(), handle.slot, ErrorCodeName(stopped.Error()));
    }
}

void ScriptSession::OnEntryBegin(void* user) noexcept {
    static_cast<World*>(user)->BeginScriptEntry();
}

void ScriptSession::OnEntryEnd(void* user) noexcept {
    static_cast<World*>(user)->EndScriptEntry();
}

bool ScriptSession::QueryPendingDestroy(void* user, ObjectHandle object) noexcept {
    return static_cast<const World*>(user)->IsPendingDestroy(object);
}

ObjectHandle ScriptSession::QueryOwningActor(void* user, ObjectHandle object) noexcept {
    return static_cast<const World*>(user)->GetOwningActor(object);
}

} // namespace rocks

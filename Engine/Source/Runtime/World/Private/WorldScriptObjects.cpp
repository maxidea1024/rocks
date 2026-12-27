#include <World/ScriptObjectHost.h>
#include <World/World.h>
#include <World/WorldLog.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Object/EditorScriptScope.h>
#include <Object/ObjectAccessContext.h>

namespace rocks {

// --- 스크립트 객체 host 접점(Docs/Design/ScriptRuntime/46-ScriptObjects.ko.md 33.12절 so-D2) ---

Result<void> World::SetScriptObjectHost(ScriptObjectHost* host) noexcept {
    if (host != nullptr && scriptObjectHost_ != nullptr && scriptObjectHost_ != host) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    scriptObjectHost_ = host;
    return Result<void>::Success();
}

Result<void> World::CheckEditorButtonChange(StringView request) noexcept {
    if (!objects_.ObservesEditorWrites()) {
        return Result<void>::Success();
    }

    LogContextScope context("World", Name());
    Log::Error(LogWorld,
               "{Request} was refused: code run by an editor button cannot create, destroy or "
               "adopt objects because undo could not restore them",
               request);
    return EditorScriptScope::RefuseChange(objects_, ErrorCode::Unsupported);
}

Result<RootRef<Object>> World::CreateScriptObject(TypeId type, ObjectHandle outer,
                                                  const ScriptObjectPrepare& prepare) noexcept {
    if (scriptObjectHost_ == nullptr) {
        return Result<RootRef<Object>>::Failure(ErrorCode::Unsupported);
    }

    if (auto allowed = CheckEditorButtonChange("Creating a script object"); !allowed) {
        return Result<RootRef<Object>>::Failure(allowed.Error());
    }

    // 부르는 쪽이 다른 Registry의 문맥(엔진 프레임, 에셋 객체)에 있을 수 있다.
    ObjectAccessScope scope(Access());
    return scriptObjectHost_->CreateScriptObject(type, outer, prepare);
}

void World::DestroyScriptObject(ObjectHandle object) noexcept {
    if (object.IsNull()) {
        return;
    }

    if (auto allowed = CheckEditorButtonChange("Destroying a script object"); !allowed) {
        return;
    }

    ObjectAccessScope scope(Access());
    if (scriptObjectHost_ != nullptr) {
        scriptObjectHost_->DestroyScriptObject(object);
        return;
    }

    // Actor·Component는 World 자기 파괴 경로(DestroyActor 등)가 끝낸다: 여기서 hook 없이 파괴하면
    // 레코드가 남는다.
    const ComponentRecord* component = componentRecords_.Find(object.slot);
    if (FindActorRecord(object) != nullptr ||
        (component != nullptr && component->component == object)) {
        LogContextScope context("World", Name());
        Log::Warning(LogWorld,
                     "World could not destroy object #{Slot} as a script object: it is an Actor or "
                     "a Component",
                     object.slot);
        return;
    }

    // session이 끝난 World의 스크립트 객체는 instance가 이미 떨어졌다(so-D6): 객체만 파괴한다.
    auto requested = Objects().RequestDestroy(Access(), object);
    if (requested || requested.Error() == ErrorCode::StaleHandle ||
        requested.Error() == ErrorCode::Destroyed) {
        return;
    }

    LogContextScope context("World", Name());
    Log::Warning(LogWorld, "World could not destroy script object #{Slot}: {Error}", object.slot,
                 ErrorCodeName(requested.Error()));
}

void World::CancelPendingScriptCalls(ObjectHandle object) noexcept {
    if (scriptObjectHost_ != nullptr) {
        ObjectAccessScope scope(Access());
        scriptObjectHost_->CancelPendingScriptCalls(object);
    }
}

uint32 World::ScriptRevision() const noexcept {
    return scriptObjectHost_ != nullptr ? scriptObjectHost_->ScriptRevision() : 0;
}

bool World::IsScriptObjectIsolated(ObjectHandle object) const noexcept {
    return scriptObjectHost_ != nullptr && scriptObjectHost_->IsScriptObjectIsolated(object);
}

} // namespace rocks

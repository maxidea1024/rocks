#include <ScriptRuntime/ScriptRuntime.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Object/FieldNotifications.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>
#include "ScriptClasses.h"

// Sparks 실행 묶음(host·모듈·session·등록한 클래스)이다(Docs/Design/ScriptRuntime.ko.md SR-D2·4절
// EI2b·10절 EI2d2).
namespace rocks {

namespace {

constexpr LogCategory LogScriptRuntime{"ScriptRuntime"};

// 통지 단계에서 정상으로 건너뛰는 오류다(그 사이 파괴 요청·회수된 객체).
bool GoneOrDestroyed(ErrorCode error) noexcept {
    return error == ErrorCode::Destroyed || error == ErrorCode::StaleHandle;
}

} // namespace

ScriptRuntime::ScriptRuntime(Allocator& allocator, ObjectRegistry& registry,
                             const ObjectAccessContext& access) noexcept
    : allocator_(&allocator), host_(allocator, registry, access), modules_(allocator),
      classes_(allocator), instances_(allocator), dirty_(allocator), session_(allocator, &host_) {
    host_.SetFieldWriteSink(&ScriptRuntime::OnScriptFieldWritten, this);
}

ScriptRuntime::~ScriptRuntime() noexcept {
    // 종료 순서(SR-D2): 스크립트 클래스 객체를 먼저 회수해 release가 instance를 떼고, 등록한 타입을
    // 해제해야 한다. 남은 instance는 엔진 객체 쪽 attach 표지가, 남은 등록은 타입 함수표가 해제된
    // 문맥을 가리킨다.
    if (session_.AttachedCount() != 0) {
        platform::Fatal("ScriptRuntime destroyed while script instances are attached");
    }

    if (!classes_.IsEmpty()) {
        platform::Fatal("ScriptRuntime destroyed while Sparks classes are registered");
    }

    // session(마지막 멤버)이 먼저 소멸하고 모듈은 그 뒤에 놓인다.
}

Result<const sparks::VmLinkedModule*> ScriptRuntime::AddModule(const sparks::BytecodeModule& module,
                                                               StringBuilderBase& reason) noexcept {
    using Out = Result<const sparks::VmLinkedModule*>;
    auto linked = UniquePtr<sparks::VmLinkedModule>::TryMake(*allocator_, *allocator_);
    if (!linked) {
        return Out::Failure(linked.Error());
    }

    // 실패하면 이 모듈이 더한 host 묶음과 클래스 ID를 되돌린다.
    const usize bindings = host_.BindingCount();
    const usize scriptClasses = host_.ScriptClassCount();
    const auto fail = [&](ErrorCode error) noexcept {
        host_.TruncateBindings(bindings);
        host_.TruncateScriptClasses(scriptClasses);
        return Out::Failure(error);
    };
    if (auto known = host_.AddScriptClasses(module); !known) {
        return fail(known.Error());
    }

    if (auto bound = sparks::LinkModule(module, &host_, *linked.Value(), reason); !bound) {
        return fail(bound.Error());
    }

    if (auto reserved = modules_.TryReserve(modules_.Size() + 1); !reserved) {
        return fail(reserved.Error());
    }

    // 새 모듈의 다른 모듈 참조만 새 모듈과 지금까지의 모듈 안에서 푼다(앞선 모듈은 바꾸지 않는다 —
    // 실패한 새 모듈을 놓아도 그것을 가리키는 import가 남지 않는다).
    Array<const sparks::VmLinkedModule*> targets(*allocator_);
    if (auto reserved = targets.TryReserve(modules_.Size()); !reserved) {
        return fail(reserved.Error());
    }

    for (const UniquePtr<sparks::VmLinkedModule>& existing : modules_) {
        static_cast<void>(targets.TryPushBack(existing.Get()));
    }

    sparks::VmLinkedModule* const fresh[] = {linked.Value().Get()};
    if (auto resolved = sparks::LinkImports(fresh, targets.View(), reason); !resolved) {
        return fail(resolved.Error());
    }

    if (auto added = session_.AddModule(*linked.Value()); !added) {
        return fail(added.Error());
    }

    const sparks::VmLinkedModule* result = linked.Value().Get();
    static_cast<void>(modules_.TryPushBack(Move(linked.Value())));
    return Out::Success(result);
}

Result<sparks::VmCallResult> ScriptRuntime::Initialize(ObjectHandle handle) noexcept {
    using Out = Result<sparks::VmCallResult>;
    auto encoded = host_.ToVm(handle);
    if (!encoded) {
        return Out::Failure(encoded.Error());
    }

    const InstanceState* state = instances_.Find(encoded.Value());
    if (state == nullptr) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // 캡처한 클래스는 attach가 이미 초기값을 채웠다(SR-D10).
    if (state->record->captured) {
        return Out::Success(sparks::VmCallResult{});
    }

    return session_.RunInit(session_.Find(encoded.Value()));
}

void ScriptRuntime::OnScriptFieldWritten(void* context, uint64 handle, Guid fieldId) noexcept {
    // VM SETF 안이다: 표지만 켠다(자리는 attach가 잡았다 — 할당·재진입 없음, SR-D7).
    ScriptRuntime& runtime = *static_cast<ScriptRuntime*>(context);
    InstanceState* state = runtime.instances_.Find(handle);
    if (state == nullptr) {
        return;
    }

    bool seen = false;
    for (const Guid& id : state->dirty) {
        seen = seen || id == fieldId;
    }

    // 자리는 attach가 사슬 필드 수·instance 수만큼 잡았다 — 넘치면 가정이 깨진 것이라 원인을
    // 남긴다(조용히 버리지 않는다).
    if (!seen) {
        if (state->dirty.Size() < state->dirty.Capacity()) {
            static_cast<void>(state->dirty.TryPushBack(fieldId));
        } else {
            Log::Error(LogScriptRuntime,
                       "Script field write notification dropped: more written fields than the "
                       "class declares");
        }
    }

    if (!state->queued) {
        if (runtime.dirty_.Size() < runtime.dirty_.Capacity()) {
            static_cast<void>(runtime.dirty_.TryPushBack(handle));
            state->queued = true;
        } else {
            Log::Error(LogScriptRuntime,
                       "Script field write notification dropped: the pending list is full");
        }
    }
}

void ScriptRuntime::FlushFieldWrites() noexcept {
    if (dirty_.IsEmpty()) {
        return;
    }

    ObjectRegistry& registry = host_.Registry();
    const ObjectAccessContext& access = host_.Access();
    // 한 객체의 여러 필드 변경을 한 번씩 모아 낸다(CN-D10). 묶음을 열지 못하면 바로 낸다.
    auto group = registry.BeginNotifyGroup(access);
    const auto report = [&](const char* what, ErrorCode error) noexcept {
        if (!GoneOrDestroyed(error)) {
            Log::Error(LogScriptRuntime, "Script field write {What} failed: {Error}",
                       StringView(what), ErrorCodeName(error));
        }
    };
    for (const uint64 handle : dirty_) {
        InstanceState* state = instances_.Find(handle);
        if (state == nullptr) {
            continue;
        }

        const ObjectHandle object = host_.FromVm(handle);
        if (auto marked = registry.MarkExternalWrite(access, object); !marked) {
            report("mark", marked.Error());
        }

        for (const Guid& id : state->dirty) {
            if (auto notified = registry.NotifyIfTarget(access, object, id); !notified) {
                report("notification", notified.Error());
            }
        }

        state->dirty.Clear();
        state->queued = false;
    }

    dirty_.Clear();
    if (group) {
        group.Value().End();
    }
}

} // namespace rocks

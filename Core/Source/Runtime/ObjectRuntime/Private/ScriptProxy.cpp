#include <Object/ScriptProxy.h>

#include <Core/Diagnostics/Log.h>
#include <Object/Object.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>

#include "ObjectRegistryInternal.h"

// Sparks 재정의 대리의 dispatch 진입점이다(Docs/Design/ScriptRuntime/40-EI10-Plan.ko.md 33.6절
// a-D6). 슬롯은 소유 스레드에서만 바뀌므로 소유 스레드의 조회는 잠금을 잡지 않는다(FindSlot과
// 같다 — TypeRegistry 잠금도 쓰지 않는다).
namespace rocks {

namespace {

constexpr LogCategory LogScriptOverride{"Object.ScriptOverride"};

} // namespace

namespace detail {

struct ScriptObjectAccess {
    // object의 실제 타입 lease다. state는 ScriptOverrides의 판정(Registry 없음 NotOverridden·다른
    // 스레드 OffThread·준비 안 됨 NotReady — lease는 null, 그 밖은 NotOverridden에 lease)이다.
    static const TypeLease* LookupType(const Object& object, ScriptOverrideCheck& state) noexcept {
        ObjectRegistry* registry = object.registry_;
        if (registry == nullptr) {
            state = ScriptOverrideCheck::NotOverridden;
            return nullptr;
        }

        if (registry->ownerThread_ != platform::CurrentThreadId()) {
            state = ScriptOverrideCheck::OffThread;
            return nullptr;
        }

        const ObjectRegistry::Slot* slot = registry->FindSlot(object.handle_);
        const bool ready = slot != nullptr && slot->object == &object && slot->type.IsValid() &&
                           (slot->state == registry_detail::SlotState::Alive ||
                            slot->state == registry_detail::SlotState::DestroyRequested);
        if (!ready) {
            state = ScriptOverrideCheck::NotReady;
            return nullptr;
        }

        state = ScriptOverrideCheck::NotOverridden;
        return &slot->type;
    }

    // object의 실제 타입 ops다(LookupType과 같은 판정).
    static const RuntimeTypeOps* Lookup(const Object& object, ScriptOverrideCheck& state) noexcept {
        const TypeLease* type = LookupType(object, state);
        return type != nullptr ? &type->Ops() : nullptr;
    }

    static ObjectHandle Handle(const Object& object) noexcept {
        return object.handle_;
    }

    static Allocator* ValueAllocator(const Object& object) noexcept {
        return object.ValueAllocator();
    }
};

ScriptOverrideCheck ScriptOverrides(const Object& object, const Guid& functionId) noexcept {
    ScriptOverrideCheck state = ScriptOverrideCheck::NotOverridden;
    const RuntimeTypeOps* ops = ScriptObjectAccess::Lookup(object, state);
    if (ops == nullptr) {
        return state;
    }

    const RuntimeExternalInstanceOps& external = ops->externalInstance;
    return external.overrides != nullptr && external.overrides(external, functionId)
               ? ScriptOverrideCheck::Overridden
               : ScriptOverrideCheck::NotOverridden;
}

ExternalInvokeOutcome InvokeScript(const Object& object, const Guid& functionId,
                                   void* frame) noexcept {
    ScriptOverrideCheck state = ScriptOverrideCheck::NotOverridden;
    const RuntimeTypeOps* ops = ScriptObjectAccess::Lookup(object, state);
    if (ops == nullptr) {
        switch (state) {
        case ScriptOverrideCheck::OffThread:
            return ExternalInvokeOutcome{false, ErrorCode::WrongThread};
        case ScriptOverrideCheck::NotReady:
            return ExternalInvokeOutcome{false, ErrorCode::NotReady};
        case ScriptOverrideCheck::NotOverridden:
        case ScriptOverrideCheck::Overridden:
            return ExternalInvokeOutcome{false, ErrorCode::WrongContext};
        }
    }

    // host invoke 동안 슬롯 type의 externalInstance를 그대로 쥔다: 실행 중에는 reload 적용이
    // Busy라 슬롯 type이 바뀌지 않는다(40-EI10-Plan e10-D9 불변식).
    const RuntimeExternalInstanceOps& external = ops->externalInstance;
    if (external.invoke == nullptr || external.overrides == nullptr ||
        !external.overrides(external, functionId)) {
        return ExternalInvokeOutcome{false, ErrorCode::WrongContext};
    }

    return external.invoke(external, ScriptObjectAccess::Handle(object), functionId, frame);
}

bool ScriptImplementsInterface(const Object& object, TypeId interfaceType) noexcept {
    ScriptOverrideCheck state = ScriptOverrideCheck::NotOverridden;
    const TypeLease* type = ScriptObjectAccess::LookupType(object, state);
    if (type == nullptr) {
        return false;
    }

    const InterfaceImplSchema* entry = type->FindInterface(interfaceType);
    return entry != nullptr &&
           (entry->flags & static_cast<uint32>(InterfaceImplFlags::ScriptImplemented)) != 0;
}

void ReportOffThreadOverride(const char* type, const char* function, uint32& reported) noexcept {
    if (platform::AtomicExchange(&reported, 1u) != 0) {
        return;
    }

    Log::Error(LogScriptOverride,
               "A script overridable function {Type}.{Function} of a Sparks object was called off "
               "the game thread; the script override did not run",
               StringView(type), StringView(function));
}

Allocator* ObjectValueAllocator(const Object& object) noexcept {
    return ScriptObjectAccess::ValueAllocator(object);
}

} // namespace detail

ScriptOverrideCheck QueryScriptOverride(const Object& object, const Guid& functionId) noexcept {
    return detail::ScriptOverrides(object, functionId);
}

} // namespace rocks

#include "ScriptClasses.h"

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>

// Sparks 가상 호출(CALLV — `open fn`·`override fn`·Sparks interface 메서드)의 대상 고르기다
// (Docs/Design/ScriptRuntime/41-EI10b.ko.md 33.8.14). 수신자 instance의 클래스 기록부터 Sparks 기반
// 쪽으로 기록마다 자기 메서드 표를 찾는다(파생이 이긴다).
namespace rocks {

namespace detail {

namespace {

constexpr LogCategory LogScriptVirtual{"ScriptRuntime"};

// 메서드 이름이 될 수 있는 글자인지다(영문·숫자·`_`, 첫 글자는 숫자가 아님). handler(`Class.on
// Enable`)·초기화(`Class.$init`) 함수는 공백·`$`가 있어 표에 넣지 않는다(이름이 겹칠 수 없지만 표를
// 작게 둔다).
bool IsMethodName(StringView member) noexcept {
    for (usize at = 0; at < member.ByteCount(); ++at) {
        const char ch = member.Data()[at];
        const bool letter = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_';
        const bool digit = ch >= '0' && ch <= '9';
        if (!letter && !(digit && at != 0)) {
            return false;
        }
    }

    return !member.IsEmpty();
}

} // namespace

struct ScriptVirtualOps {
    // record 자기 모듈의 `<Class>.<Method>` 함수 표를 메서드 이름 순으로 둔다. 표를 만든 모듈이
    // 지금 모듈이면 그대로 쓴다(본문 reload가 module을 바꾸며 표를 비운다). 할당 실패는
    // OutOfMemory이고 표는 비어 다음에 다시 만든다. 호출 경로에서 기록을 고치므로 runtime의 VM
    // 실행이 소유 스레드 하나라는 전제다(병렬 실행이 생기면 표를 등록 때 만들어야 한다).
    static Result<void> EnsureMethods(ScriptClassRecord& record) noexcept {
        if (record.methodsModule == record.module) {
            return Result<void>::Success();
        }

        record.methods.Clear();
        record.methodsModule = nullptr;
        const sparks::BytecodeModule& module = record.module->Module();
        const StringView className = record.name.View();
        const usize prefix = className.ByteCount() + 1;
        for (uint32 index = 0; index < module.functions.Size(); ++index) {
            const StringView name = module.String(module.functions[index].name);
            if (name.ByteCount() <= prefix ||
                !name.StartsWith(className, StringComparison::CaseSensitive) ||
                name.Data()[className.ByteCount()] != '.') {
                continue;
            }

            ScriptMethodEntry entry;
            entry.member = StringView(name.Data() + prefix, name.ByteCount() - prefix);
            entry.function = index;
            if (!IsMethodName(entry.member)) {
                continue;
            }

            if (auto pushed = record.methods.TryPushBack(entry); !pushed) {
                record.methods.Clear();
                return Result<void>::Failure(pushed.Error());
            }
        }

        algo::Sort(record.methods.View(),
                   [](const ScriptMethodEntry& left, const ScriptMethodEntry& right) noexcept {
                       return StringView::CompareBytes(left.member, right.member) < 0;
                   });
        record.methodsModule = record.module;
        return Result<void>::Success();
    }

    // record 표에서 member 함수 번호를 찾는다(없으면 NoBytecodeIndex).
    static uint32 FindMethod(const ScriptClassRecord& record, StringView member) noexcept {
        usize low = 0;
        usize high = record.methods.Size();
        while (low < high) {
            const usize middle = low + (high - low) / 2;
            const int order = StringView::CompareBytes(record.methods[middle].member, member);
            if (order == 0) {
                return record.methods[middle].function;
            }

            if (order < 0) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        return sparks::NoBytecodeIndex;
    }

    static sparks::VmFaultKind Resolve(ScriptRuntime& runtime, sparks::VmHostCall& call,
                                       uint64 receiver, StringView name, StringView member,
                                       sparks::VmVirtualTarget& target) noexcept {
        // 수신자는 이 runtime Registry의 객체다(VM은 다른 runtime의 handle을 들 수 없다 — 33.8.14).
        const ScriptRuntime::InstanceState* state = runtime.instances_.Find(receiver);
        if (state == nullptr || state->record == nullptr) {
            Log::Error(LogScriptVirtual,
                       "The virtual call {Call} has a receiver without a Sparks class instance in "
                       "this runtime (the object is not registered here, or its instance was "
                       "detached after a fault)",
                       name);
            return sparks::VmFaultKind::ContractViolation;
        }

        for (ScriptClassRecord* record = state->record; record != nullptr; record = record->base) {
            if (auto ensured = EnsureMethods(*record); !ensured) {
                call.Fail(ensured.Error());
                return sparks::VmFaultKind::None;
            }

            const uint32 function = FindMethod(*record, member);
            if (function != sparks::NoBytecodeIndex) {
                target.module = record->module;
                target.function = function;
                return sparks::VmFaultKind::None;
            }
        }

        Log::Error(LogScriptVirtual,
                   "Sparks class {Class} has no method {Method} for the virtual call {Call} (the "
                   "class and its script bases do not declare it)",
                   state->record->toolName.View(), member, name);
        return sparks::VmFaultKind::ContractViolation;
    }
};

sparks::VmFaultKind ResolveScriptVirtual(void* context, sparks::VmHostCall& call, uint64 receiver,
                                         StringView name, StringView member,
                                         sparks::VmVirtualTarget& target) noexcept {
    return ScriptVirtualOps::Resolve(*static_cast<ScriptRuntime*>(context), call, receiver, name,
                                     member, target);
}

ScriptClassRecord* FindScriptMethod(ScriptClassRecord& start, StringView member,
                                    uint32& function) noexcept {
    // 메서드 표(EnsureMethods)를 만들지 않고 모듈 함수 표를 훑는다: reload 확정 뒤 relink(할당
    // 없음 — 44장 d-D10)도 부른다. 같은 `<Class>.<Method>` 이름 규칙이라 결과는 표 조회와 같다.
    for (ScriptClassRecord* record = &start; record != nullptr; record = record->base) {
        const sparks::BytecodeModule& module = record->module->Module();
        const StringView className = record->name.View();
        const usize prefix = className.ByteCount() + 1;
        for (uint32 index = 0; index < module.functions.Size(); ++index) {
            const StringView name = module.String(module.functions[index].name);
            if (name.ByteCount() == prefix + member.ByteCount() &&
                name.StartsWith(className, StringComparison::CaseSensitive) &&
                name.Data()[className.ByteCount()] == '.' &&
                name.SliceBytes(prefix, member.ByteCount()) == member) {
                function = index;
                return record;
            }
        }
    }

    function = sparks::NoBytecodeIndex;
    return nullptr;
}

} // namespace detail

} // namespace rocks

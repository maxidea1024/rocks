#include "ScriptClasses.h"

#include <Core/Error.h>
#include <Core/Move.h>
#include <Object/TypeRegistry.h>
#include <ScriptRuntime/ScriptHost.h>

// Sparks 클래스의 엔진 interface 구현이다(Docs/Design/ScriptRuntime/45-EI10e.ko.md 33.11 — IF3):
// classNatives의 Interface 항목을 재정의 표(kind Interface)에 링크 대조와 함께 싣고(e-D4), 클래스
// 타입의 구현 표(TypeSchema::interfaces)에 ScriptImplemented 항목을 만든다(e-D5).
namespace rocks {

namespace detail {

namespace {

Guid InterfaceGuidOf(const sparks::BytecodeStableId& id) noexcept {
    return Guid{id.high, id.low};
}

// interface 사슬 깊이 상한이다(손상된 등록 방어 — 구현 표 상한과 같다).
constexpr usize MaxInterfaceDepth = MaxClassInterfaces;

// 거부 문구에 쓰는 interface 이름이다(등록되지 않았으면 빈 글자 — 계획이 원인을 따로 쓴다).
void AppendInterfaceName(TypeRegistry& types, TypeId interfaceType,
                         StringBuilderBase& out) noexcept {
    auto lease = types.AcquireValueType(interfaceType, TypeKind::Interface);
    if (lease) {
        out.Append(lease.Value().Name());
    } else {
        out.Append("an engine interface");
    }
}

// interfaceType 사슬의 lease를 그 interface부터 뿌리 쪽으로 chain에 둔다(Core 등록 slot 순서는
// 뿌리부터라 거꾸로 읽는다 — IR-D4). 등록되지 않은 interface는 NotFound다.
Result<void> InterfaceChain(TypeRegistry& types, TypeId interfaceType,
                            Array<TypeLease>& chain) noexcept {
    chain.Clear();
    for (TypeId at = interfaceType; at != TypeId{};) {
        if (chain.Size() >= MaxInterfaceDepth) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto lease = types.AcquireValueType(at, TypeKind::Interface);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        at = lease.Value().Schema().baseType;
        if (auto pushed = chain.TryPushBack(Move(lease.Value())); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> BuildInterfaceItems(ScriptRuntime& runtime, TypeRegistry& types,
                                 ScriptClassRecord& record, const sparks::BytecodeModule& bytecode,
                                 const sparks::BytecodeClass& entry, StringView className,
                                 StringBuilderBase& reason) noexcept {
    ScriptHost& host = runtime.Host();
    Allocator& allocator = record.overrides.GetAllocator();
    for (uint32 at = entry.firstNative; at < entry.firstNative + entry.nativeCount; ++at) {
        const sparks::BytecodeClassNative& native = bytecode.classNatives[at];
        if (native.kind != sparks::BytecodeClassNativeKind::Interface) {
            continue;
        }

        const Guid function = InterfaceGuidOf(native.function);
        const TypeId owner = InterfaceGuidOf(native.owner);
        const StringView member = bytecode.String(native.member);
        const auto refuse = [&](ErrorCode error, const char* tail, StringView detail) noexcept {
            reason.AppendFormat("Sparks class '{}' implements ", className);
            AppendInterfaceName(types, owner, reason);
            reason.AppendFormat(".{}{}{}", member, StringView(tail), detail);
            return Result<void>::Failure(error);
        };

        // (a) 이 클래스의 메서드 본문, (b) NoIndex면 Sparks 기반 사슬에서 같은 이름 메서드(33.8.2
        // 조건 1·2 — 찾은 모듈·함수를 고정한다).
        const sparks::VmLinkedModule* module = record.module;
        uint32 body = native.body;
        if (body == sparks::NoBytecodeIndex) {
            ScriptClassRecord* found =
                record.base != nullptr ? FindScriptMethod(*record.base, member, body) : nullptr;
            if (found == nullptr) {
                reason.AppendFormat("Sparks class '{}' implements ", className);
                AppendInterfaceName(types, owner, reason);
                reason.AppendFormat(".{} through a Sparks base that has no method '{}'; "
                                    "recompile the script",
                                    member, member);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            module = found->module;
        }

        const sparks::BytecodeFunction& implementation = module->Module().functions[body];
        auto plan = UniquePtr<ScriptOverridePlan>::TryMake(allocator, allocator);
        if (!plan) {
            return Result<void>::Failure(plan.Error());
        }

        StringBuilder<256> why(allocator);
        auto planned = host.PlanInterface(owner, function, implementation,
                                          bytecode.String(native.descriptor), *plan.Value(), why);
        if (!planned) {
            if (planned.Error() == ErrorCode::Unsupported) {
                return refuse(planned.Error(), ", whose ", why.View());
            }

            if (planned.Error() == ErrorCode::OutOfMemory) {
                return planned;
            }

            StringBuilder<256> detail(allocator);
            detail.AppendFormat("; recompile the script ({})", why.View());
            return refuse(planned.Error(), ", which no longer matches the engine interface",
                          detail.View());
        }

        const ScriptOverrideEntry made{function, module, body, plan.Value().Get(),
                                       sparks::BytecodeClassNativeKind::Interface};
        if (!record.overridePlans.TryPushBack(Move(plan.Value()))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        bool replaced = false;
        for (ScriptOverrideEntry& inherited : record.overrides) {
            if (inherited.function == function) {
                inherited = made;
                replaced = true;
            }
        }

        if (!replaced && !record.overrides.TryPushBack(made)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

Result<void> BuildInterfaceTable(TypeRegistry& types, ScriptClassRecord& record,
                                 const sparks::BytecodeModule& bytecode,
                                 const sparks::BytecodeClass& entry,
                                 Span<const InterfaceImplSchema> baseInterfaces,
                                 StringView className, StringBuilderBase& reason) noexcept {
    record.interfaces.Clear();
    record.interfaceSlots.Clear();
    if (entry.interfaceCount == 0) {
        return Result<void>::Success();
    }

    // 사슬마다 lease를 다시 잡지 않도록 먼저 slot 수를 세어 slot 배열을 한 번에 잡는다(항목의
    // slots가 그 배열을 가리킨다 — 기록이 등록 동안 쥔다).
    Array<TypeLease> chain(record.interfaces.GetAllocator());
    usize slotCount = 0;
    for (uint32 at = entry.firstInterface; at < entry.firstInterface + entry.interfaceCount; ++at) {
        const TypeId interfaceType = InterfaceGuidOf(bytecode.classInterfaces[at]);
        if (auto walked = InterfaceChain(types, interfaceType, chain); !walked) {
            if (walked.Error() != ErrorCode::OutOfMemory) {
                reason.AppendFormat("Sparks class '{}' implements an engine interface that is not "
                                    "registered; recompile the script",
                                    className);
            }

            return walked;
        }

        for (const TypeLease& link : chain) {
            slotCount += link.Schema().functions.Size();
        }
    }

    if (auto reserved = record.interfaceSlots.TryReserve(slotCount); !reserved) {
        return reserved;
    }

    if (auto reserved = record.interfaces.TryReserve(baseInterfaces.Size() + entry.interfaceCount);
        !reserved) {
        return reserved;
    }

    static_cast<void>(record.interfaces.TryAppend(baseInterfaces)); // 예약했다
    for (uint32 at = entry.firstInterface; at < entry.firstInterface + entry.interfaceCount; ++at) {
        const TypeId interfaceType = InterfaceGuidOf(bytecode.classInterfaces[at]);
        if (auto walked = InterfaceChain(types, interfaceType, chain); !walked) {
            return walked;
        }

        const usize first = record.interfaceSlots.Size();
        for (usize link = chain.Size(); link > 0; --link) {
            for (const FunctionSchema& function : chain[link - 1].Schema().functions) {
                static_cast<void>(record.interfaceSlots.TryPushBack(function.id)); // 예약했다
            }
        }

        // 이 interface가 선언한 함수마다 Interface 항목이 있어야 한다(조상 interface는 자기
        // 목록 항목이 보거나 C++ 구현이다 — 컴파일러 계약, 33.8.5).
        for (const FunctionSchema& function : chain[0].Schema().functions) {
            bool implemented = false;
            for (const ScriptOverrideEntry& item : record.overrides) {
                implemented =
                    implemented || (item.function == function.id &&
                                    item.kind == sparks::BytecodeClassNativeKind::Interface);
            }

            if (!implemented) {
                reason.AppendFormat("Sparks class '{}' lists {} but does not implement {}; "
                                    "recompile the script",
                                    className, chain[0].Name(),
                                    StringView(function.name.Data(), function.name.Size()));
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        InterfaceImplSchema made;
        made.interfaceType = interfaceType;
        made.thisOffset = 0;
        made.slots = Span<const Guid>(record.interfaceSlots.Data() + first,
                                      record.interfaceSlots.Size() - first);
        made.flags = static_cast<uint32>(InterfaceImplFlags::ScriptImplemented);
        static_cast<void>(record.interfaces.TryPushBack(made)); // 예약했다
    }

    return Result<void>::Success();
}

} // namespace detail

} // namespace rocks

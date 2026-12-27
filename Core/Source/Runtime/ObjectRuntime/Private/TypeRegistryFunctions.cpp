#include "TypeRegistryFunctions.h"

#include <Base/PlacementNew.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/FunctionBinding.h>
#include <Object/FunctionCall.h>

#include "TypeRegistryNetMeta.h"
#include "TypeRegistryRegisterInternal.h"

// 클래스 등록의 리플렉션 함수 서술 검사와 레코드 블록 복사다(Docs/Design/FunctionReflection.ko.md
// FD10). 등록(TypeRegistry::Register)이 블록 크기를 셀 때 FunctionBlockLayout을, 잠금 안에서 기반
// 체인 이름 검사를 FunctionsConflictWithBase로, 레코드를 채울 때 CopyFunctions를 부른다.
namespace rocks::detail {

namespace {

// Sparks 노출 마커 셋이다(하나까지 — Docs/Design/ScriptRuntime/10-EI2g.ko.md g-D1).
// ScriptOverridable은 노출을 포함한다(40-EI10-Plan.ko.md e10-D1).
constexpr uint32 ScriptFunctionExposureFlags =
    static_cast<uint32>(FunctionFlags::ScriptCallable) |
    static_cast<uint32>(FunctionFlags::ScriptGetter) |
    static_cast<uint32>(FunctionFlags::ScriptSetter) |
    static_cast<uint32>(FunctionFlags::ScriptOverridable);

constexpr bool IsPowerOfTwo(uint32 value) noexcept {
    return value != 0 && (value & (value - 1)) == 0;
}

constexpr usize AlignUp(usize value, usize alignment) noexcept {
    return (value + alignment - 1) & ~(alignment - 1);
}

// FieldValue로 통째 읽고 쓰지 않는 칸 형식이다(struct·컨테이너 — 필드의 IsAggregateField와 같은
// 갈래). 그런 칸의 연산 테이블에는 write·read가 없다(값 ops의 copy로 넣고 꺼낸다).
bool IsAggregateSlot(const ParameterSchema& slot) noexcept {
    switch (slot.value.kind) {
    case ValueKind::Struct:
    case ValueKind::Array:
    case ValueKind::Map:
    case ValueKind::Set:
        return true;
    case ValueKind::Optional:
        return slot.element.kind == ValueKind::Struct;
    default:
        return false;
    }
}

// 칸 하나의 서술이다: 값 종류가 있고 frame 범위·정렬 안이며, 값 ops가 있고 write·read는 단일 값
// 칸에만 있다. 강한 참조(ObjectReference)·담긴 내용(InstancedStruct·PropertyBag — 값·원소·Map
// 값 자리 모두, 리플렉션 B9j·B9n)·정적 배열은 frame에 둘 수 없다(FD4).
bool ValidSlot(const ParameterSchema& slot, const RuntimeParameterOps& ops,
               uint32 frameSize) noexcept {
    const ValueKind kind = slot.value.kind;
    const ValueKind element = slot.element.kind;
    if ((slot.flags & ~KnownParameterFlags) != 0 || kind == ValueKind::Opaque ||
        kind == ValueKind::ObjectReference || kind == ValueKind::InstancedStruct ||
        kind == ValueKind::PropertyBag || element == ValueKind::InstancedStruct ||
        element == ValueKind::PropertyBag || kind == ValueKind::StaticArray ||
        element == ValueKind::ObjectReference || slot.key.kind == ValueKind::ObjectReference ||
        ops.value == nullptr || ops.value->size == 0 || ops.value->construct == nullptr ||
        ops.value->destroy == nullptr || !IsPowerOfTwo(static_cast<uint32>(ops.value->alignment)) ||
        slot.offset % ops.value->alignment != 0 || slot.offset > frameSize ||
        ops.value->size > frameSize - slot.offset) {
        return false;
    }

    const bool aggregate = IsAggregateSlot(slot);
    return aggregate ? (ops.write == nullptr && ops.read == nullptr && ops.value->copy != nullptr)
                     : (ops.write != nullptr && ops.read != nullptr);
}

bool ValidName(Span<const char> name) noexcept {
    return name.Size() != 0 && StringView(name.Data(), name.Size()).ValidateUtf8();
}

Span<const char> EffectiveFunctionName(const FunctionSchema& function) noexcept {
    return function.toolName.Size() != 0 ? function.toolName : function.name;
}

// 타입 등록 진단 범주다.
inline constexpr LogCategory LogRpcRegistration{"Object.TypeRegistry"};

// RPC 서술을 거부하는 이유다. RPC가 아니면서 RPC의 것을 가진 함수도 거부한다. 맞으면 비어 있다.
StringView RpcProblem(const FunctionSchema& function, const RuntimeFunctionOps& ops) noexcept {
    // 결과는 상대에게 가지 않는다. 등록이 옮겨 담지도 않으므로 남의 메모리를 가리키게 된다.
    if (function.result.net != nullptr) {
        return "a result takes no net specifiers";
    }

    const FunctionNetMeta* net = function.net;
    if (net == nullptr) {
        for (const ParameterSchema& parameter : function.parameters) {
            if (parameter.net != nullptr) {
                return "only an RPC parameter takes net specifiers";
            }
        }

        return ops.validate != nullptr ? "only an RPC has a validate function" : "";
    }

    // Static·Const·결과·노출·치트·EditorOnly 모두 RPC와 함께 쓸 수 없다.
    if (function.flags != 0 || function.result.value.kind != ValueKind::Opaque) {
        return "an RPC is a plain member function that returns nothing";
    }

    if (net->target > RpcTarget::AllClients) {
        return "the RPC target is unknown";
    }

    if (net->skipOwner && net->target != RpcTarget::AllClients) {
        return "only an AllClients RPC can skip the owner";
    }

    if (net->target != RpcTarget::Server &&
        (net->rateLimit != 0.0 || net->burst != 0 || ops.validate != nullptr)) {
        return "only a Server RPC has a rate limit or a validate function";
    }

    if (!math::IsFinite(net->rateLimit) || net->rateLimit < 0.0 ||
        (net->burst != 0 && net->rateLimit == 0.0)) {
        return "the rate limit is not a finite positive value";
    }

    for (const ParameterSchema& parameter : function.parameters) {
        const StringView problem =
            parameter.net != nullptr ? ParameterNetMetaProblem(*parameter.net) : StringView();
        if (!problem.IsEmpty()) {
            return problem;
        }
    }

    return {};
}

} // namespace

Result<FunctionBlockLayout> ValidateFunctionList(Span<const FunctionSchema> functions,
                                                 Span<const RuntimeFunctionOps> ops) noexcept {
    FunctionBlockLayout layout;
    if (functions.Size() > MaxTypeFunctions || ops.Size() != functions.Size()) {
        return Result<FunctionBlockLayout>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < functions.Size(); ++index) {
        const FunctionSchema& function = functions[index];
        const RuntimeFunctionOps& functionOps = ops[index];
        const bool isStatic = (function.flags & static_cast<uint32>(FunctionFlags::Static)) != 0;
        const bool isConst = (function.flags & static_cast<uint32>(FunctionFlags::Const)) != 0;
        const bool pure = (function.flags & static_cast<uint32>(FunctionFlags::Pure)) != 0;
        const bool returnsResult =
            (function.flags & static_cast<uint32>(FunctionFlags::ReturnsResult)) != 0;
        const bool hasResult = function.result.value.kind != ValueKind::Opaque;
        // 변경 통지 대상 함수는 매개변수 없이 값을 돌려주는 Pure·Const 멤버다(Static·EditorOnly
        // 아님 — Docs/Design/ChangeNotification.ko.md CN-D1, UE FieldNotify 함수 조건).
        const bool notify = (function.flags & static_cast<uint32>(FunctionFlags::Notify)) != 0;
        const bool editorOnly =
            (function.flags & static_cast<uint32>(FunctionFlags::EditorOnly)) != 0;
        if (notify && (!pure || !isConst || isStatic || editorOnly || !hasResult ||
                       function.parameters.Size() != 0)) {
            return Result<FunctionBlockLayout>::Failure(ErrorCode::InvalidArgument);
        }

        // Sparks 노출 마커는 하나까지다(Docs/Design/ScriptRuntime/10-EI2g.ko.md g-D1).
        const uint32 exposure = function.flags & ScriptFunctionExposureFlags;
        if ((exposure & (exposure - 1)) != 0) {
            return Result<FunctionBlockLayout>::Failure(ErrorCode::InvalidArgument);
        }

        // 스크립트 재정의 함수는 대상 객체의 가상 함수다(Static 아님). EditorOnly면 게임 빌드에
        // 대리 칸이 없고, Pure의 상태 불변은 Sparks 본문이 보장하지 않는다. ScriptAbstract는
        // ScriptOverridable과 함께만이다(40-EI10-Plan.ko.md 33.6절 a-D2).
        const bool overridable =
            (function.flags & static_cast<uint32>(FunctionFlags::ScriptOverridable)) != 0;
        const bool scriptAbstract =
            (function.flags & static_cast<uint32>(FunctionFlags::ScriptAbstract)) != 0;
        if ((scriptAbstract && !overridable) || (overridable && (isStatic || editorOnly || pure))) {
            return Result<FunctionBlockLayout>::Failure(ErrorCode::InvalidArgument);
        }

        // 효과를 가진 함수는 노출된 함수이고 관찰만 하는 함수가 아니다(SparksBinding B12).
        const bool scriptIo = (function.flags & static_cast<uint32>(FunctionFlags::ScriptIo)) != 0;
        const bool scriptCallable =
            (function.flags & static_cast<uint32>(FunctionFlags::ScriptCallable)) != 0;
        if (scriptIo && (pure || (!scriptCallable && !overridable))) {
            return Result<FunctionBlockLayout>::Failure(ErrorCode::InvalidArgument);
        }

        // 치트 함수는 대상 객체(CheatSet 인스턴스)의 멤버이고 개발 게임 빌드에 있어야 한다.
        // Authority는 Cheat와 함께만, help는 치트 함수만 갖는다(CVarSystem 24.2절).
        const bool cheat = (function.flags & static_cast<uint32>(FunctionFlags::Cheat)) != 0;
        const bool authority =
            (function.flags & static_cast<uint32>(FunctionFlags::Authority)) != 0;
        if ((authority && !cheat) || (cheat && (isStatic || editorOnly)) ||
            (!cheat && function.help.Size() != 0) || function.help.Size() > MaxHelpBytes ||
            !StringView(function.help.Data(), function.help.Size()).ValidateUtf8()) {
            return Result<FunctionBlockLayout>::Failure(ErrorCode::InvalidArgument);
        }

        if (function.id == Guid{} || functionOps.functionId != function.id ||
            (function.flags & ~KnownFunctionFlags) != 0 || (isStatic && isConst) ||
            (pure && !hasResult) || !ValidName(function.name) ||
            (function.toolName.Size() != 0 && !IsAsciiIdentifier(function.toolName)) ||
            function.parameters.Size() > MaxFunctionParameters ||
            functionOps.parameters.Size() != function.parameters.Size() ||
            !IsPowerOfTwo(function.frameAlignment) || function.frameSize == 0 ||
            functionOps.construct == nullptr || functionOps.destroy == nullptr ||
            functionOps.invoke == nullptr || function.result.name.Size() != 0) {
            return Result<FunctionBlockLayout>::Failure(ErrorCode::InvalidArgument);
        }

        // 이름을 검사한 뒤다. 로그에 깨진 글자를 남기지 않는다.
        if (const StringView problem = RpcProblem(function, functionOps); !problem.IsEmpty()) {
            Log::Error(LogRpcRegistration, "Function {Function} was rejected: {Reason}",
                       StringView(function.name.Data(), function.name.Size()), problem);
            return Result<FunctionBlockLayout>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize parameter = 0; parameter < function.parameters.Size(); ++parameter) {
            const ParameterSchema& slot = function.parameters[parameter];
            if (!ValidName(slot.name) ||
                !ValidSlot(slot, functionOps.parameters[parameter], function.frameSize)) {
                return Result<FunctionBlockLayout>::Failure(ErrorCode::InvalidArgument);
            }

            for (usize previous = 0; previous < parameter; ++previous) {
                if (StringView(slot.name.Data(), slot.name.Size()) ==
                    StringView(function.parameters[previous].name.Data(),
                               function.parameters[previous].name.Size())) {
                    return Result<FunctionBlockLayout>::Failure(ErrorCode::AlreadyExists);
                }
            }
        }

        // 반환 칸: 있으면 매개변수 칸과 같은 규칙, 없으면 연산도 없다. 실패 코드 칸은 Result
        // 함수만.
        if (hasResult
                ? !ValidSlot(function.result, functionOps.result, function.frameSize)
                : (functionOps.result.value != nullptr || functionOps.result.write != nullptr ||
                   functionOps.result.read != nullptr)) {
            return Result<FunctionBlockLayout>::Failure(ErrorCode::InvalidArgument);
        }

        if (returnsResult && (functionOps.errorOffset % alignof(ErrorCode) != 0 ||
                              functionOps.errorOffset > function.frameSize ||
                              sizeof(ErrorCode) > function.frameSize - functionOps.errorOffset)) {
            return Result<FunctionBlockLayout>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize previous = 0; previous < index; ++previous) {
            if (function.id == functions[previous].id ||
                EqualsIgnoringAsciiCase(EffectiveFunctionName(function),
                                        EffectiveFunctionName(functions[previous]))) {
                return Result<FunctionBlockLayout>::Failure(ErrorCode::AlreadyExists);
            }
        }

        layout.parameters += function.parameters.Size();
        layout.rpcs += function.net != nullptr ? 1 : 0;
        if (!AddBytes(layout.textBytes, function.name.Size()) ||
            !AddBytes(layout.textBytes, function.toolName.Size()) ||
            !AddBytes(layout.textBytes, function.help.Size())) {
            return Result<FunctionBlockLayout>::Failure(ErrorCode::Overflow);
        }

        for (const ParameterSchema& slot : function.parameters) {
            layout.parameterNets += slot.net != nullptr ? 1 : 0;
            if (!AddBytes(layout.textBytes, slot.name.Size())) {
                return Result<FunctionBlockLayout>::Failure(ErrorCode::Overflow);
            }
        }
    }

    layout.functions = functions.Size();
    return Result<FunctionBlockLayout>::Success(layout);
}

usize FunctionBlockLayout::Place(usize offset) noexcept {
    functionOffset = AlignUp(offset, alignof(FunctionSchema));
    parameterOffset =
        AlignUp(functionOffset + functions * sizeof(FunctionSchema), alignof(ParameterSchema));
    functionOpsOffset = AlignUp(parameterOffset + parameters * sizeof(ParameterSchema),
                                alignof(RuntimeFunctionOps));
    parameterOpsOffset = AlignUp(functionOpsOffset + functions * sizeof(RuntimeFunctionOps),
                                 alignof(RuntimeParameterOps));
    functionNetOffset = AlignUp(parameterOpsOffset + parameters * sizeof(RuntimeParameterOps),
                                alignof(FunctionNetMeta));
    parameterNetOffset =
        AlignUp(functionNetOffset + rpcs * sizeof(FunctionNetMeta), alignof(FieldNetMeta));
    return parameterNetOffset + parameterNets * sizeof(FieldNetMeta);
}

bool FunctionsConflictWithBase(Span<const FunctionSchema> functions,
                               Span<const FunctionSchema> base) noexcept {
    for (const FunctionSchema& function : functions) {
        for (const FunctionSchema& inherited : base) {
            if (function.id == inherited.id ||
                EqualsIgnoringAsciiCase(EffectiveFunctionName(function),
                                        EffectiveFunctionName(inherited))) {
                return true;
            }
        }
    }

    return false;
}

void CopyFunctions(const FunctionBlockLayout& layout, uint8* block,
                   Span<const FunctionSchema> sourceFunctions,
                   Span<const RuntimeFunctionOps> sourceOps, uint8*& text,
                   Span<const FunctionSchema>& functions,
                   Span<const RuntimeFunctionOps>& functionOps) noexcept {
    auto* copiedFunctions = reinterpret_cast<FunctionSchema*>(block + layout.functionOffset);
    auto* copiedParameters = reinterpret_cast<ParameterSchema*>(block + layout.parameterOffset);
    auto* copiedOps = reinterpret_cast<RuntimeFunctionOps*>(block + layout.functionOpsOffset);
    auto* copiedParameterOps =
        reinterpret_cast<RuntimeParameterOps*>(block + layout.parameterOpsOffset);
    auto* functionNet = reinterpret_cast<FunctionNetMeta*>(block + layout.functionNetOffset);
    auto* parameterNet = reinterpret_cast<FieldNetMeta*>(block + layout.parameterNetOffset);
    usize next = 0;
    for (usize index = 0; index < sourceFunctions.Size(); ++index) {
        const FunctionSchema& source = sourceFunctions[index];
        FunctionSchema* function = ::new (copiedFunctions + index) FunctionSchema(source);
        function->name = CopyBytes(source.name, text);
        function->toolName = CopyBytes(source.toolName, text);
        function->help = CopyBytes(source.help, text);
        if (source.net != nullptr) {
            function->net = ::new (functionNet++) FunctionNetMeta(*source.net);
        }

        RuntimeFunctionOps* functionOpsCopy =
            ::new (copiedOps + index) RuntimeFunctionOps(sourceOps[index]);
        const usize count = source.parameters.Size();
        for (usize parameter = 0; parameter < count; ++parameter) {
            ParameterSchema* slot = ::new (copiedParameters + next + parameter)
                ParameterSchema(source.parameters[parameter]);
            slot->name = CopyBytes(source.parameters[parameter].name, text);
            if (slot->net != nullptr) {
                // 값 지정자에는 그룹 이름이 없다(ParameterNetMetaProblem).
                slot->net = ::new (parameterNet++) FieldNetMeta(*slot->net);
            }

            ::new (copiedParameterOps + next + parameter)
                RuntimeParameterOps(sourceOps[index].parameters[parameter]);
        }

        function->parameters = {copiedParameters + next, count};
        functionOpsCopy->parameters = {copiedParameterOps + next, count};
        next += count;
    }

    functions = {copiedFunctions, sourceFunctions.Size()};
    functionOps = {copiedOps, sourceFunctions.Size()};
}

void NumberNetRpcs(Span<const FunctionSchema> own, const FunctionSchema* const* base,
                   uint32 baseCount, const FunctionSchema** rpcs, uint32* order) noexcept {
    uint32 count = 0;
    for (; count < baseCount; ++count) {
        rpcs[count] = base[count];
    }

    for (const FunctionSchema& function : own) {
        if (function.net != nullptr) {
            rpcs[count++] = &function;
        }
    }

    for (uint32 number = 0; number < count; ++number) {
        order[number] = number;
    }

    algo::Sort(Span<uint32>(order, count), [rpcs](uint32 left, uint32 right) noexcept {
        const Guid a = rpcs[left]->id;
        const Guid b = rpcs[right]->id;
        return a.high != b.high ? a.high < b.high : a.low < b.low;
    });
}

Result<EventBlockLayout> ValidateEventList(const TypeSchema& schema,
                                           const RuntimeTypeOps& ops) noexcept {
    EventBlockLayout layout;
    usize eventIndex = 0;
    for (const FieldSchema& field : schema.fields) {
        if (!IsEventField(field)) {
            continue;
        }

        if (eventIndex >= ops.events.Size()) {
            return Result<EventBlockLayout>::Failure(ErrorCode::InvalidArgument);
        }

        const RuntimeEventOps& event = ops.events[eventIndex++];
        const usize count = field.eventParameters.Size();
        // 연산 테이블은 이벤트 필드와 같은 순서다(값 필드 연산 테이블은 ID로 맞추지만 이벤트는
        // 순서까지). 기대 배치(frameLayout)는 frame 크기·정렬·칸 수가 연산 테이블과 같다.
        const FrameLayout* expected = event.frameLayout;
        if (event.fieldId != field.id || event.bind == nullptr || event.unbind == nullptr ||
            event.unbindFunction == nullptr || event.unbindAll == nullptr ||
            event.clear == nullptr || event.compact == nullptr || event.bindings == nullptr ||
            event.subscribe == nullptr || event.unsubscribe == nullptr ||
            event.keepUnresolved == nullptr || event.broadcastFromFrame == nullptr ||
            event.construct == nullptr || event.destroy == nullptr || event.frameSize == 0 ||
            !IsPowerOfTwo(event.frameAlignment) || count > MaxFunctionParameters ||
            event.parameters.Size() != count || expected == nullptr ||
            expected->size != event.frameSize || expected->alignment != event.frameAlignment ||
            expected->count != count) {
            return Result<EventBlockLayout>::Failure(ErrorCode::InvalidArgument);
        }

        // 배치는 손으로(런타임 — host 이벤트) 만들 수도 있다: digest가 내용과 같고 error 칸이
        // 마지막 칸 뒤·frame 안이어야 한다(어긋난 배치가 발행 때 조용히 오배치되지 않고 등록이
        // 거부한다 — ScriptRuntime 13장 d2b 리뷰).
        const uint32 slotsEnd =
            count == 0 ? 0 : expected->slots[count - 1].offset + expected->slots[count - 1].size;
        if (expected->digest != detail::FrameLayoutDigest(*expected) ||
            expected->errorOffset < slotsEnd ||
            uint64{expected->errorOffset} + sizeof(ErrorCode) > expected->size) {
            return Result<EventBlockLayout>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize parameter = 0; parameter < count; ++parameter) {
            const ParameterSchema& slot = field.eventParameters[parameter];
            // 칸 서술(값 형식·대상 TypeId·형식 flag·크기·정렬 — ED5)이 C++ 칸과 같아야
            // 한다(schema를 믿고 frame에 쓰는 descriptor·host·저장이 다른 배치로 쓰지 않게).
            if (!ValidName(slot.name) || slot.net != nullptr ||
                !ValidSlot(slot, event.parameters[parameter], event.frameSize) ||
                !SlotDescriptionMatches(slot, event.parameters[parameter].value,
                                        expected->slots[parameter]) ||
                slot.offset != expected->slots[parameter].offset) {
                return Result<EventBlockLayout>::Failure(ErrorCode::InvalidArgument);
            }

            for (usize previous = 0; previous < parameter; ++previous) {
                if (StringView(slot.name.Data(), slot.name.Size()) ==
                    StringView(field.eventParameters[previous].name.Data(),
                               field.eventParameters[previous].name.Size())) {
                    return Result<EventBlockLayout>::Failure(ErrorCode::AlreadyExists);
                }
            }

            if (!AddBytes(layout.textBytes, slot.name.Size())) {
                return Result<EventBlockLayout>::Failure(ErrorCode::Overflow);
            }
        }

        layout.parameters += count;
    }

    if (eventIndex != ops.events.Size()) {
        return Result<EventBlockLayout>::Failure(ErrorCode::InvalidArgument);
    }

    layout.events = eventIndex;
    return Result<EventBlockLayout>::Success(layout);
}

usize EventBlockLayout::Place(usize offset) noexcept {
    parameterOffset = AlignUp(offset, alignof(ParameterSchema));
    eventOpsOffset =
        AlignUp(parameterOffset + parameters * sizeof(ParameterSchema), alignof(RuntimeEventOps));
    parameterOpsOffset =
        AlignUp(eventOpsOffset + events * sizeof(RuntimeEventOps), alignof(RuntimeParameterOps));
    return parameterOpsOffset + parameters * sizeof(RuntimeParameterOps);
}

bool SameEventParameters(const FieldSchema& left, const FieldSchema& right) noexcept {
    if (left.eventParameters.Size() != right.eventParameters.Size()) {
        return false;
    }

    for (usize index = 0; index < left.eventParameters.Size(); ++index) {
        const ParameterSchema& a = left.eventParameters[index];
        const ParameterSchema& b = right.eventParameters[index];
        if (StringView(a.name.Data(), a.name.Size()) != StringView(b.name.Data(), b.name.Size()) ||
            a.value.kind != b.value.kind || a.value.type != b.value.type ||
            a.element.kind != b.element.kind || a.element.type != b.element.type ||
            a.key.kind != b.key.kind || a.key.type != b.key.type || a.flags != b.flags ||
            a.maxElements != b.maxElements || a.offset != b.offset) {
            return false;
        }
    }

    return true;
}

void CopyEvents(const EventBlockLayout& layout, uint8* block, const TypeSchema& schema,
                const RuntimeTypeOps& ops, uint8*& text, FieldSchema* fields,
                Span<const RuntimeEventOps>& eventOps) noexcept {
    auto* copiedParameters = reinterpret_cast<ParameterSchema*>(block + layout.parameterOffset);
    auto* copiedOps = reinterpret_cast<RuntimeEventOps*>(block + layout.eventOpsOffset);
    auto* copiedParameterOps =
        reinterpret_cast<RuntimeParameterOps*>(block + layout.parameterOpsOffset);
    usize next = 0;
    usize eventIndex = 0;
    for (usize fieldIndex = 0; fieldIndex < schema.fields.Size(); ++fieldIndex) {
        const FieldSchema& source = schema.fields[fieldIndex];
        if (!IsEventField(source)) {
            continue;
        }

        RuntimeEventOps* event =
            ::new (copiedOps + eventIndex) RuntimeEventOps(ops.events[eventIndex]);
        const usize count = source.eventParameters.Size();
        for (usize parameter = 0; parameter < count; ++parameter) {
            ParameterSchema* slot = ::new (copiedParameters + next + parameter)
                ParameterSchema(source.eventParameters[parameter]);
            slot->name = CopyBytes(source.eventParameters[parameter].name, text);
            ::new (copiedParameterOps + next + parameter)
                RuntimeParameterOps(ops.events[eventIndex].parameters[parameter]);
        }

        fields[fieldIndex].eventParameters = {copiedParameters + next, count};
        event->parameters = {copiedParameterOps + next, count};
        next += count;
        ++eventIndex;
    }

    eventOps = {copiedOps, layout.events};
}

} // namespace rocks::detail

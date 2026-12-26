#include <ScriptRuntime/ScriptHost.h>

#include "ScriptMath.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Object/FunctionCall.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <SparksVm/Vm.h>

// ScriptHost의 Optional 값과 struct 필드 버퍼다(Docs/Design/ScriptRuntime/README.ko.md 12절
// EI2f5e): 내부가 Scalar(수·enum·수학 미러)면 `[있음, 내부 slot…]`, Buf(문자열·엔진 struct)면
// null이 없음이다. 단일 값 내부는 FieldValue::present, 수학 미러·struct 내부는
// PathIsOptionalSet·CommitAggregate다.
namespace rocks {

namespace {

constexpr LogCategory LogScriptHostOptional{"ScriptHost"};

// 내부가 Buf(문자열·엔진 struct)인지다.
bool OptionalHoldsBuffer(const ValueType& element) noexcept {
    return element.kind == ValueKind::Utf8String ||
           (element.kind == ValueKind::Struct &&
            script_math::FindMathMirror(element.type) == nullptr);
}

// Scalar 내부의 slot 수다(수학 미러는 성분 수, Soft는 Optional 내부가 아니다).
usize InnerScalarSlots(const ValueType& element) noexcept {
    const script_math::MathMirror* mirror =
        element.kind == ValueKind::Struct ? script_math::FindMathMirror(element.type) : nullptr;
    return mirror != nullptr ? mirror->slots : 1;
}

// Scalar Optional 창(표지 + 내부)의 표지를 본다: 0·1 밖이거나 0이 아닌 slot을 단 없음이면 원인
// 로그 뒤 거짓이다(Soft와 같은 규칙 — VM의 없음은 모든 slot 0).
bool OptionalFlag(const uint64* slots, usize inner, bool& present) noexcept {
    present = slots[0] == 1;
    bool valid = slots[0] <= 1;
    for (usize index = 1; valid && !present && index <= inner; ++index) {
        valid = slots[index] == 0;
    }

    if (!valid) {
        Log::Error(LogScriptHostOptional,
                   "Script optional value with flag {Flag} is not a value the VM makes", slots[0]);
    }

    return valid;
}

} // namespace

Result<sparks::VmBuffer*> ScriptHost::StructFieldBuffer(sparks::VmHostCall& call,
                                                        const Binding& binding,
                                                        ObjectHandle object) noexcept {
    // 엔진 struct는 멤버를 경로로 읽어 그림을 만든 뒤 새 struct 버퍼로 만든다(12절 EI2f5c).
    const usize sizes[] = {images_.Size(),       imageSlots_.Size(), imageChildren_.Size(),
                           imageStrings_.Size(), imageBoxes_.Size(), imageTexts_.Size()};
    PathStep steps[MaxPropertyPathSteps];
    steps[0] = PathStep{binding.member};
    auto image = BuildImage(object, steps, 1, binding.structLayout);
    if (!image) {
        TruncateImages(sizes);
        static_cast<void>(Fault(call, binding, "read the field", image.Error()));
        return Result<sparks::VmBuffer*>::Failure(image.Error());
    }

    auto made = MaterializeImage(call.Execution(), image.Value());
    TruncateImages(sizes);
    if (!made) {
        call.Fail(made.Error());
        return Result<sparks::VmBuffer*>::Success(nullptr);
    }

    return made;
}

sparks::VmFaultKind ScriptHost::GetOptionalField(sparks::VmHostCall& call, const Binding& binding,
                                                 ObjectHandle object) noexcept {
    const ValueType& element = binding.element;
    const PathStep step{binding.member};
    const PropertyPath path{Span<const PathStep>(&step, 1)};
    const bool buffer = OptionalHoldsBuffer(element);
    const usize inner = buffer ? 0 : InnerScalarSlots(element);
    if (buffer ? call.Buffers().Size() == 0 : call.Scalars().Size() < 1 + inner) {
        return Fault(call, binding, "read the script value window", ErrorCode::InvalidArgument);
    }

    // aggregate 내부(수학 미러·엔진 struct)는 set 여부를 따로 묻고 set이면 멤버 경로로 읽는다.
    if (binding.mirror != nullptr || binding.structLayout != NumericLimits<uint32>::Max()) {
        auto set = PathIsOptionalSet(*registry_, access_, object, path);
        if (!set) {
            return Fault(call, binding, "read the field", set.Error());
        }

        if (binding.structLayout != NumericLimits<uint32>::Max()) {
            if (!set.Value()) {
                return call.PutBuffer(0, nullptr) ? sparks::VmFaultKind::None
                                                  : sparks::VmFaultKind::ContractViolation;
            }

            auto made = StructFieldBuffer(call, binding, object);
            if (!made) {
                return sparks::VmFaultKind::ContractViolation;
            }

            if (made.Value() == nullptr) {
                return sparks::VmFaultKind::None;
            }

            return call.PutBuffer(0, made.Value()) ? sparks::VmFaultKind::None
                                                   : sparks::VmFaultKind::ContractViolation;
        }

        for (usize slot = 0; slot <= inner; ++slot) {
            call.Scalars()[slot] = 0;
        }

        if (!set.Value()) {
            return sparks::VmFaultKind::None;
        }

        double values[script_math::MaxMathSlots] = {};
        if (auto read = ReadMathField(object, binding, values); !read) {
            return Fault(call, binding, "read the field", read.Error());
        }

        uint64 slots[script_math::MaxMathSlots] = {};
        if (!script_math::SlotsFromValues(*binding.mirror, values, slots)) {
            return Fault(call, binding, "convert the field value", ErrorCode::TypeMismatch);
        }

        call.Scalars()[0] = 1;
        for (usize slot = 0; slot < inner; ++slot) {
            call.Scalars()[1 + slot] = slots[slot];
        }

        return sparks::VmFaultKind::None;
    }

    FieldValue value(*allocator_);
    if (auto read = PathRead(*registry_, access_, object, path, value); !read) {
        return Fault(call, binding, "read the field", read.Error());
    }

    const sparks::VmFaultKind written = WriteOptionalResult(call, element, value);
    return written == sparks::VmFaultKind::ContractViolation
               ? Fault(call, binding, "convert the field value", ErrorCode::TypeMismatch)
               : written;
}

sparks::VmFaultKind ScriptHost::SetOptionalField(sparks::VmHostCall& call, const Binding& binding,
                                                 const PathTarget& target) noexcept {
    const ValueType& element = binding.element;
    // aggregate 내부(수학 미러·엔진 struct)는 상자 하나로 Emplace·Reset과 멤버를 쓴다(12절 EI2f5e).
    if (binding.mirror != nullptr || binding.structLayout != NumericLimits<uint32>::Max()) {
        AggregateSource source;
        source.optional = true;
        double values[script_math::MaxMathSlots] = {};
        if (binding.mirror != nullptr) {
            const usize inner = binding.mirror->slots;
            if (call.Scalars().Size() < 1 + inner) {
                return Fault(call, binding, "read the script value window",
                             ErrorCode::InvalidArgument);
            }

            if (!OptionalFlag(call.Scalars().Data(), inner, source.present) ||
                (source.present && !script_math::ValuesFromSlots(
                                       *binding.mirror, call.Scalars().Data() + 1, values))) {
                return Fault(call, binding, "convert a script value", ErrorCode::TypeMismatch);
            }

            source.math = values;
        } else {
            if (call.Buffers().Size() == 0) {
                return Fault(call, binding, "read the script value window",
                             ErrorCode::InvalidArgument);
            }

            const sparks::VmBuffer* value = call.Buffers()[0];
            source.present = value != nullptr;
            if (source.present && !StructShapeMatches(value, binding.structLayout)) {
                return Fault(call, binding, "convert a script struct value",
                             ErrorCode::TypeMismatch);
            }

            source.structure = value;
            source.layout = binding.structLayout;
        }

        auto kind = FieldWriteKind(target, binding.member);
        if (!kind) {
            return Fault(call, binding, "write the field", kind.Error());
        }

        return CommitAggregate(call, binding, target, (kind.Value() & SetterField) != 0, source);
    }

    WindowCursor cursor;
    FieldValue value(*allocator_);
    if (!ReadOptionalArgument(call, element, cursor, value)) {
        return call.Error() != ErrorCode::None
                   ? sparks::VmFaultKind::None
                   : Fault(call, binding, "convert a script value", ErrorCode::TypeMismatch);
    }

    const PathStep step{binding.member};
    auto written =
        PathWrite(*registry_, access_, target, PropertyPath{Span<const PathStep>(&step, 1)}, value);
    if (written) {
        return sparks::VmFaultKind::None;
    }

    // 값 거부(setter·값 검증의 InvalidArgument)는 B33 경고 뒤 값 유지(단일 값 쓰기와 같다 — 기본값
    // 재생은 실패).
    if (written.Error() == ErrorCode::InvalidArgument && !IsConstructionTarget(target)) {
        Log::Warning(LogScriptHostOptional,
                     "Script assignment to engine field '{Member}' was rejected ({Error}); the "
                     "field keeps its value",
                     binding.name, ErrorCodeName(written.Error()));
        return sparks::VmFaultKind::None;
    }

    return Fault(call, binding, "write the field", written.Error());
}

bool ScriptHost::ReadOptionalArgument(sparks::VmHostCall& call, const ValueType& element,
                                      WindowCursor& cursor, FieldValue& out) noexcept {
    Span<const uint64> slots;
    const sparks::VmBuffer* buffer = nullptr;
    if (element.kind == ValueKind::Utf8String) {
        if (cursor.buf >= call.Buffers().Size()) {
            return false;
        }

        buffer = call.Buffers()[cursor.buf++];
    } else {
        const usize inner = InnerScalarSlots(element);
        if (cursor.scalar > call.Scalars().Size() ||
            call.Scalars().Size() - cursor.scalar < 1 + inner) {
            return false;
        }

        slots = Span<const uint64>(call.Scalars().Data() + cursor.scalar, 1 + inner);
        cursor.scalar += 1 + inner;
    }

    auto read = OptionalFromVm(element, slots, buffer, out);
    if (!read && read.Error() == ErrorCode::OutOfMemory) {
        call.Fail(read.Error());
    }

    return static_cast<bool>(read);
}

Result<void> ScriptHost::OptionalFromVm(const ValueType& element, Span<const uint64> slots,
                                        const sparks::VmBuffer* buffer, FieldValue& out) noexcept {
    using Out = Result<void>;
    out.kind = element.kind;
    if (element.kind == ValueKind::Utf8String) {
        // 문자열 내부: null이 없음, 빈 버퍼도 있음(VM `string`은 null이 아니다 — SparksVm 2.2절).
        if (!slots.IsEmpty()) {
            return Out::Failure(ErrorCode::CorruptData);
        }

        out.present = buffer != nullptr;
        if (out.present) {
            return out.string.TryAssign(sparks::VmStringOf(buffer));
        }

        return Out::Success();
    }

    const usize inner = InnerScalarSlots(element);
    if (slots.Size() != 1 + inner) {
        return Out::Failure(ErrorCode::CorruptData);
    }

    bool present = false;
    if (!OptionalFlag(slots.Data(), inner, present)) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    if (present && !FromScalars(element, slots.Data() + 1, out)) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // FromScalars가 kind를 정한다. 없음이면 내부 값은 보지 않는다(B9e — present false가 unset).
    out.kind = element.kind;
    out.type = element.type;
    out.present = present;
    return Out::Success();
}

sparks::VmFaultKind ScriptHost::WriteOptionalResult(sparks::VmHostCall& call,
                                                    const ValueType& element,
                                                    const FieldValue& value) noexcept {
    if (element.kind == ValueKind::Utf8String) {
        if (!value.present) {
            return call.PutBuffer(0, nullptr) ? sparks::VmFaultKind::None
                                              : sparks::VmFaultKind::ContractViolation;
        }

        auto made = call.Execution().NewString(value.string.View());
        if (!made) {
            call.Fail(made.Error());
            return sparks::VmFaultKind::None;
        }

        return call.PutBuffer(0, made.Value()) ? sparks::VmFaultKind::None
                                               : sparks::VmFaultKind::ContractViolation;
    }

    const usize inner = InnerScalarSlots(element);
    if (call.Scalars().Size() < 1 + inner) {
        return sparks::VmFaultKind::ContractViolation;
    }

    for (usize slot = 0; slot <= inner; ++slot) {
        call.Scalars()[slot] = 0;
    }

    if (!value.present) {
        return sparks::VmFaultKind::None;
    }

    uint64 slots[MaxValueSlots] = {};
    if (!ScalarsOf(element, value, slots)) {
        return sparks::VmFaultKind::ContractViolation;
    }

    call.Scalars()[0] = 1;
    for (usize slot = 0; slot < inner; ++slot) {
        call.Scalars()[1 + slot] = slots[slot];
    }

    return sparks::VmFaultKind::None;
}

sparks::VmFaultKind ScriptHost::WriteOptionalZero(sparks::VmHostCall& call,
                                                  const ValueType& element) noexcept {
    if (OptionalHoldsBuffer(element)) {
        return call.PutBuffer(0, nullptr) ? sparks::VmFaultKind::None
                                          : sparks::VmFaultKind::ContractViolation;
    }

    const usize inner = InnerScalarSlots(element);
    if (call.Scalars().Size() < 1 + inner) {
        return sparks::VmFaultKind::ContractViolation;
    }

    for (usize slot = 0; slot <= inner; ++slot) {
        call.Scalars()[slot] = 0;
    }

    return sparks::VmFaultKind::None;
}

sparks::VmFaultKind ScriptHost::WriteOptionalMathResult(sparks::VmHostCall& call,
                                                        const Binding& binding,
                                                        const FunctionCall& invocation) noexcept {
    const ValueType& type = invocation.Function().Schema().result.element;
    const script_math::MathMirror* const mirror = script_math::FindMathMirror(type.type);
    auto lease = registry_->Types().AcquireValueType(type.type, TypeKind::Struct);
    const void* value = nullptr;
    if (mirror == nullptr || !lease || !invocation.OptionalStructResult(lease.Value(), value)) {
        return Fault(call, binding, "read the result", ErrorCode::TypeMismatch);
    }

    if (const sparks::VmFaultKind cleared = WriteOptionalZero(call, type);
        cleared != sparks::VmFaultKind::None || value == nullptr) {
        return cleared;
    }

    double values[script_math::MaxMathSlots] = {};
    uint64 slots[script_math::MaxMathSlots] = {};
    mirror->fromBox(value, values);
    if (!script_math::SlotsFromValues(*mirror, values, slots)) {
        return Fault(call, binding, "convert the result", ErrorCode::InvalidArgument);
    }

    call.Scalars()[0] = 1;
    for (usize slot = 0; slot < mirror->slots; ++slot) {
        call.Scalars()[1 + slot] = slots[slot];
    }

    return sparks::VmFaultKind::None;
}

} // namespace rocks

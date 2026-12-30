#include <Object/EditRanges.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>

// 강제 범위 자르기다(Docs/Design/EditorMetadata 2.3절 규칙 5).
namespace rocks {

namespace {

enum class EditValueClass : uint8 {
    None,
    Signed,
    Unsigned,
    Float32,
    Float64,
};

EditValueClass ClassOfEditValue(ValueKind kind) noexcept {
    switch (kind) {
    case ValueKind::Int8:
    case ValueKind::Int16:
    case ValueKind::Int32:
    case ValueKind::Int64:
        return EditValueClass::Signed;
    case ValueKind::UInt8:
    case ValueKind::UInt16:
    case ValueKind::UInt32:
    case ValueKind::UInt64:
        return EditValueClass::Unsigned;
    case ValueKind::Float32:
        return EditValueClass::Float32;
    case ValueKind::Float64:
        return EditValueClass::Float64;
    default:
        return EditValueClass::None;
    }
}

bool NumberFits(const EditNumber& number, EditNumber::Kind kind) noexcept {
    return number.kind == EditNumber::Kind::None || number.kind == kind;
}

// x 다음(위쪽) 표현 값이다(+Inf·NaN은 그대로). T는 float·double, Bits는 같은 폭 부호 없는 정수다.
template <class T, class Bits>
T NextEditUp(T x) noexcept {
    if (!math::IsFinite(x)) {
        return x;
    }

    if (x == T(0)) {
        return platform::BitCast<T>(Bits(1));
    }

    const Bits bits = platform::BitCast<Bits>(x);
    return platform::BitCast<T>(x > T(0) ? Bits(bits + 1) : Bits(bits - 1));
}

template <class T, class Bits>
T NextEditDown(T x) noexcept {
    return -NextEditUp<T, Bits>(-x);
}

template <class T, class Bits>
Result<bool> ClampReal(const FieldEditorMeta& meta, T& value) noexcept {
    if (math::IsNaN(value)) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    const bool hasMin = meta.min.kind == EditNumber::Kind::Float;
    const bool hasMax = meta.max.kind == EditNumber::Kind::Float;
    T low = hasMin ? static_cast<T>(meta.min.real) : T(0);
    T high = hasMax ? static_cast<T>(meta.max.real) : T(0);
    if (hasMin && HasFlag(meta.flags, FieldEditFlags::ExclusiveMin)) {
        low = NextEditUp<T, Bits>(low);
    }

    if (hasMax && HasFlag(meta.flags, FieldEditFlags::ExclusiveMax)) {
        high = NextEditDown<T, Bits>(high);
    }

    // 끝을 뺀 끝 값이 형식 범위를 넘으면(Min = 최대 유한값 + ExclusiveMin 등) 범위가 비었다.
    if ((hasMin && !math::IsFinite(low)) || (hasMax && !math::IsFinite(high))) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (hasMin && hasMax && low > high) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    T clamped = value;
    if (hasMin && clamped < low) {
        clamped = low;
    }

    if (hasMax && clamped > high) {
        clamped = high;
    }

    const bool changed = clamped != value;
    value = clamped;
    return Result<bool>::Success(changed);
}

} // namespace

Result<bool> ClampToEditRange(const FieldEditorMeta& meta, FieldValue& value) noexcept {
    const EditValueClass valueClass = ClassOfEditValue(value.kind);
    const EditNumber::Kind numberKind = valueClass == EditValueClass::Signed ? EditNumber::Kind::Int
                                        : valueClass == EditValueClass::Unsigned
                                            ? EditNumber::Kind::UInt
                                            : EditNumber::Kind::Float;
    if (valueClass == EditValueClass::None || !NumberFits(meta.min, numberKind) ||
        !NumberFits(meta.max, numberKind)) {
        return Result<bool>::Failure(ErrorCode::TypeMismatch);
    }

    // unset Optional 값(present 거짓)은 값이 없으므로 자르지 않는다.
    if (!value.present) {
        return Result<bool>::Success(false);
    }

    switch (valueClass) {
    case EditValueClass::Signed: {
        int64 low =
            meta.min.kind == EditNumber::Kind::Int ? meta.min.integer : NumericLimits<int64>::Min();
        int64 high =
            meta.max.kind == EditNumber::Kind::Int ? meta.max.integer : NumericLimits<int64>::Max();
        if (meta.min.kind == EditNumber::Kind::Int &&
            HasFlag(meta.flags, FieldEditFlags::ExclusiveMin)) {
            if (low == NumericLimits<int64>::Max()) {
                return Result<bool>::Failure(ErrorCode::InvalidArgument);
            }

            ++low;
        }

        if (meta.max.kind == EditNumber::Kind::Int &&
            HasFlag(meta.flags, FieldEditFlags::ExclusiveMax)) {
            if (high == NumericLimits<int64>::Min()) {
                return Result<bool>::Failure(ErrorCode::InvalidArgument);
            }

            --high;
        }

        if (low > high) {
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        const int64 clamped = value.signedInteger < low    ? low
                              : value.signedInteger > high ? high
                                                           : value.signedInteger;
        const bool changed = clamped != value.signedInteger;
        value.signedInteger = clamped;
        return Result<bool>::Success(changed);
    }
    case EditValueClass::Unsigned: {
        uint64 low = meta.min.kind == EditNumber::Kind::UInt ? meta.min.unsignedValue : 0;
        uint64 high = meta.max.kind == EditNumber::Kind::UInt ? meta.max.unsignedValue
                                                              : NumericLimits<uint64>::Max();
        if (meta.min.kind == EditNumber::Kind::UInt &&
            HasFlag(meta.flags, FieldEditFlags::ExclusiveMin)) {
            if (low == NumericLimits<uint64>::Max()) {
                return Result<bool>::Failure(ErrorCode::InvalidArgument);
            }

            ++low;
        }

        if (meta.max.kind == EditNumber::Kind::UInt &&
            HasFlag(meta.flags, FieldEditFlags::ExclusiveMax)) {
            if (high == 0) {
                return Result<bool>::Failure(ErrorCode::InvalidArgument);
            }

            --high;
        }

        if (low > high) {
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        const uint64 clamped = value.unsignedInteger < low    ? low
                               : value.unsignedInteger > high ? high
                                                              : value.unsignedInteger;
        const bool changed = clamped != value.unsignedInteger;
        value.unsignedInteger = clamped;
        return Result<bool>::Success(changed);
    }
    case EditValueClass::Float32:
        return ClampReal<float, uint32>(meta, value.float32);
    case EditValueClass::Float64:
        return ClampReal<double, uint64>(meta, value.float64);
    case EditValueClass::None:
        break;
    }

    return Result<bool>::Failure(ErrorCode::TypeMismatch);
}

} // namespace rocks

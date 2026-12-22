#include "StateTreeCopyValues.h"

#include <Base/NumericLimits.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <Object/RuntimeTypeOps.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>

// property binding 복사 하나의 값 쓰기다(Docs/Design/StateTree 7.7·7.9절).
namespace rocks {

namespace {

static_assert(sizeof(WeakObjectRef<>) == sizeof(ObjectHandle) &&
                  alignof(WeakObjectRef<>) == alignof(ObjectHandle),
              "WeakObjectRef<T> holds only an ObjectHandle for every T");

// 승격 중간 값이다. 정수 소스는 integer(넓히기만 있어 정확하다), 실수 소스는 floating이다.
struct StateTreeNumber {
    bool real = false;
    int64 integer = 0;
    double floating = 0.0;
};

StateTreeNumber StateTreeReadNumber(ValueKind kind, const void* value) noexcept {
    StateTreeNumber number;
    switch (kind) {
    case ValueKind::Bool:
        number.integer = *static_cast<const bool*>(value) ? 1 : 0;
        break;
    case ValueKind::UInt8:
        number.integer = *static_cast<const uint8*>(value);
        break;
    case ValueKind::Int32:
        number.integer = *static_cast<const int32*>(value);
        break;
    case ValueKind::UInt32:
        number.integer = *static_cast<const uint32*>(value);
        break;
    case ValueKind::Int64:
        number.integer = *static_cast<const int64*>(value);
        break;
    case ValueKind::Float32:
        number.real = true;
        number.floating = *static_cast<const float*>(value);
        break;
    case ValueKind::Float64:
        number.real = true;
        number.floating = *static_cast<const double*>(value);
        break;
    default:
        platform::Fatal("StateTree promotion source kind is not a number");
    }

    return number;
}

// 정수 대상 값이다. 실수는 0 쪽으로 자르고 범위로 포화하며 NaN은 0이다(SRD52). 실수 비교 경계는
// 정수 상한을 double로 올린 값이라(int64 상한은 2^63) 경계 안쪽 값만 변환한다.
template <class T>
T StateTreeIntegerOf(const StateTreeNumber& number) noexcept {
    if (!number.real) {
        return static_cast<T>(number.integer);
    }

    const double value = number.floating;
    if (value != value) {
        return T{0};
    }

    if (value <= static_cast<double>(NumericLimits<T>::Min())) {
        return NumericLimits<T>::Min();
    }

    if (value >= static_cast<double>(NumericLimits<T>::Max())) {
        return NumericLimits<T>::Max();
    }

    return static_cast<T>(value);
}

void StateTreeWriteNumber(ValueKind kind, const StateTreeNumber& number, void* target) noexcept {
    switch (kind) {
    case ValueKind::UInt8:
        *static_cast<uint8*>(target) = StateTreeIntegerOf<uint8>(number);
        break;
    case ValueKind::Int32:
        *static_cast<int32*>(target) = StateTreeIntegerOf<int32>(number);
        break;
    case ValueKind::UInt32:
        *static_cast<uint32*>(target) = StateTreeIntegerOf<uint32>(number);
        break;
    case ValueKind::Int64:
        *static_cast<int64*>(target) = StateTreeIntegerOf<int64>(number);
        break;
    case ValueKind::Float32:
        *static_cast<float*>(target) = number.real ? static_cast<float>(number.floating)
                                                   : static_cast<float>(number.integer);
        break;
    case ValueKind::Float64:
        *static_cast<double*>(target) =
            number.real ? number.floating : static_cast<double>(number.integer);
        break;
    default:
        platform::Fatal("StateTree promotion target kind is not a number");
    }
}

bool StateTreeReadBool(const StateTreeCopyEnd& end, const void* value) noexcept {
    return end.readBit != nullptr ? end.readBit(value) : *static_cast<const bool*>(value);
}

const RuntimeValueOps& StateTreeOpsOf(const RuntimeValueOps* ops) noexcept {
    if (ops == nullptr || ops->copy == nullptr) {
        platform::Fatal("StateTree binding copy has no value copy");
    }

    return *ops;
}

Result<void> StateTreeCopyArray(const StateTreePropertyCopy& copy, const StateTreeCopyEnd& from,
                                void* fromValue, const StateTreeCopyEnd& to, void* toValue,
                                Allocator& allocator) noexcept {
    if (from.elementAddress == nullptr || to.elementAddress == nullptr ||
        to.arrayResize == nullptr) {
        platform::Fatal("StateTree array promotion has no element functions");
    }

    // 소스 길이는 원소 주소가 null이 될 때까지 센다(범위 밖 원소는 null — 7.9절 구현 결정).
    usize count = 0;
    while (from.elementAddress(fromValue, count) != nullptr) {
        ++count;
    }

    if (auto resized = to.arrayResize(toValue, count); !resized) {
        return resized;
    }

    for (usize index = 0; index < count; ++index) {
        void* source = from.elementAddress(fromValue, index);
        void* target = to.elementAddress(toValue, index);
        if (target == nullptr) {
            platform::Fatal("StateTree array promotion target element is missing");
        }

        if (copy.promoteFrom != ValueKind::Opaque) {
            StateTreeCopyValues::Promote(copy.promoteFrom, source, copy.promoteTo, target);
            continue;
        }

        // 참조 파생 원소(WeakObjectRef<S> → WeakObjectRef<T>)는 대상 원소 연산으로 복사한다.
        if (auto copied = StateTreeOpsOf(to.elementOps).copy(target, source, allocator); !copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> StateTreeCopyValues::Copy(const StateTreePropertyCopy& copy,
                                       const StateTreeCopyEnd& from, void* fromValue,
                                       const StateTreeCopyEnd& to, void* toValue,
                                       Allocator& allocator) noexcept {
    switch (copy.kind) {
    case StateTreeCopyKind::Struct:
        // 통째 쪽은 ops가 없다 — 멤버 쪽 연산이 같은 형식의 copy다(7.7절).
        return StateTreeOpsOf(to.ops != nullptr ? to.ops : from.ops)
            .copy(toValue, fromValue, allocator);
    case StateTreeCopyKind::Complex:
        return StateTreeOpsOf(to.ops).copy(toValue, fromValue, allocator);
    case StateTreeCopyKind::Plain:
        if (to.ops == nullptr) {
            platform::Fatal("StateTree plain copy has no value size");
        }

        platform::MemoryCopy(toValue, fromValue, to.ops->size);
        return Result<void>::Success();
    case StateTreeCopyKind::Bit: {
        const bool bit = StateTreeReadBool(from, fromValue);
        if (to.writeBit != nullptr) {
            to.writeBit(toValue, bit);
        } else {
            *static_cast<bool*>(toValue) = bit;
        }

        return Result<void>::Success();
    }
    case StateTreeCopyKind::Promote:
        if (to.writeBit != nullptr) {
            platform::Fatal("StateTree promotion target is a bit");
        }

        if (from.readBit != nullptr) {
            const bool bit = from.readBit(fromValue);
            Promote(ValueKind::Bool, &bit, copy.promoteTo, toValue);
        } else {
            Promote(copy.promoteFrom, fromValue, copy.promoteTo, toValue);
        }

        return Result<void>::Success();
    case StateTreeCopyKind::PromoteArray:
        return StateTreeCopyArray(copy, from, fromValue, to, toValue, allocator);
    case StateTreeCopyKind::ObjectHandle:
        break;
    }

    platform::Fatal("StateTree binding copy kind is not a value copy");
}

void StateTreeCopyValues::WriteWeakHandle(void* weakValue, ObjectHandle handle) noexcept {
    const WeakObjectRef<> weak(handle);
    platform::MemoryCopy(weakValue, &weak, sizeof(weak));
}

void StateTreeCopyValues::Promote(ValueKind from, const void* source, ValueKind to,
                                  void* target) noexcept {
    StateTreeWriteNumber(to, StateTreeReadNumber(from, source), target);
}

} // namespace rocks

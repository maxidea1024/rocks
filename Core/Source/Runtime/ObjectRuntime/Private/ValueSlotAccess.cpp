#include <Object/ValueSlotAccess.h>

#include "ErasedSlotHandle.h"
#include <Object/ClassRef.h>
#include <Object/ExternalFieldOps.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <Object/ValueCopy.h>
#include <Platform/Memory.h>

// 묶음 칸 값과 C++ 형식 값 사이의 변환이다(Docs/Design/StateTree 8.2절). 칸 정규형은
// AssignErasedSlot과 같다: 부호 있는 정수·enum은 int64로 부호 확장, 부호 없는 정수·bool은 0 확장,
// 실수는 그 폭의 bit 패턴, 쓰지 않는 칸은 0이다.
namespace rocks::detail {

namespace {

// 정수 T의 칸 bit다. 부호 있는 T는 부호 확장, 부호 없는 T는 0 확장이다.
template <class T>
struct IntegerSlotBits {
    static T From(uint64 bits) noexcept {
        return static_cast<T>(bits);
    }

    static uint64 To(T value) noexcept {
        return static_cast<uint64>(static_cast<int64>(value));
    }
};

struct BoolSlotBits {
    static bool From(uint64 bits) noexcept {
        return bits != 0;
    }

    static uint64 To(bool value) noexcept {
        return value ? 1 : 0;
    }
};

struct Float32SlotBits {
    static float From(uint64 bits) noexcept {
        return platform::BitCast<float>(static_cast<uint32>(bits));
    }

    static uint64 To(float value) noexcept {
        return platform::BitCast<uint32>(value);
    }
};

struct Float64SlotBits {
    static double From(uint64 bits) noexcept {
        return platform::BitCast<double>(bits);
    }

    static uint64 To(double value) noexcept {
        return platform::BitCast<uint64>(value);
    }
};

// bits 칸만 쓰는 종류의 멤버 표다.
template <class T, class Bits>
const ValueSlotAccess& BitsMemberAccess() noexcept {
    static const ValueSlotAccess access{
        &ValueOpsOf<T>(),
        [](const void* slot, void* nativeValue) noexcept -> Result<void> {
            *static_cast<T*>(nativeValue) = Bits::From(static_cast<const ErasedSlot*>(slot)->bits);
            return Result<void>::Success();
        },
        [](void* slot, const void* nativeValue) noexcept -> Result<void> {
            static_cast<ErasedSlot*>(slot)->bits = Bits::To(*static_cast<const T*>(nativeValue));
            return Result<void>::Success();
        }};
    return access;
}

// 형식 지움 배열의 enum 원소(int64) 표다. T는 enum의 underlying이다.
template <class T>
const ValueSlotAccess& EnumElementAccess() noexcept {
    static const ValueSlotAccess access{
        &ValueOpsOf<T>(),
        [](const void* slot, void* nativeValue) noexcept -> Result<void> {
            *static_cast<T*>(nativeValue) = static_cast<T>(*static_cast<const int64*>(slot));
            return Result<void>::Success();
        },
        [](void* slot, const void* nativeValue) noexcept -> Result<void> {
            *static_cast<int64*>(slot) = static_cast<int64>(*static_cast<const T*>(nativeValue));
            return Result<void>::Success();
        }};
    return access;
}

const ValueSlotAccess& WeakMemberAccess() noexcept {
    static const ValueSlotAccess access{
        &ValueOpsOf<WeakObjectRef<Object>>(),
        [](const void* slot, void* nativeValue) noexcept -> Result<void> {
            *static_cast<WeakObjectRef<Object>*>(nativeValue) = WeakObjectRef<Object>(
                ErasedSlotHandleOf(static_cast<const ErasedSlot*>(slot)->guid));
            return Result<void>::Success();
        },
        [](void* slot, const void* nativeValue) noexcept -> Result<void> {
            static_cast<ErasedSlot*>(slot)->guid =
                ErasedSlotGuidOf(static_cast<const WeakObjectRef<Object>*>(nativeValue)->Handle());
            return Result<void>::Success();
        }};
    return access;
}

const ValueSlotAccess& ClassMemberAccess() noexcept {
    static const ValueSlotAccess access{
        &ValueOpsOf<ClassRef<Object>>(),
        [](const void* slot, void* nativeValue) noexcept -> Result<void> {
            *static_cast<ClassRef<Object>*>(nativeValue) =
                ClassRef<Object>(static_cast<const ErasedSlot*>(slot)->guid);
            return Result<void>::Success();
        },
        [](void* slot, const void* nativeValue) noexcept -> Result<void> {
            static_cast<ErasedSlot*>(slot)->guid =
                static_cast<const ClassRef<Object>*>(nativeValue)->Id();
            return Result<void>::Success();
        }};
    return access;
}

const ValueSlotAccess& SoftMemberAccess() noexcept {
    static const ValueSlotAccess access{
        &ValueOpsOf<SoftObjectRef<Object>>(),
        [](const void* slot, void* nativeValue) noexcept -> Result<void> {
            const ErasedSlot& from = *static_cast<const ErasedSlot*>(slot);
            return static_cast<SoftObjectRef<Object>*>(nativeValue)
                ->TryAssign(AssetId{from.guid}, from.text.View());
        },
        [](void* slot, const void* nativeValue) noexcept -> Result<void> {
            ErasedSlot& to = *static_cast<ErasedSlot*>(slot);
            const auto& from = *static_cast<const SoftObjectRef<Object>*>(nativeValue);
            // 경로를 먼저 쓴다 — 할당이 실패하면 asset도 바꾸지 않는다.
            if (auto copied = to.text.TryAssign(from.objectPath.View()); !copied) {
                return copied;
            }

            to.guid = from.asset.value;
            return Result<void>::Success();
        }};
    return access;
}

template <class T>
const ValueSlotAccess* IntegerMemberAccess() noexcept {
    return &BitsMemberAccess<T, IntegerSlotBits<T>>();
}

const ValueSlotAccess* IntegerMemberAccessOf(ValueKind kind) noexcept {
    switch (kind) {
    case ValueKind::Int8:
        return IntegerMemberAccess<int8>();
    case ValueKind::Int16:
        return IntegerMemberAccess<int16>();
    case ValueKind::Int32:
        return IntegerMemberAccess<int32>();
    case ValueKind::Int64:
        return IntegerMemberAccess<int64>();
    case ValueKind::UInt8:
        return IntegerMemberAccess<uint8>();
    case ValueKind::UInt16:
        return IntegerMemberAccess<uint16>();
    case ValueKind::UInt32:
        return IntegerMemberAccess<uint32>();
    case ValueKind::UInt64:
        return IntegerMemberAccess<uint64>();
    default:
        return nullptr;
    }
}

} // namespace

const ValueSlotAccess* MemberValueSlotAccess(ValueKind kind, ValueKind enumUnderlying) noexcept {
    switch (kind) {
    case ValueKind::Bool:
        return &BitsMemberAccess<bool, BoolSlotBits>();
    case ValueKind::Float32:
        return &BitsMemberAccess<float, Float32SlotBits>();
    case ValueKind::Float64:
        return &BitsMemberAccess<double, Float64SlotBits>();
    case ValueKind::Enum:
        // enum 값도 정수와 같은 칸 bit다(enumerator 값의 int64 부호 확장).
        return IntegerMemberAccessOf(enumUnderlying);
    case ValueKind::WeakObjectReference:
        return &WeakMemberAccess();
    case ValueKind::SoftObjectReference:
        return &SoftMemberAccess();
    case ValueKind::ClassReference:
        return &ClassMemberAccess();
    default:
        return IntegerMemberAccessOf(kind);
    }
}

const ValueSlotAccess* EnumElementSlotAccess(ValueKind enumUnderlying) noexcept {
    switch (enumUnderlying) {
    case ValueKind::Int8:
        return &EnumElementAccess<int8>();
    case ValueKind::Int16:
        return &EnumElementAccess<int16>();
    case ValueKind::Int32:
        return &EnumElementAccess<int32>();
    case ValueKind::Int64:
        return &EnumElementAccess<int64>();
    case ValueKind::UInt8:
        return &EnumElementAccess<uint8>();
    case ValueKind::UInt16:
        return &EnumElementAccess<uint16>();
    case ValueKind::UInt32:
        return &EnumElementAccess<uint32>();
    case ValueKind::UInt64:
        return &EnumElementAccess<uint64>();
    default:
        return nullptr;
    }
}

} // namespace rocks::detail

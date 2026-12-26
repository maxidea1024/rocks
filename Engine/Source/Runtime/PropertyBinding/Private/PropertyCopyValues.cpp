#include <Base/NumericLimits.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/SoftObjectRef.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <PropertyBinding/PropertyCopyValues.h>

// property binding 복사 하나의 값 쓰기다(Docs/Design/StateTree 7.7·7.9절).
namespace rocks {

namespace {

static_assert(sizeof(WeakObjectRef<>) == sizeof(ObjectHandle) &&
                  alignof(WeakObjectRef<>) == alignof(ObjectHandle),
              "WeakObjectRef<T> holds only an ObjectHandle for every T");

static_assert(sizeof(SoftObjectRef<>) <= PropertyCopyValues::SlotValueBytes &&
                  alignof(SoftObjectRef<>) <= PropertyCopyValues::SlotValueAlignment,
              "The local slot value must hold the largest slot native type");

// 묶음 칸 값을 거치는 지역 값이다(칸 → 지역 값 → 복사 → 칸 — 8.2절). 할당하지 않는다(Soft 경로
// 문자열만 allocator를 쓴다).
class PropertySlotValue {
public:
    PropertySlotValue(const ValueSlotAccess& access, Allocator& allocator) noexcept
        : access_(access) {
        if (access.native->size > sizeof(storage_) ||
            access.native->alignment > PropertyCopyValues::SlotValueAlignment) {
            platform::Fatal("Property binding slot value does not fit the local buffer");
        }

        access.native->construct(storage_, allocator);
    }

    ~PropertySlotValue() {
        access_.native->destroy(storage_);
    }

    PropertySlotValue(const PropertySlotValue&) = delete;
    PropertySlotValue& operator=(const PropertySlotValue&) = delete;

    Result<void> Load(const void* slot) noexcept {
        return access_.load(slot, storage_);
    }

    Result<void> Store(void* slot) const noexcept {
        return access_.store(slot, storage_);
    }

    void* Data() noexcept {
        return storage_;
    }

private:
    const ValueSlotAccess& access_;
    alignas(
        PropertyCopyValues::SlotValueAlignment) uint8 storage_[PropertyCopyValues::SlotValueBytes];
};

// 승격 중간 값이다. 정수 소스는 integer(넓히기만 있어 정확하다), 실수 소스는 floating이다.
struct PropertyNumber {
    bool real = false;
    int64 integer = 0;
    double floating = 0.0;
};

PropertyNumber PropertyReadNumber(ValueKind kind, const void* value) noexcept {
    PropertyNumber number;
    switch (kind) {
    case ValueKind::Bool:
        number.integer = *static_cast<const bool*>(value) ? 1 : 0;
        break;
    case ValueKind::UInt8:
        number.integer = *static_cast<const uint8*>(value);
        break;
    case ValueKind::UInt16:
        number.integer = *static_cast<const uint16*>(value);
        break;
    case ValueKind::Int8:
        number.integer = *static_cast<const int8*>(value);
        break;
    case ValueKind::Int16:
        number.integer = *static_cast<const int16*>(value);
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
    // enum underlying으로만 온다. 열거자 값의 표현처럼 bit를 그대로 옮긴다(11.8절).
    case ValueKind::UInt64:
        number.integer = static_cast<int64>(*static_cast<const uint64*>(value));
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
        platform::Fatal("Property binding promotion source kind is not a number");
    }

    return number;
}

// 정수 대상 값이다. 실수는 0 쪽으로 자르고 범위로 포화하며 NaN은 0이다(SRD52). 실수 비교 경계는
// 정수 상한을 double로 올린 값이라(int64 상한은 2^63) 경계 안쪽 값만 변환한다.
template <class T>
T PropertyIntegerOf(const PropertyNumber& number) noexcept {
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

void PropertyWriteNumber(ValueKind kind, const PropertyNumber& number, void* target) noexcept {
    switch (kind) {
    case ValueKind::UInt8:
        *static_cast<uint8*>(target) = PropertyIntegerOf<uint8>(number);
        break;
    case ValueKind::Int32:
        *static_cast<int32*>(target) = PropertyIntegerOf<int32>(number);
        break;
    case ValueKind::UInt32:
        *static_cast<uint32*>(target) = PropertyIntegerOf<uint32>(number);
        break;
    case ValueKind::Int64:
        *static_cast<int64*>(target) = PropertyIntegerOf<int64>(number);
        break;
    case ValueKind::Float32:
        *static_cast<float*>(target) =
            number.real ? static_cast<float>(number.floating) : static_cast<float>(number.integer);
        break;
    case ValueKind::Float64:
        *static_cast<double*>(target) =
            number.real ? number.floating : static_cast<double>(number.integer);
        break;
    default:
        platform::Fatal("Property binding promotion target kind is not a number");
    }
}

bool PropertyReadBool(const PropertyCopyEnd& end, const void* value) noexcept {
    return end.readBit != nullptr ? end.readBit(value) : *static_cast<const bool*>(value);
}

const RuntimeValueOps& PropertyOpsOf(const RuntimeValueOps* ops) noexcept {
    if (ops == nullptr || ops->copy == nullptr) {
        platform::Fatal("Property binding copy has no value copy");
    }

    return *ops;
}

// 배열 원소 하나를 옮긴다(두 주소 모두 C++ 형식 값). promoteFrom이 Opaque면 같은 형식(또는 참조
// 파생) 원소의 복사다 — 형식 지움 enum 원소가 낀 복사는 원소 연산이 없는 쪽이 있어 underlying
// 크기만큼 byte로 옮긴다.
Result<void> PropertyCopyElement(const PropertyCopy& copy, const PropertyCopyEnd& from,
                                 const void* source, const PropertyCopyEnd& to, void* target,
                                 Allocator& allocator) noexcept {
    if (copy.promoteFrom != ValueKind::Opaque) {
        PropertyCopyValues::Promote(copy.promoteFrom, source, copy.promoteTo, target);
        return Result<void>::Success();
    }

    if (from.elementSlotAccess != nullptr || to.elementSlotAccess != nullptr) {
        const ValueSlotAccess& access =
            to.elementSlotAccess != nullptr ? *to.elementSlotAccess : *from.elementSlotAccess;
        platform::MemoryCopy(target, source, access.native->size);
        return Result<void>::Success();
    }

    // 참조 파생 원소(WeakObjectRef<S> → WeakObjectRef<T>)는 대상 원소 연산으로 복사한다.
    return PropertyOpsOf(to.elementOps).copy(target, source, allocator);
}

// 원소 하나를 옮긴다. 형식 지움 enum 원소(int64 칸)는 지역 값을 거친다.
Result<void> PropertyCopyElementCells(const PropertyCopy& copy, const PropertyCopyEnd& from,
                                      const void* sourceCell, const PropertyCopyEnd& to,
                                      void* targetCell, Allocator& allocator) noexcept {
    // enum 원소의 underlying 정수는 할당도 실패도 없다.
    alignas(int64) uint8 loaded[sizeof(int64)];
    alignas(int64) uint8 stored[sizeof(int64)];
    const void* source = sourceCell;
    if (from.elementSlotAccess != nullptr) {
        if (auto read = from.elementSlotAccess->load(sourceCell, loaded); !read) {
            return read;
        }

        source = loaded;
    }

    if (to.elementSlotAccess == nullptr) {
        return PropertyCopyElement(copy, from, source, to, targetCell, allocator);
    }

    if (auto copied = PropertyCopyElement(copy, from, source, to, stored, allocator); !copied) {
        return copied;
    }

    return to.elementSlotAccess->store(targetCell, stored);
}

Result<void> PropertyCopyArray(const PropertyCopy& copy, const PropertyCopyEnd& from,
                               void* fromValue, const PropertyCopyEnd& to, void* toValue,
                               Allocator& allocator) noexcept {
    if (from.elementAddress == nullptr || to.elementAddress == nullptr ||
        to.arrayResize == nullptr) {
        platform::Fatal("Property binding array promotion has no element functions");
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
            platform::Fatal("Property binding array promotion target element is missing");
        }

        if (auto copied = PropertyCopyElementCells(copy, from, source, to, target, allocator);
            !copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

// 두 끝 값 주소가 모두 C++ 형식 값(또는 형식 지움 상자)일 때의 복사다.
Result<void> PropertyCopyAddressed(const PropertyCopy& copy, const PropertyCopyEnd& from,
                                   void* fromValue, const PropertyCopyEnd& to, void* toValue,
                                   Allocator& allocator) noexcept {
    switch (copy.kind) {
    case PropertyCopyKind::Struct:
        // 통째 쪽은 ops가 없다 — 멤버 쪽 연산이 같은 형식의 copy다(7.7절).
        return PropertyOpsOf(to.ops != nullptr ? to.ops : from.ops)
            .copy(toValue, fromValue, allocator);
    case PropertyCopyKind::Complex:
        return PropertyOpsOf(to.ops).copy(toValue, fromValue, allocator);
    case PropertyCopyKind::Plain:
        if (to.ops == nullptr) {
            platform::Fatal("Property binding plain copy has no value size");
        }

        platform::MemoryCopy(toValue, fromValue, to.ops->size);
        return Result<void>::Success();
    case PropertyCopyKind::Bit: {
        const bool bit = PropertyReadBool(from, fromValue);
        if (to.writeBit != nullptr) {
            to.writeBit(toValue, bit);
        } else {
            *static_cast<bool*>(toValue) = bit;
        }

        return Result<void>::Success();
    }
    case PropertyCopyKind::Promote:
        if (to.writeBit != nullptr) {
            platform::Fatal("Property binding promotion target is a bit");
        }

        if (from.readBit != nullptr) {
            const bool bit = from.readBit(fromValue);
            PropertyCopyValues::Promote(ValueKind::Bool, &bit, copy.promoteTo, toValue);
        } else {
            PropertyCopyValues::Promote(copy.promoteFrom, fromValue, copy.promoteTo, toValue);
        }

        return Result<void>::Success();
    case PropertyCopyKind::PromoteArray:
        return PropertyCopyArray(copy, from, fromValue, to, toValue, allocator);
    case PropertyCopyKind::BagContainer:
        if (to.erasedCopy == nullptr) {
            platform::Fatal("Property binding bag container copy has no copy function");
        }

        return to.erasedCopy(toValue, fromValue);
    case PropertyCopyKind::ObjectHandle:
    case PropertyCopyKind::ObjectSoft:
        break;
    }

    platform::Fatal("Property binding copy kind is not a value copy");
}

// 대상이 칸이면 지역 값에 쓴 뒤 칸에 넣는다(실패하면 칸은 그대로다).
Result<void> PropertyCopyToEnd(const PropertyCopy& copy, const PropertyCopyEnd& from,
                               void* fromValue, const PropertyCopyEnd& to, void* toValue,
                               Allocator& allocator) noexcept {
    if (to.slotAccess == nullptr) {
        return PropertyCopyAddressed(copy, from, fromValue, to, toValue, allocator);
    }

    PropertySlotValue staged(*to.slotAccess, allocator);
    if (auto copied = PropertyCopyAddressed(copy, from, fromValue, to, staged.Data(), allocator);
        !copied) {
        return copied;
    }

    return staged.Store(toValue);
}

} // namespace

Result<void> PropertyCopyValues::Copy(const PropertyCopy& copy, const PropertyCopyEnd& from,
                                      void* fromValue, const PropertyCopyEnd& to, void* toValue,
                                      Allocator& allocator) noexcept {
    if (from.slotAccess == nullptr) {
        return PropertyCopyToEnd(copy, from, fromValue, to, toValue, allocator);
    }

    PropertySlotValue loaded(*from.slotAccess, allocator);
    if (auto read = loaded.Load(fromValue); !read) {
        return read;
    }

    return PropertyCopyToEnd(copy, from, loaded.Data(), to, toValue, allocator);
}

ObjectHandle PropertyCopyValues::ReadStrongHandle(const void* strongValue) noexcept {
    static_assert(sizeof(ObjectRef<>) == sizeof(ObjectHandle));
    ObjectHandle handle;
    platform::MemoryCopy(&handle, strongValue, sizeof(handle));
    return handle;
}

void PropertyCopyValues::WriteWeakHandle(const PropertyCopyEnd& to, void* weakValue,
                                         ObjectHandle handle) noexcept {
    const WeakObjectRef<> weak(handle);
    if (to.slotAccess != nullptr) {
        if (!to.slotAccess->store(weakValue, &weak)) {
            platform::Fatal("Property binding weak slot store can't fail");
        }

        return;
    }

    platform::MemoryCopy(weakValue, &weak, sizeof(weak));
}

void PropertyCopyValues::Promote(ValueKind from, const void* source, ValueKind to,
                                 void* target) noexcept {
    PropertyWriteNumber(to, PropertyReadNumber(from, source), target);
}

} // namespace rocks

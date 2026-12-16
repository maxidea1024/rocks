#include <Object/PropertyBag.h>

#include <Core/Guid.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ExternalFieldOps.h>
#include <Object/PropertyBagLayouts.h>
#include <Object/TypeRegistry.h>
#include <Platform/Memory.h>

#include "PropertyBagValueRules.h"

// 매개변수 묶음 값이다(Docs/Design/StateTree/02-PropertyBag.ko.md 2.1·2.2·2.8절 — 서술 변경, 같은
// id 값 옮기기·변환, 단일 값 읽기·쓰기). 멤버 값은 런타임 struct 값 칸(detail::ErasedStructSlots)과
// 상자 저장소(Name·Text·struct — 칸 structure)로 직접 다룬다. 경로 연산·codec은 SR0b다.
namespace rocks {

namespace {

using detail::ErasedSlot;

// 칸의 수 종류 판정이다(UE IsNumericType — Bool 포함, enum은 따로).
bool BagIsSigned(ValueKind kind) noexcept {
    return kind == ValueKind::Int8 || kind == ValueKind::Int16 || kind == ValueKind::Int32 ||
           kind == ValueKind::Int64;
}

bool BagIsUnsigned(ValueKind kind) noexcept {
    return kind == ValueKind::UInt8 || kind == ValueKind::UInt16 || kind == ValueKind::UInt32 ||
           kind == ValueKind::UInt64;
}

bool BagIsFloat(ValueKind kind) noexcept {
    return kind == ValueKind::Float32 || kind == ValueKind::Float64;
}

bool BagIsNumeric(ValueKind kind) noexcept {
    return kind == ValueKind::Bool || BagIsSigned(kind) || BagIsUnsigned(kind) || BagIsFloat(kind);
}

// 칸의 수를 세 표현으로 읽는다(UE GetPropertyAsInt64·UInt64·Double — 실수는 0 쪽으로 자른다).
double BagSlotAsDouble(ValueKind kind, const ErasedSlot& slot) noexcept {
    if (kind == ValueKind::Float32) {
        return static_cast<double>(platform::BitCast<float>(static_cast<uint32>(slot.bits)));
    }

    if (kind == ValueKind::Float64) {
        return platform::BitCast<double>(slot.bits);
    }

    if (BagIsUnsigned(kind) || kind == ValueKind::Bool) {
        return static_cast<double>(slot.bits);
    }

    return static_cast<double>(static_cast<int64>(slot.bits));
}

// double을 정수 범위 [low, high]로 자를 수 있는지다(NaN·범위 밖은 거짓).
bool BagDoubleFits(double value, double low, double high) noexcept {
    return value == value && value >= low && value <= high;
}

bool BagSlotAsInt64(ValueKind kind, const ErasedSlot& slot, int64& out) noexcept {
    if (BagIsFloat(kind)) {
        const double value = BagSlotAsDouble(kind, slot);
        // int64 범위(2^63 미만)다.
        constexpr double Limit = 9223372036854775808.0;
        if (!BagDoubleFits(value, -Limit, Limit) || value == Limit) {
            return false;
        }

        out = static_cast<int64>(value);
        return true;
    }

    if (BagIsUnsigned(kind) && slot.bits > static_cast<uint64>(NumericLimits<int64>::Max())) {
        return false;
    }

    out = static_cast<int64>(slot.bits);
    return true;
}

bool BagSlotAsUInt64(ValueKind kind, const ErasedSlot& slot, uint64& out) noexcept {
    if (BagIsFloat(kind)) {
        const double value = BagSlotAsDouble(kind, slot);
        // uint64 범위(2^64 미만)다.
        constexpr double Limit = 18446744073709551616.0;
        if (!BagDoubleFits(value, 0.0, Limit) || value == Limit) {
            return false;
        }

        out = static_cast<uint64>(value);
        return true;
    }

    if (BagIsSigned(kind) && static_cast<int64>(slot.bits) < 0) {
        return false;
    }

    out = slot.bits;
    return true;
}

// 정수 종류의 범위다.
void BagSignedRange(ValueKind kind, int64& low, int64& high) noexcept {
    switch (kind) {
    case ValueKind::Int8:
        low = NumericLimits<int8>::Min();
        high = NumericLimits<int8>::Max();
        return;
    case ValueKind::Int16:
        low = NumericLimits<int16>::Min();
        high = NumericLimits<int16>::Max();
        return;
    case ValueKind::Int32:
        low = NumericLimits<int32>::Min();
        high = NumericLimits<int32>::Max();
        return;
    default:
        low = NumericLimits<int64>::Min();
        high = NumericLimits<int64>::Max();
        return;
    }
}

uint64 BagUnsignedMax(ValueKind kind) noexcept {
    switch (kind) {
    case ValueKind::UInt8:
        return NumericLimits<uint8>::Max();
    case ValueKind::UInt16:
        return NumericLimits<uint16>::Max();
    case ValueKind::UInt32:
        return NumericLimits<uint32>::Max();
    default:
        return NumericLimits<uint64>::Max();
    }
}

// 칸 from(종류 fromKind)의 수를 종류 toKind 칸 to에 쓴다(UE SetPropertyFromDouble·Int64·UInt64
// 변환 — 대상이 실수면 double, 부호 없는 정수면 uint64, 그 밖이면 int64를 거친다). 범위 밖은 거짓
// (Rocks는 자르지 않는다 — 2.8절 5).
bool BagConvertNumber(ValueKind fromKind, const ErasedSlot& from, ValueKind toKind,
                      ErasedSlot& to) noexcept {
    const double number = BagSlotAsDouble(fromKind, from);
    if (toKind == ValueKind::Bool) {
        // NaN은 참·거짓 어느 쪽도 아니다(UE는 참으로 본다 — 2.12절).
        if (number != number) {
            return false;
        }

        to.bits = number != 0.0 ? 1 : 0;
        return true;
    }

    if (BagIsFloat(toKind)) {
        const double value = number;
        // Float32 범위 밖의 유한 값은 무한대로 바꾸지 않는다(정수와 같은 Overflow 규칙).
        constexpr double Float32Max = 3.4028234663852886e38;
        if (toKind == ValueKind::Float32 && value == value && value - value == 0.0 &&
            (value > Float32Max || value < -Float32Max)) {
            return false;
        }

        to.bits = toKind == ValueKind::Float32
                      ? platform::BitCast<uint32>(static_cast<float>(value))
                      : platform::BitCast<uint64>(value);
        return true;
    }

    if (BagIsUnsigned(toKind)) {
        uint64 value = 0;
        if (!BagSlotAsUInt64(fromKind, from, value) || value > BagUnsignedMax(toKind)) {
            return false;
        }

        to.bits = value;
        return true;
    }

    int64 value = 0;
    int64 low = 0;
    int64 high = 0;
    BagSignedRange(toKind, low, high);
    if (!BagSlotAsInt64(fromKind, from, value) || value < low || value > high) {
        return false;
    }

    to.bits = static_cast<uint64>(value);
    return true;
}

// 같은 형식 칸의 깊은 복사다(struct·상자는 값 연산 copy — 대상 저장소 그대로, 그 밖은 칸 값).
Result<void> BagCopySlot(const ErasedSlot& from, ErasedSlot& to, Allocator& allocator) noexcept {
    if (from.structure != nullptr) {
        if (to.structure == nullptr || to.inner == nullptr || to.inner->copy == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return to.inner->copy(to.structure, from.structure, allocator);
    }

    if (auto copied = to.text.TryAssign(from.text.View()); !copied) {
        return copied;
    }

    to.bits = from.bits;
    to.guid = from.guid;
    to.localized = from.localized.Clone();
    return Result<void>::Success();
}

// 형식 지움 컨테이너 상자인지다(2.3절 상자 표 — struct·enum 원소 Array는 ErasedArray, Name 원소가
// 아닌 Set과 모든 Map은 ErasedMap).
bool BagIsErasedArray(const PropertyBagPropertyDesc& desc) noexcept {
    return desc.container == PropertyBagContainerType::Array &&
           (desc.valueType == PropertyBagPropertyType::Struct ||
            desc.valueType == PropertyBagPropertyType::Enum);
}

bool BagIsErasedMap(const PropertyBagPropertyDesc& desc) noexcept {
    return desc.container == PropertyBagContainerType::Map ||
           (desc.container == PropertyBagContainerType::Set &&
            desc.valueType != PropertyBagPropertyType::Name);
}

// 형식 지움 Array 상자를 대상 상자의 원소 형식 그대로 깊은 복사한다. inner는 대상 배치의 struct 값
// 연산이다(enum 원소면 nullptr). 상자 값 연산 copy는 원천 상자의 형식(원천 배치가 소유한 struct 값
// 연산)을 옮기므로 배치 사이에는 쓰지 않는다 — 원천 배치가 거둬지면 매달린다(2.13절). 새 배열에
// 만든 뒤 교환한다(실패면 대상 그대로).
Result<void> BagCopyErasedArray(const detail::ErasedArray& from, detail::ErasedArray& to,
                                const RuntimeValueOps* inner) noexcept {
    if (from.IsStruct() != (inner != nullptr) || to.IsStruct() != (inner != nullptr) ||
        (inner == nullptr && (from.EnumType() != to.EnumType() || !to.HasElementType()))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    detail::ErasedArray staged(to.GetAllocator());
    if (inner != nullptr) {
        staged.SetStructElements(*inner);
    } else {
        staged.SetEnumElements(to.EnumType());
    }

    if (from.Size() != 0) {
        if (auto reserved = staged.Reserve(from.Size()); !reserved) {
            return reserved;
        }
    }

    for (usize index = 0; index < from.Size(); ++index) {
        if (auto appended = staged.AppendDefault(); !appended) {
            return appended;
        }

        if (inner != nullptr) {
            if (auto copied = inner->copy(staged.StructAt(index), from.StructAt(index),
                                          staged.GetAllocator());
                !copied) {
                return copied;
            }
        } else {
            staged.SetEnumAt(index, from.EnumAt(index));
        }
    }

    to.Swap(staged);
    return Result<void>::Success();
}

// 형식 지움 칸 하나를 to(대상 상자 allocator)에 깊은 복사한다(struct 값은 대상 배치의 inner로
// 만든다).
Result<void> BagCopyErasedSlot(const ErasedSlot& from, ErasedSlot& to,
                               const RuntimeValueOps* inner) noexcept {
    to.bits = from.bits;
    to.guid = from.guid;
    to.localized = from.localized.Clone();
    if (auto copied = to.text.TryAssign(from.text.View()); !copied) {
        return copied;
    }

    if (from.structure == nullptr) {
        return Result<void>::Success();
    }

    if (inner == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = to.text.GetAllocator();
    if (auto made = detail::MakeErasedStructSlot(*inner, allocator, to); !made) {
        return made;
    }

    return inner->copy(to.structure, from.structure, allocator);
}

// 형식 지움 Set·Map 상자를 대상 상자의 형식(대상 배치의 필드 스키마 — 파생 대상으로 옮겨도 대상
// type) 그대로 깊은 복사한다. inner는 대상 배치의 struct 값 연산이다(struct 값 Map만). 칸 표현은
// 종류만으로 정해지므로 종류가 같으면 칸을 그대로 옮긴다. 새 상자에 만든 뒤 교환한다.
Result<void> BagCopyErasedMap(const detail::ErasedMap& from, detail::ErasedMap& to,
                              const RuntimeValueOps* inner) noexcept {
    const detail::ErasedMapShape& shape = to.Shape();
    if (!to.HasShape() || from.IsSet() != shape.set || from.Shape().key.kind != shape.key.kind ||
        from.Shape().value.kind != shape.value.kind) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    detail::ErasedMap staged(to.GetAllocator());
    staged.SetShape(shape);
    if (shape.set) {
        if (auto reserved = staged.Set().Reserve(from.Count()); !reserved) {
            return reserved;
        }

        for (const ErasedSlot& element : from.Set()) {
            ErasedSlot copy = staged.MakeSlot();
            if (auto copied = BagCopyErasedSlot(element, copy, nullptr); !copied) {
                return copied;
            }

            if (auto added = staged.Set().Add(Move(copy)); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    } else {
        if (auto reserved = staged.Map().Reserve(from.Count()); !reserved) {
            return reserved;
        }

        for (auto entry : from.Map()) {
            ErasedSlot key = staged.MakeSlot();
            ErasedSlot value = staged.MakeSlot();
            if (auto copied = BagCopyErasedSlot(entry.key, key, nullptr); !copied) {
                return copied;
            }

            if (auto copied = BagCopyErasedSlot(entry.value, value, inner); !copied) {
                return copied;
            }

            if (auto added = staged.Map().Insert(Move(key), Move(value)); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    to.Swap(staged);
    return Result<void>::Success();
}

// 호환 멤버의 깊은 복사다(형식 지움 컨테이너는 대상 배치 형식으로 원소마다, 그 밖은 BagCopySlot).
Result<void> BagCopyMember(const ErasedSlot& from, const PropertyBagLayout& toLayout, usize toIndex,
                           ErasedSlot& to, Allocator& allocator) noexcept {
    const PropertyBagPropertyDesc& target = toLayout.Descs()[toIndex];
    if (BagIsErasedArray(target)) {
        return BagCopyErasedArray(*static_cast<const detail::ErasedArray*>(from.structure),
                                  *static_cast<detail::ErasedArray*>(to.structure),
                                  toLayout.StructOps(toIndex));
    }

    if (BagIsErasedMap(target)) {
        return BagCopyErasedMap(*static_cast<const detail::ErasedMap*>(from.structure),
                                *static_cast<detail::ErasedMap*>(to.structure),
                                toLayout.StructOps(toIndex));
    }

    return BagCopySlot(from, to, allocator);
}

// 같은 형식인지다(UE CompatibleType — 종류·enum·struct ID 같음, Object·SoftObject는 원천 대상이
// 대상 대상을 만족(클래스 파생·interface 구현 — SatisfiesReference, interface끼리는 기반 interface
// 사슬), Class는 원천 Base가 대상 Base의
// 파생 — UE는 Class를 보지 않는다, 2.8절 5). 판정은 두 배치가 쥔 형식 lease로 한다.
bool BagCompatible(const PropertyBagLayout& fromLayout, usize fromIndex,
                   const PropertyBagLayout& toLayout, usize toIndex) noexcept {
    const PropertyBagPropertyDesc& from = fromLayout.Descs()[fromIndex];
    const PropertyBagPropertyDesc& to = toLayout.Descs()[toIndex];
    if (from.container != to.container || from.valueType != to.valueType ||
        from.keyType != to.keyType || from.keyTypeId != to.keyTypeId) {
        return false;
    }

    if (from.valueTypeId == to.valueTypeId) {
        return true;
    }

    const TypeLease& source = fromLayout.MemberTypeLease(fromIndex);
    const TypeLease& target = toLayout.MemberTypeLease(toIndex);
    switch (to.valueType) {
    case PropertyBagPropertyType::Object:
    case PropertyBagPropertyType::SoftObject:
        // interface 대상은 기반 interface 사슬로 본다(구현 클래스가 파생 interface를 구현하면
        // 기반 interface도 구현한다). 클래스 대상은 클래스 파생·interface 구현이다.
        if (source.Kind() == TypeKind::Interface) {
            return target.Kind() == TypeKind::Interface && source.IsA(to.valueTypeId);
        }

        return source.SatisfiesReference(target);
    case PropertyBagPropertyType::Class:
        return source.IsA(to.valueTypeId);
    default:
        // enum·struct는 같은 ID만이다(위). type id가 없는 종류는 늘 같다(위).
        return false;
    }
}

// 원천 멤버 하나를 대상 멤버로 옮긴다(호환이면 복사, 둘 다 단일 수면 변환, Object·Class끼리는
// cast 가능일 때 값 그대로). 옮겼으면 참, 형식이 맞지 않으면 거짓이다(할당 실패는 오류).
Result<bool> BagMoveMember(const PropertyBagLayout& fromLayout, usize fromIndex,
                           const ErasedSlot& from, const PropertyBagLayout& toLayout, usize toIndex,
                           ErasedSlot& to, Allocator& allocator) noexcept {
    const PropertyBagPropertyDesc& source = fromLayout.Descs()[fromIndex];
    const PropertyBagPropertyDesc& target = toLayout.Descs()[toIndex];
    if (BagCompatible(fromLayout, fromIndex, toLayout, toIndex)) {
        if (auto copied = BagCopyMember(from, toLayout, toIndex, to, allocator); !copied) {
            return Result<bool>::Failure(copied.Error());
        }

        return Result<bool>::Success(true);
    }

    if (source.container != PropertyBagContainerType::None ||
        target.container != PropertyBagContainerType::None) {
        return Result<bool>::Success(false);
    }

    const ValueKind fromKind = fromLayout.MemberType(fromIndex).kind;
    const ValueKind toKind = toLayout.MemberType(toIndex).kind;
    if (BagIsNumeric(fromKind) && BagIsNumeric(toKind)) {
        return Result<bool>::Success(BagConvertNumber(fromKind, from, toKind, to));
    }

    return Result<bool>::Success(false);
}

// 원천 값의 멤버를 대상 값으로 옮긴다(byId면 id, 아니면 이름 짝 — 짝 없는 원천은 건너뛰지 않는다,
// 맞지 않는 짝의 원천 id만 skipped에 더한다).
Result<void> BagCopyMatching(const PropertyBagLayout& fromLayout, const void* fromValue,
                             const PropertyBagLayout& toLayout, void* toValue, bool byId,
                             Array<Guid>* skipped, Allocator& allocator) noexcept {
    const ErasedSlot* fromSlots = detail::ErasedStructSlots(fromValue);
    ErasedSlot* toSlots = detail::ErasedStructSlots(toValue);
    for (usize index = 0; index < fromLayout.PropertyCount(); ++index) {
        const PropertyBagPropertyDesc& source = fromLayout.Descs()[index];
        const usize match =
            byId ? toLayout.FindById(source.id) : toLayout.FindByName(source.name.View());
        if (match == PropertyBagLayout::NoProperty) {
            continue;
        }

        auto moved = BagMoveMember(fromLayout, index, fromSlots[index], toLayout, match,
                                   toSlots[match], allocator);
        if (!moved) {
            return Result<void>::Failure(moved.Error());
        }

        if (!moved.Value() && skipped != nullptr) {
            if (auto added = skipped->TryPushBack(source.id); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

// 서술 목록 사본이다(변경 함수가 고친 뒤 Rebuild에 넘긴다).
Result<void> BagCopyDescs(Span<const PropertyBagPropertyDesc> descs,
                          Array<PropertyBagPropertyDesc>& out, Allocator& allocator) noexcept {
    if (auto reserved = out.TryReserve(out.Size() + descs.Size()); !reserved) {
        return reserved;
    }

    for (const PropertyBagPropertyDesc& desc : descs) {
        PropertyBagPropertyDesc copy(allocator);
        if (auto copied = copy.TryCopyFrom(desc); !copied) {
            return copied;
        }

        static_cast<void>(out.TryPushBack(Move(copy))); // 예약했다
    }

    return Result<void>::Success();
}

usize BagFindName(Span<const PropertyBagPropertyDesc> descs, StringView name) noexcept {
    for (usize index = 0; index < descs.Size(); ++index) {
        if (NameTextEquals(descs[index].name.View(), name)) {
            return index;
        }
    }

    return PropertyBagLayout::NoProperty;
}

void BagSetReason(PropertyBagError* reason, PropertyBagError value) noexcept {
    if (reason != nullptr) {
        *reason = value;
    }
}

// 이름 끝의 UE 번호 접미사(`_N` — N은 0 또는 0으로 시작하지 않는 숫자)를 떼어 base와 다음 번호를
// 정한다(UE DuplicateProperty — 번호 없는 이름은 _2부터, 있으면 N + 1부터).
void BagSplitNumber(StringView name, StringView& base, uint64& next) noexcept {
    base = name;
    next = 2;
    usize digits = 0;
    while (digits < name.ByteCount()) {
        const char value = name.Data()[name.ByteCount() - 1 - digits];
        if (value < '0' || value > '9') {
            break;
        }

        ++digits;
    }

    // uint64를 넘지 않는 자릿수만 번호로 본다.
    constexpr usize MaxNumberDigits = 18;
    const usize underscore = name.ByteCount() - digits - 1;
    if (digits == 0 || digits > MaxNumberDigits || digits == name.ByteCount() ||
        name.Data()[underscore] != '_' || (digits > 1 && name.Data()[underscore + 1] == '0')) {
        return;
    }

    uint64 number = 0;
    for (usize index = underscore + 1; index < name.ByteCount(); ++index) {
        number = number * 10 + static_cast<uint64>(name.Data()[index] - '0');
    }

    base = StringView(name.Data(), underscore);
    next = number + 1 > 2 ? number + 1 : 2;
}

bool BagIsContainer(ValueKind kind) noexcept {
    return kind == ValueKind::Array || kind == ValueKind::Set || kind == ValueKind::Map;
}

} // namespace

namespace detail {

Result<void> CheckPropertyBagLookup(const ValueType& type, const FieldValue& value) noexcept {
    if (value.kind != type.kind || !value.present ||
        (type.kind == ValueKind::Enum && value.type != type.type)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<void>::Success();
}

Result<void> CheckPropertyBagValue(TypeRegistry& types, const TypeLease& typeLease,
                                   const ValueType& type, const FieldValue& value) noexcept {
    if (auto shaped = CheckPropertyBagLookup(type, value); !shaped) {
        return shaped;
    }

    // 좁은 수 종류의 범위 밖 값은 Overflow다(칸 변환은 범위를 보지 않는다).
    if (BagIsSigned(type.kind)) {
        int64 low = 0;
        int64 high = 0;
        BagSignedRange(type.kind, low, high);
        if (value.signedInteger < low || value.signedInteger > high) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }
    } else if (BagIsUnsigned(type.kind) && value.unsignedInteger > BagUnsignedMax(type.kind)) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    // enum은 선언된 값(Flags는 선언 비트의 OR)만 받는다 — 저장·복원과 같은 규칙.
    if (type.kind == ValueKind::Enum &&
        !IsDeclaredEnumValue(typeLease.Enum(), value.signedInteger)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // Class 값은 Base의 파생이어야 한다(UE SetValueClass — 0은 null).
    if (type.kind == ValueKind::ClassReference && value.guid != TypeId{}) {
        auto derived = types.AcquireDerivedClass(value.guid, type.type);
        if (!derived) {
            return Result<void>::Failure(derived.Error() == ErrorCode::InvalidArgument
                                             ? ErrorCode::TypeMismatch
                                             : derived.Error());
        }
    }

    return Result<void>::Success();
}

int64 PropertyBagEnumDefault(const TypeLease& typeLease) noexcept {
    return EnumReplacementValue(typeLease.Enum(), 0);
}

} // namespace detail

Span<const PropertyBagPropertyDesc> PropertyBag::Descs() const noexcept {
    const PropertyBagLayout* layout = Layout();
    return layout != nullptr ? layout->Descs() : Span<const PropertyBagPropertyDesc>();
}

const PropertyBagPropertyDesc* PropertyBag::FindDescById(Guid id) const noexcept {
    const PropertyBagLayout* layout = Layout();
    const usize index = layout != nullptr ? layout->FindById(id) : PropertyBagLayout::NoProperty;
    return index == PropertyBagLayout::NoProperty ? nullptr : &layout->Descs()[index];
}

const PropertyBagPropertyDesc* PropertyBag::FindDescByName(StringView name) const noexcept {
    const PropertyBagLayout* layout = Layout();
    const usize index =
        layout != nullptr ? layout->FindByName(name) : PropertyBagLayout::NoProperty;
    return index == PropertyBagLayout::NoProperty ? nullptr : &layout->Descs()[index];
}

Result<PropertyBag> PropertyBag::TryClone(Allocator& allocator) const noexcept {
    auto value = value_.TryClone(allocator);
    if (!value) {
        return Result<PropertyBag>::Failure(value.Error());
    }

    PropertyBag clone;
    clone.value_ = Move(value.Value());
    return Result<PropertyBag>::Success(Move(clone));
}

Result<void> PropertyBag::EmplaceLayout(TypeLease layout, Allocator& allocator) noexcept {
    if (PropertyBagLayoutOf(layout) == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    InstancedStruct<> next;
    if (auto made = next.Emplace(Move(layout), allocator); !made) {
        return made;
    }

    value_ = Move(next);
    return Result<void>::Success();
}

Result<void> PropertyBag::Rebuild(TypeRegistry& types, Allocator& allocator,
                                  Span<const PropertyBagPropertyDesc> descs, Array<Guid>* skipped,
                                  PropertyBagError* reason) noexcept {
    BagSetReason(reason, PropertyBagError::None);
    if (descs.Size() == 0) {
        value_.Reset();
        return Result<void>::Success();
    }

    auto lease = types.PropertyBags().Acquire(descs, reason);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    InstancedStruct<> next;
    if (auto made = next.Emplace(Move(lease.Value()), allocator); !made) {
        return made;
    }

    const PropertyBagLayout* to = PropertyBagLayoutOf(next.Type());
    const PropertyBagLayout* from = Layout();
    if (from != nullptr) {
        if (auto moved =
                BagCopyMatching(*from, value_.Data(), *to, next.Data(), true, skipped, allocator);
            !moved) {
            return moved;
        }
    }

    value_ = Move(next);
    return Result<void>::Success();
}

Result<void> PropertyBag::MigrateTo(TypeRegistry& types, Allocator& allocator,
                                    Span<const PropertyBagPropertyDesc> descs, Array<Guid>* skipped,
                                    PropertyBagError* reason) noexcept {
    return Rebuild(types, allocator, descs, skipped, reason);
}

Result<void> PropertyBag::AddProperties(TypeRegistry& types, Allocator& allocator,
                                        Span<const PropertyBagPropertyDesc> descs, bool overwrite,
                                        PropertyBagError* reason) noexcept {
    Array<PropertyBagPropertyDesc> next(allocator);
    if (auto copied = BagCopyDescs(Descs(), next, allocator); !copied) {
        return copied;
    }

    for (const PropertyBagPropertyDesc& desc : descs) {
        PropertyBagPropertyDesc added(allocator);
        if (auto copied = added.TryCopyFrom(desc); !copied) {
            return copied;
        }

        if (added.id == Guid{}) {
            auto made = TryNewGuid();
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            added.id = made.Value();
        }

        const usize existing = BagFindName(next.View(), added.name.View());
        if (existing != PropertyBagLayout::NoProperty) {
            if (!overwrite) {
                BagSetReason(reason, PropertyBagError::DuplicateName);
                return Result<void>::Failure(ErrorCode::AlreadyExists);
            }

            // 덮어쓰기는 같은 자리·같은 id다(값은 옮기기 규칙 — UE bOverwrite).
            added.id = next[existing].id;
            next[existing] = Move(added);
            continue;
        }

        if (auto pushed = next.TryPushBack(Move(added)); !pushed) {
            return pushed;
        }
    }

    return Rebuild(types, allocator, next.View(), nullptr, reason);
}

Result<void> PropertyBag::RemoveProperties(TypeRegistry& types, Allocator& allocator,
                                           Span<const StringView> names,
                                           PropertyBagError* reason) noexcept {
    Array<PropertyBagPropertyDesc> next(allocator);
    if (auto copied = BagCopyDescs(Descs(), next, allocator); !copied) {
        return copied;
    }

    for (StringView name : names) {
        const usize index = BagFindName(next.View(), name);
        if (index == PropertyBagLayout::NoProperty) {
            BagSetReason(reason, PropertyBagError::PropertyNotFound);
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        static_cast<void>(next.TryRemoveAt(index));
    }

    return Rebuild(types, allocator, next.View(), nullptr, reason);
}

Result<void> PropertyBag::RenameProperty(TypeRegistry& types, Allocator& allocator, StringView from,
                                         StringView to, PropertyBagError* reason) noexcept {
    Array<PropertyBagPropertyDesc> next(allocator);
    if (auto copied = BagCopyDescs(Descs(), next, allocator); !copied) {
        return copied;
    }

    const usize index = BagFindName(next.View(), from);
    if (index == PropertyBagLayout::NoProperty) {
        BagSetReason(reason, PropertyBagError::PropertyNotFound);
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const usize other = BagFindName(next.View(), to);
    if (other != PropertyBagLayout::NoProperty && other != index) {
        BagSetReason(reason, PropertyBagError::DuplicateName);
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto renamed = next[index].name.TryAssign(to); !renamed) {
        return renamed;
    }

    return Rebuild(types, allocator, next.View(), nullptr, reason);
}

Result<void> PropertyBag::ReorderProperty(TypeRegistry& types, Allocator& allocator,
                                          StringView source, StringView target, bool insertBefore,
                                          PropertyBagError* reason) noexcept {
    Array<PropertyBagPropertyDesc> next(allocator);
    if (auto copied = BagCopyDescs(Descs(), next, allocator); !copied) {
        return copied;
    }

    const usize from = BagFindName(next.View(), source);
    const usize anchor = BagFindName(next.View(), target);
    if (from == PropertyBagLayout::NoProperty || anchor == PropertyBagLayout::NoProperty) {
        BagSetReason(reason, PropertyBagError::PropertyNotFound);
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (from == anchor) {
        BagSetReason(reason, PropertyBagError::None);
        return Result<void>::Success();
    }

    PropertyBagPropertyDesc moved = Move(next[from]);
    static_cast<void>(next.TryRemoveAt(from));
    // 뺀 뒤의 target 자리다(source가 앞에 있었으면 한 칸 당겨진다).
    const usize shifted = from < anchor ? anchor - 1 : anchor;
    const usize at = insertBefore ? shifted : shifted + 1;
    if (auto inserted = next.TryInsert(Move(moved), at); !inserted) {
        return inserted;
    }

    return Rebuild(types, allocator, next.View(), nullptr, reason);
}

Result<void> PropertyBag::DuplicateProperty(TypeRegistry& types, Allocator& allocator,
                                            StringView name, String* newName,
                                            PropertyBagError* reason) noexcept {
    const PropertyBagLayout* layout = Layout();
    const usize index =
        layout != nullptr ? layout->FindByName(name) : PropertyBagLayout::NoProperty;
    if (index == PropertyBagLayout::NoProperty) {
        BagSetReason(reason, PropertyBagError::PropertyNotFound);
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    PropertyBagPropertyDesc copy(allocator);
    if (auto copied = copy.TryCopyFrom(layout->Descs()[index]); !copied) {
        return copied;
    }

    copy.id = Guid{};
    if (newName != nullptr && newName->ByteCount() != 0) {
        if (auto named = copy.name.TryAssign(newName->View()); !named) {
            return named;
        }
    } else {
        // UE: 번호를 올리며 빈 이름을 찾는다(Speed → Speed_2, Speed_2 → Speed_3).
        StringView base;
        uint64 number = 0;
        BagSplitNumber(name, base, number);
        StringBuilder<64> candidate(allocator);
        do {
            candidate.Clear();
            if (auto formatted = candidate.TryAppendFormat("{}_{}", base, number); !formatted) {
                return formatted;
            }

            ++number;
        } while (layout->FindByName(candidate.View()) != PropertyBagLayout::NoProperty);

        if (auto named = copy.name.TryAssign(candidate.View()); !named) {
            return named;
        }
    }

    const Guid sourceId = layout->Descs()[index].id;
    String added(allocator);
    if (auto kept = added.TryAssign(copy.name.View()); !kept) {
        return kept;
    }

    // 더한 뒤 원천 값을 복사한다(UE CopyCompleteValue). 더하기가 실패하면 이 값은 그대로다.
    PropertyBag staged;
    if (auto cloned = TryClone(allocator); !cloned) {
        return Result<void>::Failure(cloned.Error());
    } else {
        staged = Move(cloned.Value());
    }

    if (auto made = staged.AddProperties(
            types, allocator, Span<const PropertyBagPropertyDesc>(&copy, 1), false, reason);
        !made) {
        return made;
    }

    const PropertyBagLayout* to = staged.Layout();
    const usize from = to->FindById(sourceId);
    const usize target = to->FindByName(added.View());
    ErasedSlot* slots = detail::ErasedStructSlots(staged.value_.Data());
    if (auto copied = BagCopySlot(slots[from], slots[target], allocator); !copied) {
        return copied;
    }

    if (newName != nullptr) {
        if (auto named = newName->TryAssign(added.View()); !named) {
            return named;
        }
    }

    *this = Move(staged);
    return Result<void>::Success();
}

Result<void> PropertyBag::CopyMatchingValuesById(const PropertyBag& source,
                                                 Array<Guid>* skipped) noexcept {
    const PropertyBagLayout* from = source.Layout();
    const PropertyBagLayout* to = Layout();
    if (from == nullptr || to == nullptr) {
        return Result<void>::Success();
    }

    return BagCopyMatching(*from, source.value_.Data(), *to, value_.Data(), true, skipped,
                           *value_.GetAllocator());
}

Result<void> PropertyBag::CopyMatchingValuesByName(const PropertyBag& source,
                                                   Array<Guid>* skipped) noexcept {
    const PropertyBagLayout* from = source.Layout();
    const PropertyBagLayout* to = Layout();
    if (from == nullptr || to == nullptr) {
        return Result<void>::Success();
    }

    return BagCopyMatching(*from, source.value_.Data(), *to, value_.Data(), false, skipped,
                           *value_.GetAllocator());
}

Result<usize> PropertyBag::MemberIndex(StringView name) const noexcept {
    const PropertyBagLayout* layout = Layout();
    const usize index =
        layout != nullptr ? layout->FindByName(name) : PropertyBagLayout::NoProperty;
    if (index == PropertyBagLayout::NoProperty) {
        return Result<usize>::Failure(ErrorCode::NotFound);
    }

    return Result<usize>::Success(index);
}

Result<void> PropertyBag::GetValue(StringView name, FieldValue& out) const noexcept {
    auto index = MemberIndex(name);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    const PropertyBagLayout& layout = *Layout();
    const ValueType& type = layout.MemberType(index.Value());
    const ErasedSlot& slot = detail::ErasedStructSlots(value_.Data())[index.Value()];
    if (BagIsContainer(type.kind)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    switch (type.kind) {
    case ValueKind::Struct:
        return Result<void>::Failure(ErrorCode::Unsupported);
    case ValueKind::Name:
        out.kind = ValueKind::Name;
        out.present = true;
        out.name = *static_cast<const Name*>(slot.structure);
        return Result<void>::Success();
    case ValueKind::Text:
        out.kind = ValueKind::Text;
        out.present = true;
        out.text = static_cast<const Text*>(slot.structure)->Clone();
        return Result<void>::Success();
    default:
        return detail::CopyErasedSlotValue(type, slot, out);
    }
}

Result<void> PropertyBag::SetValue(StringView name, const FieldValue& value) noexcept {
    auto index = MemberIndex(name);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    const PropertyBagLayout& layout = *Layout();
    const ValueType& type = layout.MemberType(index.Value());
    ErasedSlot& slot = detail::ErasedStructSlots(value_.Data())[index.Value()];
    if (BagIsContainer(type.kind)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (auto checked = detail::CheckPropertyBagValue(
            layout.Types(), layout.MemberTypeLease(index.Value()), type, value);
        !checked) {
        return checked;
    }

    switch (type.kind) {
    case ValueKind::Struct:
        return Result<void>::Failure(ErrorCode::Unsupported);
    case ValueKind::Name:
        *static_cast<Name*>(slot.structure) = value.name;
        return Result<void>::Success();
    case ValueKind::Text:
        *static_cast<Text*>(slot.structure) = value.text.Clone();
        return Result<void>::Success();
    default:
        return detail::AssignErasedSlot(type.kind, value, slot);
    }
}

Result<bool> PropertyBag::GetBool(StringView name) const noexcept {
    auto number = GetFloat64(name);
    if (!number) {
        return Result<bool>::Failure(number.Error());
    }

    return Result<bool>::Success(number.Value() != 0.0);
}

Result<int64> PropertyBag::GetInt64(StringView name) const noexcept {
    auto index = MemberIndex(name);
    if (!index) {
        return Result<int64>::Failure(index.Error());
    }

    const ValueKind kind = Layout()->MemberType(index.Value()).kind;
    if (!BagIsNumeric(kind) && kind != ValueKind::Enum) {
        return Result<int64>::Failure(ErrorCode::TypeMismatch);
    }

    int64 value = 0;
    if (!BagSlotAsInt64(kind, detail::ErasedStructSlots(value_.Data())[index.Value()], value)) {
        return Result<int64>::Failure(ErrorCode::Overflow);
    }

    return Result<int64>::Success(value);
}

Result<uint64> PropertyBag::GetUInt64(StringView name) const noexcept {
    auto index = MemberIndex(name);
    if (!index) {
        return Result<uint64>::Failure(index.Error());
    }

    const ValueKind kind = Layout()->MemberType(index.Value()).kind;
    if (!BagIsNumeric(kind) && kind != ValueKind::Enum) {
        return Result<uint64>::Failure(ErrorCode::TypeMismatch);
    }

    uint64 value = 0;
    if (!BagSlotAsUInt64(kind, detail::ErasedStructSlots(value_.Data())[index.Value()], value)) {
        return Result<uint64>::Failure(ErrorCode::Overflow);
    }

    return Result<uint64>::Success(value);
}

Result<double> PropertyBag::GetFloat64(StringView name) const noexcept {
    auto index = MemberIndex(name);
    if (!index) {
        return Result<double>::Failure(index.Error());
    }

    const ValueKind kind = Layout()->MemberType(index.Value()).kind;
    if (!BagIsNumeric(kind) && kind != ValueKind::Enum) {
        return Result<double>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<double>::Success(
        BagSlotAsDouble(kind, detail::ErasedStructSlots(value_.Data())[index.Value()]));
}

Result<void> PropertyBag::SetBool(StringView name, bool value) noexcept {
    return SetUInt64(name, value ? 1 : 0);
}

Result<void> PropertyBag::SetInt64(StringView name, int64 value) noexcept {
    auto index = MemberIndex(name);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    const ValueKind kind = Layout()->MemberType(index.Value()).kind;
    if (!BagIsNumeric(kind)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    ErasedSlot source(*value_.GetAllocator());
    source.bits = static_cast<uint64>(value);
    ErasedSlot& slot = detail::ErasedStructSlots(value_.Data())[index.Value()];
    return BagConvertNumber(ValueKind::Int64, source, kind, slot)
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::Overflow);
}

Result<void> PropertyBag::SetUInt64(StringView name, uint64 value) noexcept {
    auto index = MemberIndex(name);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    const ValueKind kind = Layout()->MemberType(index.Value()).kind;
    if (!BagIsNumeric(kind)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    ErasedSlot source(*value_.GetAllocator());
    source.bits = value;
    ErasedSlot& slot = detail::ErasedStructSlots(value_.Data())[index.Value()];
    return BagConvertNumber(ValueKind::UInt64, source, kind, slot)
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::Overflow);
}

Result<void> PropertyBag::SetFloat64(StringView name, double value) noexcept {
    auto index = MemberIndex(name);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    const ValueKind kind = Layout()->MemberType(index.Value()).kind;
    if (!BagIsNumeric(kind)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    ErasedSlot source(*value_.GetAllocator());
    source.bits = platform::BitCast<uint64>(value);
    ErasedSlot& slot = detail::ErasedStructSlots(value_.Data())[index.Value()];
    return BagConvertNumber(ValueKind::Float64, source, kind, slot)
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::Overflow);
}

Result<StringView> PropertyBag::GetString(StringView name) const noexcept {
    auto index = MemberIndex(name);
    if (!index) {
        return Result<StringView>::Failure(index.Error());
    }

    if (Layout()->MemberType(index.Value()).kind != ValueKind::Utf8String) {
        return Result<StringView>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<StringView>::Success(
        detail::ErasedStructSlots(value_.Data())[index.Value()].text.View());
}

Result<void> PropertyBag::SetString(StringView name, StringView value) noexcept {
    auto index = MemberIndex(name);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    if (Layout()->MemberType(index.Value()).kind != ValueKind::Utf8String) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return detail::ErasedStructSlots(value_.Data())[index.Value()].text.TryAssign(value);
}

Result<Name> PropertyBag::GetName(StringView name) const noexcept {
    auto index = MemberIndex(name);
    if (!index) {
        return Result<Name>::Failure(index.Error());
    }

    if (Layout()->MemberType(index.Value()).kind != ValueKind::Name) {
        return Result<Name>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<Name>::Success(*static_cast<const Name*>(
        detail::ErasedStructSlots(value_.Data())[index.Value()].structure));
}

Result<void> PropertyBag::SetName(StringView name, Name value) noexcept {
    auto index = MemberIndex(name);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    if (Layout()->MemberType(index.Value()).kind != ValueKind::Name) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    *static_cast<Name*>(detail::ErasedStructSlots(value_.Data())[index.Value()].structure) = value;
    return Result<void>::Success();
}

Result<Text> PropertyBag::GetText(StringView name) const noexcept {
    auto index = MemberIndex(name);
    if (!index) {
        return Result<Text>::Failure(index.Error());
    }

    if (Layout()->MemberType(index.Value()).kind != ValueKind::Text) {
        return Result<Text>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<Text>::Success(
        static_cast<const Text*>(detail::ErasedStructSlots(value_.Data())[index.Value()].structure)
            ->Clone());
}

Result<void> PropertyBag::SetText(StringView name, const Text& value) noexcept {
    auto index = MemberIndex(name);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    if (Layout()->MemberType(index.Value()).kind != ValueKind::Text) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    *static_cast<Text*>(detail::ErasedStructSlots(value_.Data())[index.Value()].structure) =
        value.Clone();
    return Result<void>::Success();
}

Result<int64> PropertyBag::GetEnum(StringView name, TypeId enumType) const noexcept {
    auto index = MemberIndex(name);
    if (!index) {
        return Result<int64>::Failure(index.Error());
    }

    const ValueType& type = Layout()->MemberType(index.Value());
    if (type.kind != ValueKind::Enum || type.type != enumType) {
        return Result<int64>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<int64>::Success(
        static_cast<int64>(detail::ErasedStructSlots(value_.Data())[index.Value()].bits));
}

Result<void> PropertyBag::SetEnum(StringView name, TypeId enumType, int64 value) noexcept {
    auto index = MemberIndex(name);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    const ValueType& type = Layout()->MemberType(index.Value());
    if (type.kind != ValueKind::Enum || type.type != enumType) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    // 선언된 값(Flags는 선언 비트의 OR)만 받는다 — 저장·복원과 같은 규칙.
    if (!IsDeclaredEnumValue(Layout()->MemberTypeLease(index.Value()).Enum(), value)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    detail::ErasedStructSlots(value_.Data())[index.Value()].bits = static_cast<uint64>(value);
    return Result<void>::Success();
}

Result<const void*> PropertyBag::GetStruct(StringView name, TypeId structType) const noexcept {
    auto index = MemberIndex(name);
    if (!index) {
        return Result<const void*>::Failure(index.Error());
    }

    const ValueType& type = Layout()->MemberType(index.Value());
    if (type.kind != ValueKind::Struct || type.type != structType) {
        return Result<const void*>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<const void*>::Success(
        detail::ErasedStructSlots(value_.Data())[index.Value()].structure);
}

Result<void> PropertyBag::SetStruct(StringView name, TypeId structType,
                                    const void* value) noexcept {
    auto index = MemberIndex(name);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    const ValueType& type = Layout()->MemberType(index.Value());
    if (type.kind != ValueKind::Struct || type.type != structType || value == nullptr) {
        return Result<void>::Failure(value == nullptr ? ErrorCode::InvalidArgument
                                                      : ErrorCode::TypeMismatch);
    }

    ErasedSlot& slot = detail::ErasedStructSlots(value_.Data())[index.Value()];
    return slot.inner->copy(slot.structure, value, *value_.GetAllocator());
}

Result<usize> PropertyBag::ContainerIndex(StringView name, ValueKind kind) const noexcept {
    auto index = MemberIndex(name);
    if (!index) {
        return index;
    }

    if (Layout()->MemberType(index.Value()).kind != kind) {
        return Result<usize>::Failure(ErrorCode::TypeMismatch);
    }

    return index;
}

void* PropertyBag::MemberBox(usize index) const noexcept {
    return detail::ErasedStructSlots(value_.Data())[index].structure;
}

Result<PropertyBagArrayView> PropertyBag::GetArray(StringView name) const noexcept {
    auto index = ContainerIndex(name, ValueKind::Array);
    if (!index) {
        return Result<PropertyBagArrayView>::Failure(index.Error());
    }

    return Result<PropertyBagArrayView>::Success(
        PropertyBagArrayView(*Layout(), index.Value(), MemberBox(index.Value())));
}

Result<PropertyBagArrayRef> PropertyBag::GetMutableArray(StringView name) noexcept {
    auto index = ContainerIndex(name, ValueKind::Array);
    if (!index) {
        return Result<PropertyBagArrayRef>::Failure(index.Error());
    }

    return Result<PropertyBagArrayRef>::Success(
        PropertyBagArrayRef(*Layout(), index.Value(), MemberBox(index.Value())));
}

Result<PropertyBagSetView> PropertyBag::GetSet(StringView name) const noexcept {
    auto index = ContainerIndex(name, ValueKind::Set);
    if (!index) {
        return Result<PropertyBagSetView>::Failure(index.Error());
    }

    return Result<PropertyBagSetView>::Success(
        PropertyBagSetView(*Layout(), index.Value(), MemberBox(index.Value())));
}

Result<PropertyBagSetRef> PropertyBag::GetMutableSet(StringView name) noexcept {
    auto index = ContainerIndex(name, ValueKind::Set);
    if (!index) {
        return Result<PropertyBagSetRef>::Failure(index.Error());
    }

    return Result<PropertyBagSetRef>::Success(
        PropertyBagSetRef(*Layout(), index.Value(), MemberBox(index.Value())));
}

Result<PropertyBagMapView> PropertyBag::GetMap(StringView name) const noexcept {
    auto index = ContainerIndex(name, ValueKind::Map);
    if (!index) {
        return Result<PropertyBagMapView>::Failure(index.Error());
    }

    return Result<PropertyBagMapView>::Success(
        PropertyBagMapView(*Layout(), index.Value(), MemberBox(index.Value())));
}

Result<PropertyBagMapRef> PropertyBag::GetMutableMap(StringView name) noexcept {
    auto index = ContainerIndex(name, ValueKind::Map);
    if (!index) {
        return Result<PropertyBagMapRef>::Failure(index.Error());
    }

    return Result<PropertyBagMapRef>::Success(
        PropertyBagMapRef(*Layout(), index.Value(), MemberBox(index.Value())));
}

} // namespace rocks

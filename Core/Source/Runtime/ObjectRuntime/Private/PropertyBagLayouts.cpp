#include <Object/PropertyBagLayouts.h>

#include <ContentHashing/ContentHasher.h>
#include <Core/Text/Name.h>
#include <Core/Containers/OrderedSet.h>
#include <Object/ClassRef.h>
#include <Object/InstancedStruct.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <Object/PropertyBagLayout.h>
#include <Object/SoftObjectRef.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>
#include <Platform/Clock.h>

// 매개변수 묶음 배치 표다(Docs/Design/StateTree/02-PropertyBag.ko.md 2.3–2.5절 — 서술 검사, 배치
// ID(도메인 접두 + 서술 정규 byte열의 BLAKE3), 런타임 struct 만들기·숨김 등록, 생성 스레드 회수).
namespace rocks {

namespace {

// 묶음 struct의 스키마 이름·버전이다(도구 이름은 비운다 — 숨김, SRD13).
constexpr StringView BagStructName("PropertyBag");
constexpr uint32 BagStructVersion = 1;

// 종류에 대응하는 값 종류다(컨테이너는 원소·키·Map 값의 종류).
ValueKind BagValueKindOf(PropertyBagPropertyType type) noexcept {
    switch (type) {
    case PropertyBagPropertyType::Bool:
        return ValueKind::Bool;
    case PropertyBagPropertyType::UInt8:
        return ValueKind::UInt8;
    case PropertyBagPropertyType::Int8:
        return ValueKind::Int8;
    case PropertyBagPropertyType::Int16:
        return ValueKind::Int16;
    case PropertyBagPropertyType::UInt16:
        return ValueKind::UInt16;
    case PropertyBagPropertyType::Int32:
        return ValueKind::Int32;
    case PropertyBagPropertyType::UInt32:
        return ValueKind::UInt32;
    case PropertyBagPropertyType::Int64:
        return ValueKind::Int64;
    case PropertyBagPropertyType::UInt64:
        return ValueKind::UInt64;
    case PropertyBagPropertyType::Float32:
        return ValueKind::Float32;
    case PropertyBagPropertyType::Float64:
        return ValueKind::Float64;
    case PropertyBagPropertyType::Name:
        return ValueKind::Name;
    case PropertyBagPropertyType::String:
        return ValueKind::Utf8String;
    case PropertyBagPropertyType::Text:
        return ValueKind::Text;
    case PropertyBagPropertyType::Enum:
        return ValueKind::Enum;
    case PropertyBagPropertyType::Struct:
        return ValueKind::Struct;
    case PropertyBagPropertyType::Object:
        return ValueKind::WeakObjectReference;
    case PropertyBagPropertyType::SoftObject:
        return ValueKind::SoftObjectReference;
    case PropertyBagPropertyType::Class:
        return ValueKind::ClassReference;
    case PropertyBagPropertyType::None:
        break;
    }

    return ValueKind::Opaque;
}

// 종류가 type id(enum·struct·클래스)를 요구하는지다.
bool BagTypeNeedsTypeId(PropertyBagPropertyType type) noexcept {
    return type == PropertyBagPropertyType::Enum || type == PropertyBagPropertyType::Struct ||
           type == PropertyBagPropertyType::Object || type == PropertyBagPropertyType::SoftObject ||
           type == PropertyBagPropertyType::Class;
}

// Set 원소·Map 키로 받는 종류다(2.3절 — Rocks 생성 키 규칙: Bool·정수·enum·Name·String·Soft·Class).
bool BagHashable(PropertyBagPropertyType type) noexcept {
    switch (type) {
    case PropertyBagPropertyType::Float32:
    case PropertyBagPropertyType::Float64:
    case PropertyBagPropertyType::Text:
    case PropertyBagPropertyType::Struct:
    case PropertyBagPropertyType::Object:
    case PropertyBagPropertyType::None:
        return false;
    default:
        return true;
    }
}

// 컨테이너·키 검사다(2.13절 — Set 원소와 Map 키는 키 규칙, Map의 Name 키·값은 형식 지움 Map에
// 둘 수 없다, 키 type id 유무).
Result<void> ValidateBagContainer(const PropertyBagPropertyDesc& desc,
                                  PropertyBagError& reason) noexcept {
    if (desc.container != PropertyBagContainerType::Map) {
        if (desc.keyType != PropertyBagPropertyType::None || desc.keyTypeId != TypeId{}) {
            reason = PropertyBagError::TypeIdUnexpected;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (desc.container == PropertyBagContainerType::Set && !BagHashable(desc.valueType)) {
            reason = PropertyBagError::KeyTypeNotHashable;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<void>::Success();
    }

    if (desc.keyType == PropertyBagPropertyType::None) {
        reason = PropertyBagError::KeyTypeMissing;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (desc.keyType == PropertyBagPropertyType::Name ||
        desc.valueType == PropertyBagPropertyType::Name) {
        reason = PropertyBagError::NameInErasedMap;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!BagHashable(desc.keyType)) {
        reason = PropertyBagError::KeyTypeNotHashable;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool needs = BagTypeNeedsTypeId(desc.keyType);
    if (needs != (desc.keyTypeId != TypeId{})) {
        reason = needs ? PropertyBagError::TypeIdMissing : PropertyBagError::TypeIdUnexpected;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

// 등록과 무관한 서술 검사다(2.3·2.4절 — 이름·종류 범위·type id 유무·겹침·상한).
Result<void> ValidateBagDescs(Span<const PropertyBagPropertyDesc> descs,
                              PropertyBagError& reason) noexcept {
    if (descs.Size() > MaxPropertyBagProperties) {
        reason = PropertyBagError::TooManyProperties;
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (usize index = 0; index < descs.Size(); ++index) {
        const PropertyBagPropertyDesc& desc = descs[index];
        if (desc.id == Guid{}) {
            reason = PropertyBagError::IdMissing;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (!IsPropertyBagNameValid(desc.name.View(), &reason)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const uint8 type = static_cast<uint8>(desc.valueType);
        const uint8 container = static_cast<uint8>(desc.container);
        if (type == 0 || type >= PropertyBagPropertyTypeCount ||
            container >= PropertyBagContainerTypeCount ||
            static_cast<uint8>(desc.keyType) >= PropertyBagPropertyTypeCount) {
            reason = PropertyBagError::UnknownType;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto shaped = ValidateBagContainer(desc, reason); !shaped) {
            return shaped;
        }

        const bool needs = BagTypeNeedsTypeId(desc.valueType);
        if (needs != (desc.valueTypeId != TypeId{})) {
            reason = needs ? PropertyBagError::TypeIdMissing : PropertyBagError::TypeIdUnexpected;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize earlier = 0; earlier < index; ++earlier) {
            if (descs[earlier].id == desc.id) {
                reason = PropertyBagError::DuplicateId;
                return Result<void>::Failure(ErrorCode::AlreadyExists);
            }

            if (NameTextEquals(descs[earlier].name.View(), desc.name.View())) {
                reason = PropertyBagError::DuplicateName;
                return Result<void>::Failure(ErrorCode::AlreadyExists);
            }
        }
    }

    return Result<void>::Success();
}

// 두 서술 목록이 같은지다(해시 충돌 판정 — 이름은 철자 그대로).
bool SameBagDescs(Span<const PropertyBagPropertyDesc> left,
                  Span<const PropertyBagPropertyDesc> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        const PropertyBagPropertyDesc& a = left[index];
        const PropertyBagPropertyDesc& b = right[index];
        if (a.id != b.id || a.name.View() != b.name.View() || a.valueType != b.valueType ||
            a.valueTypeId != b.valueTypeId || a.container != b.container ||
            a.keyType != b.keyType || a.keyTypeId != b.keyTypeId) {
            return false;
        }
    }

    return true;
}

void BagHashBytes(ContentHasher& hasher, const void* data, usize size) noexcept {
    hasher.Update(Span<const uint8>(static_cast<const uint8*>(data), size));
}

// 정수를 little-endian byte로 해시에 넣는다(기계와 무관한 정규 byte열 — SRD12).
template <class T>
void BagHashInteger(ContentHasher& hasher, T value) noexcept {
    uint8 bytes[sizeof(T)];
    for (usize index = 0; index < sizeof(T); ++index) {
        bytes[index] = static_cast<uint8>(static_cast<uint64>(value) >> (index * 8));
    }

    BagHashBytes(hasher, bytes, sizeof(T));
}

void BagHashGuid(ContentHasher& hasher, const Guid& guid) noexcept {
    BagHashInteger(hasher, guid.high);
    BagHashInteger(hasher, guid.low);
}

uint64 BagReadLittleEndian(const uint8* bytes) noexcept {
    uint64 value = 0;
    for (usize index = 0; index < sizeof(uint64); ++index) {
        value |= static_cast<uint64>(bytes[index]) << (index * 8);
    }

    return value;
}

bool OnTypeOwnerThread(uint64 owner) noexcept {
    return platform::CurrentThreadId() == owner;
}

// 서술 type id의 형식 lease 실패를 사유와 오류로 옮긴다(없으면 NotFound·TypeNotFound, 종류가
// 다르면 InvalidArgument·TypeKindMismatch, 그 밖은 그 오류 그대로).
ErrorCode BagTypeFailure(ErrorCode error, PropertyBagError& reason) noexcept {
    if (error == ErrorCode::NotFound) {
        reason = PropertyBagError::TypeNotFound;
        return error;
    }

    if (error == ErrorCode::TypeMismatch) {
        reason = PropertyBagError::TypeKindMismatch;
        return ErrorCode::InvalidArgument;
    }

    return error;
}

// 종류의 형식 lease를 연다(enum·struct·참조 대상·Class Base — 그 밖은 빈 lease).
Result<TypeLease> BagAcquireType(TypeRegistry& types, PropertyBagPropertyType type,
                                 TypeId id) noexcept {
    switch (type) {
    case PropertyBagPropertyType::Enum:
        return types.AcquireValueType(id, TypeKind::Enum);
    case PropertyBagPropertyType::Struct:
        return types.AcquireValueType(id, TypeKind::Struct);
    case PropertyBagPropertyType::Object:
    case PropertyBagPropertyType::SoftObject:
        return types.AcquireReferenceTarget(id);
    case PropertyBagPropertyType::Class:
        return types.Acquire(id);
    default:
        return Result<TypeLease>::Success(TypeLease{});
    }
}

// 묶음에 둘 수 있는 struct인지다(InstancedStruct 담기 조건, 복사할 수 있음, 묶음 struct 깊이 =
// struct 깊이 + 1). 묶음은 값으로 복사되므로 복사 연산이 없는 struct는 담지 않는다.
Result<void> BagCheckStruct(const StructView& view, PropertyBagError& reason) noexcept {
    if (!detail::CheckInstancedStructContent(view) || view.StructOps().copy == nullptr) {
        reason = PropertyBagError::StructNotContainable;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (view.Depth() + 1 > MaxStructDepth) {
        reason = PropertyBagError::TooDeep;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

// 생성 Array<T> 상자 함수표다(원소 종류마다 — 참조 원소의 C++ 형식은 Object 기반, 대상 형식은
// 필드 스키마 element.type이다).
RuntimeExternalFieldOps BagGeneratedArrayOps(ValueKind element) noexcept {
    switch (element) {
    case ValueKind::Bool:
        return detail::MakeExternalFieldOps<Array<bool>, ValueKind::Bool>();
    case ValueKind::Int8:
        return detail::MakeExternalFieldOps<Array<int8>, ValueKind::Int8>();
    case ValueKind::Int16:
        return detail::MakeExternalFieldOps<Array<int16>, ValueKind::Int16>();
    case ValueKind::Int32:
        return detail::MakeExternalFieldOps<Array<int32>, ValueKind::Int32>();
    case ValueKind::Int64:
        return detail::MakeExternalFieldOps<Array<int64>, ValueKind::Int64>();
    case ValueKind::UInt8:
        return detail::MakeExternalFieldOps<Array<uint8>, ValueKind::UInt8>();
    case ValueKind::UInt16:
        return detail::MakeExternalFieldOps<Array<uint16>, ValueKind::UInt16>();
    case ValueKind::UInt32:
        return detail::MakeExternalFieldOps<Array<uint32>, ValueKind::UInt32>();
    case ValueKind::UInt64:
        return detail::MakeExternalFieldOps<Array<uint64>, ValueKind::UInt64>();
    case ValueKind::Float32:
        return detail::MakeExternalFieldOps<Array<float>, ValueKind::Float32>();
    case ValueKind::Float64:
        return detail::MakeExternalFieldOps<Array<double>, ValueKind::Float64>();
    case ValueKind::Utf8String:
        return detail::MakeExternalFieldOps<Array<String>, ValueKind::Utf8String>();
    case ValueKind::Name:
        return detail::MakeExternalFieldOps<Array<Name>, ValueKind::Name>();
    case ValueKind::Text:
        return detail::MakeExternalFieldOps<Array<Text>, ValueKind::Text>();
    case ValueKind::SoftObjectReference:
        return detail::MakeExternalFieldOps<Array<SoftObjectRef<Object>>,
                                            ValueKind::SoftObjectReference>();
    case ValueKind::WeakObjectReference:
        return detail::MakeExternalFieldOps<Array<WeakObjectRef<Object>>,
                                            ValueKind::WeakObjectReference>();
    case ValueKind::ClassReference:
        return detail::MakeExternalFieldOps<Array<ClassRef<Object>>, ValueKind::ClassReference>();
    default:
        platform::Fatal("PropertyBag generated array element kind has no box");
    }
}

// 형식 지움 상자의 형식 채우기다(XF10b shapeBox — 상자 함수표 문맥이 배치의 필드 스키마다).
void BagShapeErasedArray(const detail::ErasedStructMember& member, void* box) noexcept {
    const FieldSchema& field = *static_cast<const FieldSchema*>(member.box->context);
    auto& array = *static_cast<detail::ErasedArray*>(box);
    if (field.element.kind == ValueKind::Struct) {
        array.SetStructElements(*member.box->inner);
    } else {
        array.SetEnumElements(field.element.type);
    }
}

void BagShapeErasedMap(const detail::ErasedStructMember& member, void* box) noexcept {
    const FieldSchema& field = *static_cast<const FieldSchema*>(member.box->context);
    static_cast<detail::ErasedMap*>(box)->SetShape(
        detail::ErasedMapShapeOf(field, member.box->inner));
}

} // namespace

PropertyBagLayouts::PropertyBagLayouts(TypeRegistry& types, Allocator& allocator) noexcept
    : types_(types), allocator_(allocator), records_(allocator) {
}

PropertyBagLayouts::~PropertyBagLayouts() {
    // TypeRegistry::Shutdown이 먼저 거둔다(남으면 Shutdown이 Busy였다 — 그 뒤의 파괴는
    // TypeRegistry 소멸자가 Fatal로 끝낸다).
    if (!records_.IsEmpty()) {
        platform::Fatal("PropertyBagLayouts destroyed with registered bag layouts");
    }
}

TypeId PropertyBagLayouts::TypeIdOf(Span<const PropertyBagPropertyDesc> descs) noexcept {
    ContentHasher hasher;
    BagHashBytes(hasher, PropertyBagHashDomain, sizeof(PropertyBagHashDomain) - 1);
    BagHashInteger(hasher, static_cast<uint32>(descs.Size()));
    for (const PropertyBagPropertyDesc& desc : descs) {
        BagHashGuid(hasher, desc.id);
        BagHashInteger(hasher, static_cast<uint32>(desc.name.ByteCount()));
        BagHashBytes(hasher, desc.name.Data(), desc.name.ByteCount());
        BagHashInteger(hasher, static_cast<uint8>(desc.valueType));
        BagHashGuid(hasher, desc.valueTypeId);
        BagHashInteger(hasher, static_cast<uint8>(desc.container));
        BagHashInteger(hasher, static_cast<uint8>(desc.keyType));
        BagHashGuid(hasher, desc.keyTypeId);
    }

    const ContentHash hash = hasher.Finish();
    return TypeId{BagReadLittleEndian(hash.bytes), BagReadLittleEndian(hash.bytes + 8)};
}

Guid PropertyBagLayouts::IdFromName(StringView name) noexcept {
    constexpr usize ChunkBytes = 64;
    ContentHasher hasher;
    BagHashBytes(hasher, PropertyBagIdDomain, sizeof(PropertyBagIdDomain) - 1);
    // ASCII 소문자로 바꾸며 조각마다 넣는다(이름 비교 규칙 NameTextEquals와 같다).
    uint8 chunk[ChunkBytes];
    const char* data = name.Data();
    const usize size = name.ByteCount();
    for (usize start = 0; start < size; start += ChunkBytes) {
        const usize count = size - start < ChunkBytes ? size - start : ChunkBytes;
        for (usize index = 0; index < count; ++index) {
            const char letter = data[start + index];
            chunk[index] =
                static_cast<uint8>(letter >= 'A' && letter <= 'Z' ? letter - 'A' + 'a' : letter);
        }

        BagHashBytes(hasher, chunk, count);
    }

    const ContentHash hash = hasher.Finish();
    return Guid{BagReadLittleEndian(hash.bytes), BagReadLittleEndian(hash.bytes + 8)};
}

Result<UniquePtr<PropertyBagLayout>>
PropertyBagLayouts::Build(Span<const PropertyBagPropertyDesc> descs, TypeId type,
                          PropertyBagLayout* stale, PropertyBagError& reason) noexcept {
    using Made = Result<UniquePtr<PropertyBagLayout>>;
    auto made = UniquePtr<PropertyBagLayout>::TryMake(allocator_, allocator_);
    if (!made) {
        return Made::Failure(made.Error());
    }

    PropertyBagLayout& layout = *made.Value();
    const usize count = descs.Size();
    // 값 연산·상자 함수표는 멤버가 주소를 쥐므로 크기를 먼저 정한다(뒤에 자라지 않는다).
    if (!layout.descs_.TryReserve(count) || !layout.fields_.TryReserve(count) ||
        !layout.members_.TryReserve(count) || !layout.fieldOps_.TryResize(count) ||
        !layout.inners_.TryResize(count) || !layout.typeLeases_.TryResize(count) ||
        !layout.keyLeases_.TryResize(count) || !layout.slots_.TryResize(count) ||
        !layout.boxes_.TryResize(count)) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    for (const PropertyBagPropertyDesc& desc : descs) {
        PropertyBagPropertyDesc copy(allocator_);
        if (auto copied = copy.TryCopyFrom(desc); !copied) {
            return Made::Failure(copied.Error());
        }

        static_cast<void>(layout.descs_.TryPushBack(Move(copy))); // 예약했다
    }

    for (usize index = 0; index < count; ++index) {
        const PropertyBagPropertyDesc& desc = layout.descs_[index];
        // 값 형식(enum·struct·참조 대상·Class Base — 컨테이너는 원소·Map 값)과 Map 키 형식은 배치가
        // lease로 붙잡는다(2.5절 — 등록된 동안 그 형식의 Unregister는 Busy).
        auto lease = BagAcquireType(types_, desc.valueType, desc.valueTypeId);
        if (!lease) {
            return Made::Failure(BagTypeFailure(lease.Error(), reason));
        }

        auto keyLease = BagAcquireType(types_, desc.keyType, desc.keyTypeId);
        if (!keyLease) {
            return Made::Failure(BagTypeFailure(keyLease.Error(), reason));
        }

        layout.typeLeases_[index] = Move(lease.Value());
        layout.keyLeases_[index] = Move(keyLease.Value());
        const TypeLease& held = layout.typeLeases_[index];
        const ValueType element{BagValueKindOf(desc.valueType), desc.valueTypeId};
        const bool isStruct = desc.valueType == PropertyBagPropertyType::Struct;
        uint32 depth = 0;
        if (isStruct) {
            const StructView view = held.Struct();
            if (auto checked = BagCheckStruct(view, reason); !checked) {
                return Made::Failure(checked.Error());
            }

            detail::StructValueOps(held, layout.inners_[index]);
            depth = view.Depth();
        }

        FieldSchema field;
        field.id = desc.id;
        field.kind = FieldKind::Value;
        field.name = Span<const char>(desc.name.Data(), desc.name.ByteCount());
        switch (desc.container) {
        case PropertyBagContainerType::Array:
            field.value = ValueType{ValueKind::Array, TypeId{}};
            break;
        case PropertyBagContainerType::Set:
            field.value = ValueType{ValueKind::Set, TypeId{}};
            break;
        case PropertyBagContainerType::Map:
            field.value = ValueType{ValueKind::Map, TypeId{}};
            field.key = ValueType{BagValueKindOf(desc.keyType), desc.keyTypeId};
            break;
        case PropertyBagContainerType::None:
            field.value = element;
            break;
        }

        if (desc.container != PropertyBagContainerType::None) {
            field.element = element;
            field.maxElements = MaxArrayElements;
        }

        static_cast<void>(layout.fields_.TryPushBack(field)); // 예약했다
        const FieldSchema& stored = layout.fields_[index];
        detail::ErasedStructMember member{desc.id, stored.value};
        member.depth = depth;
        RuntimeExternalFieldOps& box = layout.boxes_[index];
        const RuntimeValueOps* inner = isStruct ? &layout.inners_[index] : nullptr;
        const bool enumElement = element.kind == ValueKind::Enum;
        switch (desc.container) {
        case PropertyBagContainerType::None:
            if (isStruct) {
                member.inner = inner;
            } else if (element.kind == ValueKind::Name) {
                // Name·Text는 엔진 값 상자 멤버다(SRD15 — 형식 지움 칸은 Name을 담지 못한다).
                box = detail::MakeExternalFieldOps<Name, ValueKind::Name>();
                member.box = &box;
            } else if (element.kind == ValueKind::Text) {
                box = detail::MakeExternalFieldOps<Text, ValueKind::Text>();
                member.box = &box;
            }

            break;
        case PropertyBagContainerType::Array:
            if (isStruct || enumElement) {
                // enum·struct 원소는 형식 지움 배열이다(XF8 — 원소 형식은 실행 중에 정해진다).
                layout.slots_[index] =
                    RuntimeParameterOps{&detail::ErasedArrayValueOps(), nullptr, nullptr, nullptr};
                box = detail::MakeErasedArrayExternalFieldOps(layout.slots_[index], inner);
                box.context = &stored;
                member.valueNativeType =
                    isStruct ? layout.inners_[index].nativeType : detail::ErasedValueNativeType();
                member.shapeBox = &BagShapeErasedArray;
            } else {
                box = BagGeneratedArrayOps(element.kind);
            }

            member.box = &box;
            break;
        case PropertyBagContainerType::Set:
            if (element.kind == ValueKind::Name) {
                // Name 원소는 생성 Set 상자다(형식 지움 Set 칸에는 Name이 없다 — 2.3절).
                box = detail::MakeExternalFieldOps<OrderedSet<Name>, ValueKind::Name>();
            } else {
                layout.slots_[index] =
                    RuntimeParameterOps{&detail::ErasedMapValueOps(), nullptr, nullptr, nullptr};
                box = detail::MakeErasedMapExternalFieldOps(layout.slots_[index], nullptr);
                box.context = &stored;
                member.valueNativeType = enumElement ? detail::ErasedValueNativeType() : nullptr;
                member.shapeBox = &BagShapeErasedMap;
            }

            member.box = &box;
            break;
        case PropertyBagContainerType::Map:
            layout.slots_[index] =
                RuntimeParameterOps{&detail::ErasedMapValueOps(), nullptr, nullptr, nullptr};
            box = detail::MakeErasedMapExternalFieldOps(layout.slots_[index], inner);
            box.context = &stored;
            member.keyNativeType =
                stored.key.kind == ValueKind::Enum ? detail::ErasedValueNativeType() : nullptr;
            member.valueNativeType = isStruct      ? layout.inners_[index].nativeType
                                     : enumElement ? detail::ErasedValueNativeType()
                                                   : nullptr;
            member.shapeBox = &BagShapeErasedMap;
            member.box = &box;
            break;
        }

        static_cast<void>(layout.members_.TryPushBack(member)); // 예약했다
    }

    if (auto assigned = layout.layout_.Assign(layout.members_.View()); !assigned) {
        return Made::Failure(assigned.Error());
    }

    // enum 기본 값은 미선언 값의 대체 규칙(EnumReplacementValue — 0이 선언됐으면 0, 아니면 첫
    // 열거자, Flags는 0)이다. 0이 열거자가 아닌 enum도 저장·복원된다(UE는 0 메모리).
    for (usize index = 0; index < count; ++index) {
        if (layout.descs_[index].valueType == PropertyBagPropertyType::Enum &&
            layout.descs_[index].container == PropertyBagContainerType::None) {
            layout.layout_.DefaultSlot(index).bits =
                static_cast<uint64>(EnumReplacementValue(layout.typeLeases_[index].Enum(), 0));
        }
    }

    TypeSchema schema;
    schema.id = type;
    schema.version = BagStructVersion;
    schema.fields = layout.fields_.View();
    schema.name = Span<const char>(BagStructName.Data(), BagStructName.ByteCount());
    schema.flags = static_cast<uint32>(TypeFlags::PropertyBag);
    // 함수표 nativeType은 배치 주소다(PropertyBagLayoutOf가 lease에서 배치를 읽는다).
    RuntimeStructOps ops =
        detail::MakeErasedStructOps(layout.layout_, &layout, layout.fieldOps_.View());
    // 낡은 기록은 lease와 상관없이 새 revision으로 올린다(B9n4c — 옛 묶음이 쥔 옛 레코드는
    // retired로 남는다). revision 번호는 TR-D1 규칙(처음 1, revision마다 1 증가)이고, 현재 기록이
    // 거둬진 뒤의 새 등록은 1부터 다시 센다 — retired 기록은 번호가 아니라 token(generation)으로
    // 가린다.
    auto token = stale != nullptr ? types_.RegisterRevision(stale->token_, schema, Move(ops))
                                  : types_.RegisterStruct(schema, Move(ops));
    if (!token) {
        return Made::Failure(token.Error());
    }

    layout.types_ = &types_;
    layout.type_ = type;
    layout.token_ = token.Value();
    layout.revision_ = stale != nullptr ? stale->revision_ + 1 : 1;
    if (stale != nullptr) {
        stale->retired_ = true;
        ++retiredCount_;
    }

    return made;
}

Result<TypeLease> PropertyBagLayouts::Acquire(Span<const PropertyBagPropertyDesc> descs,
                                              PropertyBagError* reasonOut) noexcept {
    PropertyBagError reason = PropertyBagError::None;
    const auto finish = [&](Result<TypeLease> result) noexcept {
        if (reasonOut != nullptr) {
            *reasonOut = result ? PropertyBagError::None : reason;
        }

        return result;
    };
    if (auto valid = ValidateBagDescs(descs, reason); !valid) {
        return finish(Result<TypeLease>::Failure(valid.Error()));
    }

    const TypeId type = TypeIdOf(descs);
    const auto checkSame = [&](const TypeLease& lease) noexcept {
        const PropertyBagLayout* layout = PropertyBagLayoutOf(lease);
        if (layout == nullptr || !SameBagDescs(layout->Descs(), descs)) {
            platform::Fatal("PropertyBag layout id collision: two descriptor lists share one "
                            "BLAKE3 id");
        }
    };

    // 생성 스레드 밖: 표를 보지 않고 TypeRegistry lease를 먼저 얻는다(SRD13 — Collect와 경쟁해도
    // lease가 있는 동안 등록과 배치가 산다).
    if (!OnTypeOwnerThread(types_.ownerThread_)) {
        auto lease = types_.AcquirePropertyBagStruct(type);
        if (!lease) {
            if (lease.Error() == ErrorCode::NotFound) {
                reason = PropertyBagError::LayoutNotRegistered;
                return finish(Result<TypeLease>::Failure(ErrorCode::WrongThread));
            }

            return finish(Move(lease));
        }

        checkSame(lease.Value());
        // 낡은 배치는 생성 스레드가 새 revision으로 올린다(처음 등록과 같은 사유).
        if (PropertyBagLayoutOf(lease.Value())->HoldsRetiredType()) {
            reason = PropertyBagError::LayoutNotRegistered;
            return finish(Result<TypeLease>::Failure(ErrorCode::WrongThread));
        }

        return finish(Move(lease));
    }

    // 같은 TypeId의 현재 기록은 하나다(retired 기록은 옛 묶음만 쓴다).
    PropertyBagLayout* current = nullptr;
    for (const UniquePtr<PropertyBagLayout>& record : records_) {
        if (!record->retired_ && record->Type() == type) {
            current = record.Get();
        }
    }

    const bool found = current != nullptr && !current->HoldsRetiredType();
    if (!found) {
        if (auto reserved = records_.TryReserve(records_.Size() + 1); !reserved) {
            return finish(Result<TypeLease>::Failure(reserved.Error()));
        }

        auto built = Build(descs, type, current, reason);
        if (!built) {
            return finish(Result<TypeLease>::Failure(built.Error()));
        }

        static_cast<void>(records_.TryPushBack(Move(built.Value()))); // 예약했다
    }

    auto lease = types_.AcquirePropertyBagStruct(type);
    if (!lease) {
        return finish(Move(lease));
    }

    checkSame(lease.Value());
    // 새 기록을 만든 때만 거둔다(같은 배치를 다시 여는 Acquire는 표 전체를 돌지 않는다 — 나머지는
    // 엔진 프레임 끝·Shutdown의 Collect가 거둔다).
    if (!found) {
        static_cast<void>(Collect());
    }

    return finish(Move(lease));
}

Result<TypeLease> PropertyBagLayouts::AcquireById(TypeId type) noexcept {
    return types_.AcquirePropertyBagStruct(type);
}

Result<usize> PropertyBagLayouts::Collect() noexcept {
    if (!OnTypeOwnerThread(types_.ownerThread_)) {
        return Result<usize>::Failure(ErrorCode::WrongThread);
    }

    if (collecting_) {
        return Result<usize>::Success(0);
    }

    collecting_ = true;
    usize collected = 0;
    usize index = 0;
    while (index < records_.Size()) {
        if (records_[index]->retired_) {
            ++index;
            continue;
        }

        auto removed = types_.Unregister(records_[index]->token_);
        if (!removed) {
            // lease가 남았거나 그사이 생겼다 — 다음 Collect가 다시 본다.
            if (removed.Error() == ErrorCode::Busy) {
                ++index;
                continue;
            }

            platform::Fatal("PropertyBag layout unregister failed");
        }

        // 등록이 풀린 뒤에만 배치를 해제한다(XF10 — 등록된 동안 배치가 산다).
        static_cast<void>(records_.TryRemoveAt(index));
        ++collected;
    }

    // 옛 revision 배치(B9n4c)는 그 레코드가 회수된 뒤에만 뺀다(레코드가 남은 동안 그 함수표가
    // 배치를 가리킨다). 레코드는 token(generation)으로 가린다 — 현재 기록이 거둬진 뒤의 새 등록은
    // revision을 1부터 다시 세므로 (TypeId, revision)으로는 옛 레코드와 구분되지 않는다. 등록·해제
    // 진행 중의 CollectRetired는 Busy다 — 이번에는 회수 없이 이미 회수된 것만 빼고, 나머지는 다음
    // Collect가 본다. retired 기록이 없으면 이 갈래를 돌지 않는다(대부분의 Collect).
    if (retiredCount_ != 0) {
        auto retired = types_.CollectRetired();
        if (!retired && retired.Error() != ErrorCode::Busy) {
            platform::Fatal("PropertyBag retired layout collection failed");
        }

        index = 0;
        while (index < records_.Size()) {
            const PropertyBagLayout& record = *records_[index];
            if (!record.retired_ || types_.HoldsRecord(record.token_)) {
                ++index;
                continue;
            }

            static_cast<void>(records_.TryRemoveAt(index));
            --retiredCount_;
            ++collected;
        }
    }

    collecting_ = false;
    return Result<usize>::Success(collected);
}

} // namespace rocks

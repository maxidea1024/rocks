#include <Object/PropertyBagLayouts.h>

#include <ContentHashing/ContentHasher.h>
#include <Core/Text/Name.h>
#include <Object/InstancedStruct.h>
#include <Object/PropertyBagLayout.h>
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

// 종류에 대응하는 값 종류다(SR0a1 — 컨테이너 없음).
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

        if (desc.container != PropertyBagContainerType::None) {
            reason = PropertyBagError::ContainerPending;
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        if (desc.keyType != PropertyBagPropertyType::None || desc.keyTypeId != TypeId{}) {
            reason = PropertyBagError::TypeIdUnexpected;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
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

Result<UniquePtr<PropertyBagLayout>>
PropertyBagLayouts::Build(Span<const PropertyBagPropertyDesc> descs, TypeId type,
                          PropertyBagError& reason) noexcept {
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
        const ValueType value{BagValueKindOf(desc.valueType), desc.valueTypeId};
        detail::ErasedStructMember member{desc.id, value};
        // 값 형식(enum·struct·참조 대상·Class Base)은 배치가 lease로 붙잡는다(2.5절 — 등록된
        // 동안 그 형식의 Unregister는 Busy).
        Result<TypeLease> lease = Result<TypeLease>::Success(TypeLease{});
        switch (desc.valueType) {
        case PropertyBagPropertyType::Enum:
            lease = types_.AcquireValueType(desc.valueTypeId, TypeKind::Enum);
            break;
        case PropertyBagPropertyType::Struct:
            lease = types_.AcquireValueType(desc.valueTypeId, TypeKind::Struct);
            break;
        case PropertyBagPropertyType::Object:
        case PropertyBagPropertyType::SoftObject:
            lease = types_.AcquireReferenceTarget(desc.valueTypeId);
            break;
        case PropertyBagPropertyType::Class:
            lease = types_.Acquire(desc.valueTypeId);
            break;
        default:
            break;
        }

        if (!lease) {
            return Made::Failure(BagTypeFailure(lease.Error(), reason));
        }

        layout.typeLeases_[index] = Move(lease.Value());
        const TypeLease& held = layout.typeLeases_[index];
        switch (desc.valueType) {
        case PropertyBagPropertyType::Struct: {
            const StructView view = held.Struct();
            if (!detail::CheckInstancedStructContent(view)) {
                reason = PropertyBagError::StructNotContainable;
                return Made::Failure(ErrorCode::InvalidArgument);
            }

            // 묶음 struct 깊이는 멤버 struct 깊이 + 1이다(InstancedStruct 담기 깊이 규칙의 바탕).
            if (view.Depth() + 1 > MaxStructDepth) {
                reason = PropertyBagError::TooDeep;
                return Made::Failure(ErrorCode::InvalidArgument);
            }

            detail::StructValueOps(held, layout.inners_[index]);
            member.inner = &layout.inners_[index];
            member.depth = view.Depth();
            break;
        }
        case PropertyBagPropertyType::Name:
            // Name·Text는 엔진 값 상자 멤버다(SRD15 — 형식 지움 칸은 Name을 담지 못한다).
            layout.boxes_[index] = detail::MakeExternalFieldOps<Name, ValueKind::Name>();
            member.box = &layout.boxes_[index];
            break;
        case PropertyBagPropertyType::Text:
            layout.boxes_[index] = detail::MakeExternalFieldOps<Text, ValueKind::Text>();
            member.box = &layout.boxes_[index];
            break;
        default:
            break;
        }

        FieldSchema field;
        field.id = desc.id;
        field.kind = FieldKind::Value;
        field.name = Span<const char>(desc.name.Data(), desc.name.ByteCount());
        field.value = value;
        static_cast<void>(layout.fields_.TryPushBack(field));   // 예약했다
        static_cast<void>(layout.members_.TryPushBack(member)); // 예약했다
    }

    if (auto assigned = layout.layout_.Assign(layout.members_.View()); !assigned) {
        return Made::Failure(assigned.Error());
    }

    // enum 기본 값은 미선언 값의 대체 규칙(EnumReplacementValue — 0이 선언됐으면 0, 아니면 첫
    // 열거자, Flags는 0)이다. 0이 열거자가 아닌 enum도 저장·복원된다(UE는 0 메모리).
    for (usize index = 0; index < count; ++index) {
        if (layout.descs_[index].valueType == PropertyBagPropertyType::Enum) {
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
    auto token = types_.RegisterStruct(schema, Move(ops));
    if (!token) {
        return Made::Failure(token.Error());
    }

    layout.types_ = &types_;
    layout.type_ = type;
    layout.token_ = token.Value();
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
        return finish(Move(lease));
    }

    bool found = false;
    for (const UniquePtr<PropertyBagLayout>& record : records_) {
        found = found || record->Type() == type;
    }

    if (!found) {
        if (auto reserved = records_.TryReserve(records_.Size() + 1); !reserved) {
            return finish(Result<TypeLease>::Failure(reserved.Error()));
        }

        auto built = Build(descs, type, reason);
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

    collecting_ = false;
    return Result<usize>::Success(collected);
}

} // namespace rocks

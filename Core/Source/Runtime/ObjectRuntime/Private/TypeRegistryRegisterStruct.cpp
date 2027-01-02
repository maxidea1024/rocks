#include "TypeRegistryInternal.h"
#include "TypeRegistryEditorMeta.h"
#include "TypeRegistryNetMeta.h"
#include "TypeRegistryRegisterInternal.h"

#include <Base/PlacementNew.h>
#include <Object/TypeRegistry.h>
#include <Core/Algorithms.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <Serialization/PackedRecordLayout.h>

// TypeRegistry struct 등록(RegisterStruct)과 클래스·struct 필드의 값 타입 레코드 해석
// (ResolveValueTypes — Enum·Struct 대상과 Map 키 enum의 native 대조·WorldOnly 소유자·Optional
// 내부·Map 값의 값 struct·의존 계수 한도)이다
// (Docs/Design/ReflectionFoundations.ko.md 4.6절). 필드 서술 검사는 TypeRegistryRegister.cpp,
// 등록 파일이 함께 쓰는 도우미 선언은 TypeRegistryRegisterInternal.h다.
namespace rocks {

namespace {

using detail::AddBytes;
using detail::CarriesKeyNativeType;
using detail::CarriesValueNativeType;
using detail::ContainsInheritedFields;
using detail::CopyBytes;
using detail::RecordTag;
using detail::ValidateEditorOnlyFieldIds;
using detail::ValidateFieldList;

// 클래스·struct가 받는 TypeFlags 비트다. 그 밖의 비트(클래스의 Atomic, struct의 Abstract·
// WorldOnly 포함)는 InvalidArgument다.
constexpr uint32 KnownStructFlags =
    static_cast<uint32>(TypeFlags::Atomic) | static_cast<uint32>(TypeFlags::NetInput) |
    static_cast<uint32>(TypeFlags::PropertyBag) | static_cast<uint32>(TypeFlags::Script);

// struct 함수표에서 필드 ID의 valueNativeType(key면 keyNativeType)을 찾는다.
const void* StructThunkType(const void* context, Guid fieldId, bool key) noexcept {
    const auto& fields = *static_cast<const Span<const RuntimeStructFieldOps>*>(context);
    for (const RuntimeStructFieldOps& field : fields) {
        if (field.fieldId == fieldId) {
            return key ? field.keyNativeType : field.valueNativeType;
        }
    }

    return nullptr;
}

// 묶음 배열의 원소가 될 수 없는 멤버 플래그다. 저장마다 구성이 달라지기 때문이다.
constexpr uint32 PackedExcludedFlags = static_cast<uint32>(FieldFlags::Transient) |
                                       static_cast<uint32>(FieldFlags::EditorOnly) |
                                       static_cast<uint32>(FieldFlags::DuplicateTransient) |
                                       static_cast<uint32>(FieldFlags::NonTryoutDuplicateTransient);

bool IsPackedLeafKind(ValueKind kind) noexcept {
    switch (kind) {
    case ValueKind::Bool:
    case ValueKind::Int8:
    case ValueKind::Int16:
    case ValueKind::Int32:
    case ValueKind::Int64:
    case ValueKind::UInt8:
    case ValueKind::UInt16:
    case ValueKind::UInt32:
    case ValueKind::UInt64:
    case ValueKind::Enum:
    case ValueKind::Float32:
    case ValueKind::Float64:
        return true;
    default:
        return false;
    }
}

// Packed 배열의 원소 struct 조건이다(Docs/Design/PackedStructArray.ko.md 2.2절 — MetaCompiler와
// 같은 규칙): 멤버가 하나 이상이고 모두 숫자이거나 같은 조건의 struct다. nodes는 지금까지의 구성
// 노드 수다.
template <class RecordType>
bool FitsPackedArray(const RecordType& structure, uint32 depth, uint32& nodes) noexcept {
    const Span<const FieldSchema> fields = structure.schema.fields;
    // 에디터 데이터 없는 빌드의 schema에는 EditorOnly 멤버가 없고 ID 목록만 있다.
    if (depth > MaxPackedRecordDepth || fields.IsEmpty() ||
        !structure.schema.editorOnlyFieldIds.IsEmpty()) {
        return false;
    }

    for (usize index = 0; index < fields.Size(); ++index) {
        const FieldSchema& field = fields[index];
        if ((field.flags & PackedExcludedFlags) != 0 || ++nodes > MaxPackedRecordNodes) {
            return false;
        }

        if (field.value.kind == ValueKind::Struct) {
            const RecordType* member = structure.fieldTypes[index];
            if (member == nullptr || !FitsPackedArray(*member, depth + 1, nodes)) {
                return false;
            }
        } else if (!IsPackedLeafKind(field.value.kind)) {
            return false;
        }
    }

    return true;
}

} // namespace

Result<void> TypeRegistry::ResolveValueTypes(Span<const FieldSchema> fields,
                                             const void* (*thunkType)(const void*, Guid, bool),
                                             const void* context, bool ownerWorldOnly,
                                             Record** targets, Record** keyTargets, TypeId self,
                                             const void* selfNative) noexcept {
    // 필드 하나가 붙잡는 레코드는 값 대상과 키 대상 둘까지다(의존 계수 여유 판정).
    const usize maximumDependents = fields.Size() * 2;
    for (usize index = 0; index < fields.Size(); ++index) {
        const auto& field = fields[index];
        if (targets) {
            targets[index] = nullptr;
        }

        if (keyTargets) {
            keyTargets[index] = nullptr;
        }

        // Map 키가 Enum이면 키 대상 레코드를 가리킨다(리플렉션 B9f2 — ClassRef 키의 Base와 Soft
        // 키의 기대 타입은 값 자리처럼 붙잡지 않는다). 종류·native 키 대조는 값 대상과 같다.
        const ValueType& key = FieldKeyType(field);
        if (field.value.kind == ValueKind::Map && key.kind == ValueKind::Enum) {
            Record* keyTarget = FindVisibleLocked(key.type);
            if (!keyTarget) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            // 형식 지움 Map 상자(객체 밖 — ExternalFieldStorage 19절)의 enum 키는 C++ 타입이 없어
            // 대조하지 않는다(표지는 IsValidExternalField가 그 상자에만 허락한다).
            const void* keyThunk = thunkType(context, field.id, true);
            if (keyTarget->kind != TypeKind::Enum ||
                (keyThunk != keyTarget->ops.nativeType &&
                 keyThunk != detail::ErasedValueNativeType())) {
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }

            if (keyTarget->dependents >= NumericLimits<uint32>::Max() - maximumDependents) {
                return Result<void>::Failure(ErrorCode::Overflow);
            }

            if (keyTargets) {
                keyTargets[index] = keyTarget;
            }
        }

        // 대상 형식(배열이면 원소)이 Enum·Struct인 필드와 Base가 있는 InstancedStruct(리플렉션
        // B9k — InstancedStruct<Base>)만 레코드를 가리킨다.
        const ValueType& value = FieldTargetType(field);
        const bool enumeration = value.kind == ValueKind::Enum;
        if (value.kind == ValueKind::InstancedStruct) {
            if (value.type == TypeId{}) {
                continue;
            }

            // Base는 등록된 struct이고 담을 수 있는 struct여야 한다(detail::
            // CheckInstancedStructContent와 같은 조건 — 파생도 같은 형질을 상속한다). Base 레코드는
            // 의존으로 붙잡는다(실행 중 파생 판정이 그 레코드 사슬을 쓴다 — Unregister는 Busy).
            Record* base = FindVisibleLocked(value.type);
            if (!base) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            if (base->kind != TypeKind::Struct || base->containsStrongReference ||
                base->containsReferenceArray || base->containsInstancedStruct ||
                base->containsSelfReference || base->containsRequired ||
                base->requiresWorldOnlyOwner) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (base->dependents >= NumericLimits<uint32>::Max() - maximumDependents) {
                return Result<void>::Failure(ErrorCode::Overflow);
            }

            if (targets) {
                targets[index] = base;
            }

            continue;
        }

        if (!enumeration && value.kind != ValueKind::Struct) {
            continue;
        }

        // 자기 대상(ExternalFieldStorage XF-D27): 상자 간선(원소 배열·Optional·Map 값)만 받는다 —
        // 직접 멤버·정적 배열은 값이 무한하다. 형질 조건은 등록이 형질을 정한 뒤 본다.
        if (!enumeration && self != TypeId{} && value.type == self) {
            const ValueKind holder = field.value.kind;
            if (holder != ValueKind::Array && holder != ValueKind::Optional &&
                holder != ValueKind::Map) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (thunkType(context, field.id, false) != selfNative) {
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }

            // 자기 자신의 배열을 담은 struct는 숫자만 담은 것이 아니다.
            if (HasFlag(field.flags, FieldFlags::Packed)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            continue;
        }

        Record* target = FindVisibleLocked(value.type);

        if (!target) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        // 스키마로 해석한 대상과 정적 thunk의 C++ 타입이 어긋나지 않게 한다. 형식 지움 상자(객체 밖
        // enum 필드 — Docs/Design/ExternalFieldStorage.ko.md XF-D15)는 C++ 타입이 없어 대조하지
        // 않는다(표지는 IsValidExternalField가 단일 값 객체 밖 필드에만 허락한다).
        const TypeKind expected = enumeration ? TypeKind::Enum : TypeKind::Struct;
        const void* thunk = thunkType(context, field.id, false);
        const bool erased = enumeration && thunk == detail::ErasedValueNativeType();
        if (target->kind != expected || (!erased && thunk != target->ops.nativeType)) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        // enum 거름(Docs/Design/EditorMetadata 2.11절)은 등록된 enum 레코드로 본다.
        if (enumeration && !detail::ValidateFieldEnumFilter(field, target->enumSchema)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (!ownerWorldOnly && target->requiresWorldOnlyOwner) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 참조 struct 원소 배열(StructRefArray)의 원소는 Registry 컨테이너를 담지 않는다(원소
        // 블록이 owner 저장소 밖이라 Registry가 그 컨테이너의 변경을 거부한다 — 5.6절 결정 15).
        if (field.value.kind == ValueKind::Array && target->containsStrongReference &&
            target->containsReferenceArray) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        uint32 packedNodes = 0;
        if (HasFlag(field.flags, FieldFlags::Packed) && !FitsPackedArray(*target, 1, packedNodes)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 정적 배열(리플렉션 B9g)의 원소 struct는 Registry 컨테이너를 담지 않는다(참조 struct
        // 원소는 소유 저장소 안이라 받지만, 원소 안 ObjectRefArray·StructRefArray·ObjectRefMap은
        // 경로·복원 시험 범위 밖으로 두고 거부한다 — Docs/Design/ReflectionExtensions.ko.md 8절
        // "구현(B9g)에서 정한 점").
        if (field.value.kind == ValueKind::StaticArray && target->containsReferenceArray) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // Optional의 내부 struct와 Map의 값 struct는 값 struct다(참조 struct는 null이 이미
        // "없음"이고, Optional·Map 안의 간선은 GC·관찰자 계수가 따라가지 않는다 —
        // Docs/Design/ReflectionExtensions.ko.md 1.3·6·7.2절).
        if ((field.value.kind == ValueKind::Optional || field.value.kind == ValueKind::Map) &&
            target->containsStrongReference) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (target->dependents >= NumericLimits<uint32>::Max() - maximumDependents) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }

        if (targets) {
            targets[index] = target;
        }
    }

    return Result<void>::Success();
}

Result<TypeRegistrationToken> TypeRegistry::RegisterStruct(const TypeSchema& schema,
                                                           RuntimeStructOps ops) noexcept {
    return RegisterStructRecord(schema, Move(ops), nullptr);
}

Result<TypeRegistrationToken>
TypeRegistry::RegisterStructRecord(const TypeSchema& schema, RuntimeStructOps ops,
                                   const TypeRegistrationToken* replacing) noexcept {
    if (platform::CurrentThreadId() != ownerThread_) {
        return Result<TypeRegistrationToken>::Failure(ErrorCode::WrongThread);
    }

    if (schema.id == Guid{} || schema.version == 0 || schema.baseType == schema.id ||
        schema.functions.Size() != 0 || schema.withinType != TypeId{} ||
        schema.subobjects.Size() != 0 || schema.interfaces.Size() != 0 ||
        schema.subobjectListField != Guid{} || schema.subobjectRootField != Guid{} ||
        schema.subobjectAttachField != Guid{} || (schema.flags & ~KnownStructFlags) != 0 ||
        ops.size == 0 || ops.alignment == 0 || (ops.alignment & (ops.alignment - 1)) != 0 ||
        !ops.nativeType || !ops.construct || !ops.destroy ||
        (ops.constructWith != nullptr && ops.construct != &detail::ConstructWithoutContext) ||
        ops.fields.Size() != schema.fields.Size() ||
        !StringView(schema.name.Data(), schema.name.Size()).ValidateUtf8() ||
        (schema.toolName.Size() != 0 && !IsTypeToolName(schema.toolName)) ||
        // 묶음 struct는 숨김이라 도구 이름 색인에 들어가지 않는다(SRD13).
        (HasFlag(schema.flags, TypeFlags::PropertyBag) && schema.toolName.Size() != 0)) {
        return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
    }

    usize typedFields = 0;
    if (auto validated = ValidateFieldList(schema.fields, true, typedFields); !validated) {
        return Result<TypeRegistrationToken>::Failure(validated.Error());
    }

    // struct는 부분 metadata를 허용하지 않는다: 모든 필드가 typed이고 함수표는 스키마와 1:1이며
    // Transient가 아닌 필드는 codec을 가진다.
    if (typedFields != schema.fields.Size()) {
        return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto listed = ValidateEditorOnlyFieldIds(schema.fields, schema.editorOnlyFieldIds);
        !listed) {
        return Result<TypeRegistrationToken>::Failure(listed.Error());
    }

    bool strongReference = false;
    bool required = false;
    bool referenceArray = false;
    bool nameMember = false;
    bool weakMember = false;
    bool instancedMember = false;
    bool selfMember = false;
    for (const FieldSchema& field : schema.fields) {
        // 강한 참조 멤버: 단일 참조·ObjectRefArray·ObjectRef 원소 정적 배열·ObjectRefMap(대상
        // 형식이 ObjectReference).
        const bool referenceTarget = FieldTargetType(field).kind == ValueKind::ObjectReference;
        // Name 멤버: 단일 Name·Array<Name>·Name 원소 Set·Name 값이나 키의 Map(Transient 포함 — 관찰
        // struct 제한이 쓴다).
        nameMember = nameMember || FieldTargetType(field).kind == ValueKind::Name ||
                     FieldKeyType(field).kind == ValueKind::Name;
        // weak 참조 멤버: 단일 WeakObjectRef와 Array<WeakObjectRef>(Transient 포함 — 관찰 struct
        // 제한이 쓴다).
        weakMember = weakMember || FieldTargetType(field).kind == ValueKind::WeakObjectReference;
        // InstancedStruct·PropertyBag 멤버: 단일·원소 배열·정적 배열·Map 값(리플렉션 B9j·B9n —
        // Transient 포함). 둘 다 실행 중 정해지는 struct 내용을 담아 같은 형질로 중첩을 막는다.
        const ValueKind targetKind = FieldTargetType(field).kind;
        instancedMember = instancedMember || targetKind == ValueKind::InstancedStruct ||
                          targetKind == ValueKind::PropertyBag;
        strongReference = strongReference || referenceTarget;
        // Registry 컨테이너 멤버: ObjectRefArray와 ObjectRefMap(리플렉션 B9f4 — 원소 블록이 owner
        // 저장소 밖인 StructRefArray 원소 struct에는 둘 수 없다, RF 결정 15).
        referenceArray =
            referenceArray ||
            ((field.value.kind == ValueKind::Array || field.value.kind == ValueKind::Map) &&
             referenceTarget);
        // Transient 멤버는 저장·복원하지 않으므로 Required 실효 값 검사 대상이 아니다. 배열 멤버의
        // Required(원소마다 non-null)도 센다 — 검사는 누락 여부와 무관하게 실효 값을 본다
        // (Docs/Design/ObjectFoundations.ko.md 4절).
        required = required || (HasFlag(field.flags, FieldFlags::Required) &&
                                !HasFlag(field.flags, FieldFlags::Transient));
        const RuntimeStructFieldOps* match = nullptr;
        usize found = 0;
        for (const RuntimeStructFieldOps& candidate : ops.fields) {
            if (candidate.fieldId == field.id) {
                match = &candidate;
                ++found;
            }
        }

        if (found != 1 || CarriesValueNativeType(field) != (match->valueNativeType != nullptr) ||
            CarriesKeyNativeType(field) != (match->keyNativeType != nullptr) ||
            (match->encode == nullptr) != (match->decode == nullptr) ||
            (!HasFlag(field.flags, FieldFlags::Transient) && !match->encode)) {
            return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
        }
    }

    constexpr usize fieldOffset =
        (sizeof(Record) + alignof(FieldSchema) - 1) & ~(alignof(FieldSchema) - 1);
    const usize fieldEnd = fieldOffset + schema.fields.Size() * sizeof(FieldSchema);
    const usize opsOffset =
        (fieldEnd + alignof(RuntimeStructFieldOps) - 1) & ~(alignof(RuntimeStructFieldOps) - 1);
    const usize opsEnd = opsOffset + schema.fields.Size() * sizeof(RuntimeStructFieldOps);
    const usize typesOffset = (opsEnd + alignof(Record*) - 1) & ~(alignof(Record*) - 1);
    // 값 대상과 키 대상(리플렉션 B9f2) 레코드 포인터를 이어 둔다.
    const usize typesEnd = typesOffset + 2 * schema.fields.Size() * sizeof(Record*);
    const usize orderOffset = (typesEnd + alignof(uint32) - 1) & ~(alignof(uint32) - 1);
    // 편집 메타데이터 블록(Docs/Design/EditorMetadata 1.1절 — 멤버·타입)을 색인 뒤에 둔다.
    auto fieldEditorChecked = detail::ValidateFieldEditorMetas(schema.fields);
    if (!fieldEditorChecked) {
        return Result<TypeRegistrationToken>::Failure(fieldEditorChecked.Error());
    }

    detail::EditorMetaBlockLayout fieldEditorBlock = fieldEditorChecked.Value();
    auto typeEditorChecked = detail::ValidateTypeEditorMeta(
        schema.editor, schema.name, schema.flags, true, schema.fields, schema.functions);
    if (!typeEditorChecked) {
        return Result<TypeRegistrationToken>::Failure(typeEditorChecked.Error());
    }

    detail::EditorMetaBlockLayout typeEditorBlock = typeEditorChecked.Value();
    // 복제 값 지정자 블록(Docs/Design/GameNetworking 6.16절 — 멤버)이다.
    auto netChecked =
        detail::ValidateFieldNetMetas(schema.fields, HasFlag(schema.flags, TypeFlags::NetInput)
                                                         ? detail::NetMetaPlace::InputMember
                                                         : detail::NetMetaPlace::StructMember);
    if (!netChecked) {
        return Result<TypeRegistrationToken>::Failure(netChecked.Error());
    }

    detail::NetMetaBlockLayout netBlock = netChecked.Value();
    const usize fieldEditorsEnd =
        fieldEditorBlock.Place(orderOffset + schema.fields.Size() * sizeof(uint32));
    const usize typeEditorEnd = typeEditorBlock.Place(fieldEditorsEnd);
    const usize netEnd = netBlock.Place(typeEditorEnd);
    // EditorOnly 필드 ID 목록(Guid 정렬)을 문자열보다 먼저 둔다.
    const usize idsOffset = (netEnd + alignof(Guid) - 1) & ~(alignof(Guid) - 1);
    usize bytes = idsOffset + schema.editorOnlyFieldIds.Size() * sizeof(Guid);
    if (!AddBytes(bytes, schema.name.Size()) || !AddBytes(bytes, schema.toolName.Size()) ||
        !AddBytes(bytes, fieldEditorBlock.textBytes) ||
        !AddBytes(bytes, typeEditorBlock.textBytes) || !AddBytes(bytes, netBlock.textBytes)) {
        return Result<TypeRegistrationToken>::Failure(ErrorCode::Overflow);
    }

    for (const FieldSchema& field : schema.fields) {
        if (!AddBytes(bytes, field.name.Size()) || !AddBytes(bytes, field.attributes.Size()) ||
            !AddBytes(bytes, field.displayName.Size()) || !AddBytes(bytes, field.toolName.Size())) {
            return Result<TypeRegistrationToken>::Failure(ErrorCode::Overflow);
        }
    }

    uint32 depth = 1;
    bool requiresWorldOnlyOwner = ops.requiresWorldOnlyOwner;
    Record* base = nullptr;
    // 새 revision이 대신할 현재 레코드다(TR-D2 개정 5).
    Record* replaced = nullptr;
    {
        platform::LockGuard lock(gate_);
        if (closed_ || mutating_ || nextGeneration_ == 0) {
            return Result<TypeRegistrationToken>::Failure(closed_     ? ErrorCode::ShuttingDown
                                                          : mutating_ ? ErrorCode::Busy
                                                                      : ErrorCode::Overflow);
        }

        if (replacing != nullptr) {
            auto found = FindReplacedLocked(*replacing, TypeKind::Struct);
            if (!found) {
                return Result<TypeRegistrationToken>::Failure(found.Error());
            }

            replaced = found.Value();
        }

        // 같은 C++ struct를 다른 ID로 다시 등록하지 않는다(생성 thunk는 생성 ID 하나만 받는다).
        // revision 등록은 옛 revision 자신과의 겹침을 보지 않는다.
        const Record* sameNative = FindNativeLocked(ops.nativeType, TypeKind::Struct);
        const Record* sameName = FindToolNameLocked(schema.toolName);
        if ((replacing == nullptr && FindLocked(schema.id) != nullptr) ||
            (sameNative != nullptr && sameNative != replaced) ||
            (sameName != nullptr && sameName != replaced)) {
            return Result<TypeRegistrationToken>::Failure(ErrorCode::AlreadyExists);
        }

        // 리플렉션 base struct(리플렉션 B9k — Docs/Design/ReflectionExtensions.ko.md 12절)는 등록된
        // struct이고, 파생 스키마가 base 필드를 같은 안정 ID·표현으로 펼쳐 담아야 한다(클래스와
        // 같다 — 형질·깊이는 펼친 필드로 계산되므로 상속 필드까지 들어간다). Atomic과
        // NetInput은 base에서 상속되고 끌 수 없다. base 레코드는 의존으로 붙잡는다(base
        // Unregister는 Busy).
        if (schema.baseType != TypeId{}) {
            base = FindVisibleLocked(schema.baseType);
            if (!base) {
                return Result<TypeRegistrationToken>::Failure(ErrorCode::NotFound);
            }

            if (base->kind != TypeKind::Struct ||
                base->dependents == NumericLimits<uint32>::Max()) {
                return Result<TypeRegistrationToken>::Failure(
                    base->kind != TypeKind::Struct ? ErrorCode::TypeMismatch : ErrorCode::Overflow);
            }

            constexpr uint32 Inherited =
                static_cast<uint32>(TypeFlags::Atomic) | static_cast<uint32>(TypeFlags::NetInput);
            if ((base->schema.flags & Inherited & ~schema.flags) != 0) {
                return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
            }

            if (!ContainsInheritedFields(base->schema.fields, schema.fields)) {
                return Result<TypeRegistrationToken>::Failure(ErrorCode::TypeMismatch);
            }

            // base의 NATIVE 멤버 WorldOnly 소유자 형질은 필드로 드러나지 않으므로 레코드에서
            // 상속한다.
            requiresWorldOnlyOwner = requiresWorldOnlyOwner || base->requiresWorldOnlyOwner;
        }

        // struct는 WorldOnly 형질을 거부하지 않고 전파한다(그것을 필드로 둔 클래스가 판정한다).
        Span<const RuntimeStructFieldOps> thunks = ops.fields;
        if (auto resolved = ResolveValueTypes(schema.fields, &StructThunkType, &thunks, true,
                                              nullptr, nullptr, schema.id, ops.nativeType);
            !resolved) {
            return Result<TypeRegistrationToken>::Failure(resolved.Error());
        }

        // 멤버 struct와 struct 원소 배열 멤버의 형질을 전파한다(원소 배열 멤버의 깊이도 원소 깊이 +
        // 1). Required 후손은 struct 멤버와 원소 struct 모두에서 전파한다(Required 실효 값 검사의
        // 가지치기 — Transient 멤버 아래는 저장하지 않으므로 뺀다). 참조 struct 원소 배열
        // (StructRefArray) 멤버는 그 자체가 Registry 컨테이너다.
        for (const FieldSchema& field : schema.fields) {
            const ValueType& value = FieldTargetType(field);
            if (value.kind != ValueKind::Struct) {
                continue;
            }

            const bool array = field.value.kind == ValueKind::Array;
            if (const Record* record = FindVisibleLocked(value.type)) {
                depth = record->depth + 1 > depth ? record->depth + 1 : depth;
                strongReference = strongReference || record->containsStrongReference;
                required = required || (record->containsRequired &&
                                        !HasFlag(field.flags, FieldFlags::Transient));
                requiresWorldOnlyOwner = requiresWorldOnlyOwner || record->requiresWorldOnlyOwner;
                referenceArray = referenceArray || (array ? record->containsStrongReference
                                                          : record->containsReferenceArray);
                nameMember = nameMember || record->containsName;
                weakMember = weakMember || record->containsWeakReference;
                instancedMember = instancedMember || record->containsInstancedStruct;
                selfMember = selfMember || record->containsSelfReference;
            }
        }

        // 자기 대상 자리(XF-D27)는 자기 형질로 비자기 대상과 같은 원소 자리 조건을 본다: Optional
        // 내부·Map 값은 값 struct다. 원소 배열은 강한 참조를 담으면 자기 원소 배열이 참조 struct
        // 원소 배열(Registry 컨테이너)이 되어 원소가 Registry 컨테이너를 담게 된다 — 같은 거부다.
        for (const FieldSchema& field : schema.fields) {
            const ValueType& value = FieldTargetType(field);
            if (value.kind != ValueKind::Struct || value.type != schema.id) {
                continue;
            }

            if (strongReference) {
                return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
            }

            selfMember = true;
        }

        // 수동 등록의 깊이 방어(MetaCompiler RMC2303이 먼저 막는다)와 Trace 계약.
        if (depth > MaxStructDepth || (ops.trace != nullptr) != strongReference) {
            return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
        }

        // 검증 hook(Docs/Design/CurveData/README.ko.md 9.1절)은 통째로 복사·교환할 수 있는 참조
        // 없는 값 struct에만 둔다(MetaCompiler RMC2309가 먼저 막는다). 자기 hook이 있으면 트리
        // 검증도 있다.
        if (ops.validate &&
            (strongReference || referenceArray || !ops.validateTree || !ops.copy || !ops.swap)) {
            return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
        }

        mutating_ = true;
    }

    // 색인 공간은 레코드보다 먼저 준비한다(실패하면 아무것도 바꾸지 않는다).
    IndexGrowth growth(allocator_);
    if (auto prepared = PrepareIndexes(growth, true, schema.toolName.Size() != 0); !prepared) {
        platform::LockGuard lock(gate_);
        mutating_ = false;
        return Result<TypeRegistrationToken>::Failure(prepared.Error());
    }

    auto memory = allocator_.Allocate(bytes, alignof(Record), RecordTag);
    if (!memory) {
        platform::LockGuard lock(gate_);
        mutating_ = false;
        return Result<TypeRegistrationToken>::Failure(memory.Error());
    }

    if (!memory.Value()) {
        platform::Fatal("Allocator returned null TypeRegistry record");
    }

    Record* record = ::new (memory.Value()) Record();
    auto* block = static_cast<uint8*>(memory.Value());
    auto* fields = reinterpret_cast<FieldSchema*>(block + fieldOffset);
    auto* fieldOps = reinterpret_cast<RuntimeStructFieldOps*>(block + opsOffset);
    auto* fieldTypes = reinterpret_cast<Record**>(block + typesOffset);
    Record** fieldKeyTypes = fieldTypes + schema.fields.Size();
    auto* fieldOrder = reinterpret_cast<uint32*>(block + orderOffset);
    uint8* cursor = static_cast<uint8*>(memory.Value()) + idsOffset;
    {
        // mutating_이 등록·해제를 막으므로 위에서 확인한 레코드가 그대로 있다.
        platform::LockGuard lock(gate_);
        Span<const RuntimeStructFieldOps> thunks = ops.fields;
        if (!ResolveValueTypes(schema.fields, &StructThunkType, &thunks, true, fieldTypes,
                               fieldKeyTypes, schema.id, ops.nativeType)) {
            platform::Fatal("TypeRegistry value type dependency vanished during registration");
        }
    }

    // 자기 대상 칸은 새 레코드다(공개 전 — 의존 계수는 올리지 않는다, XF-D28).
    for (usize index = 0; index < schema.fields.Size(); ++index) {
        const ValueType& value = FieldTargetType(schema.fields[index]);
        if (value.kind == ValueKind::Struct && value.type == schema.id) {
            fieldTypes[index] = record;
        }
    }

    record->kind = TypeKind::Struct;
    record->fieldTypes = fieldTypes;
    record->fieldKeyTypes = fieldKeyTypes;
    record->schema.id = schema.id;
    record->schema.version = schema.version;
    record->schema.flags = schema.flags;
    record->schema.baseType = schema.baseType;
    record->base = base;
    record->schema.editorOnlyFieldIds = CopyBytes(schema.editorOnlyFieldIds, cursor);
    record->schema.name = CopyBytes(schema.name, cursor);
    record->schema.toolName = CopyBytes(schema.toolName, cursor);
    record->schema.fields = {fields, schema.fields.Size()};
    for (usize index = 0; index < schema.fields.Size(); ++index) {
        ::new (fields + index) FieldSchema(schema.fields[index]);
        fields[index].name = CopyBytes(schema.fields[index].name, cursor);
        fields[index].attributes = CopyBytes(schema.fields[index].attributes, cursor);
        fields[index].displayName = CopyBytes(schema.fields[index].displayName, cursor);
        fields[index].toolName = CopyBytes(schema.fields[index].toolName, cursor);
        // 멤버 함수표는 스키마 순서로 둔다(codec이 index로 바로 찾는다).
        for (const RuntimeStructFieldOps& candidate : ops.fields) {
            if (candidate.fieldId == fields[index].id) {
                ::new (fieldOps + index) RuntimeStructFieldOps(candidate);
                break;
            }
        }

        fieldOrder[index] = static_cast<uint32>(index);
    }

    detail::CopyFieldEditorMetas(fieldEditorBlock, static_cast<uint8*>(memory.Value()),
                                 schema.fields, fields, cursor);
    detail::CopyFieldNetMetas(netBlock, static_cast<uint8*>(memory.Value()), schema.fields, fields,
                              cursor);
    record->schema.editor = detail::CopyTypeEditorMeta(
        typeEditorBlock, static_cast<uint8*>(memory.Value()), schema.editor, cursor);
    algo::Sort(Span<uint32>(fieldOrder, schema.fields.Size()),
               [fields](uint32 left, uint32 right) noexcept {
                   const Guid a = fields[left].id;
                   const Guid b = fields[right].id;
                   return a.high != b.high ? a.high < b.high : a.low < b.low;
               });
    record->fieldOrder = fieldOrder;
    record->depth = depth;
    record->containsStrongReference = strongReference;
    record->containsRequired = required;
    record->requiresWorldOnlyOwner = requiresWorldOnlyOwner;
    record->containsReferenceArray = referenceArray;
    record->containsName = nameMember;
    record->containsWeakReference = weakMember;
    record->containsInstancedStruct = instancedMember;
    record->containsSelfReference = selfMember;
    record->ops.size = ops.size;
    record->ops.alignment = ops.alignment;
    record->ops.nativeType = ops.nativeType;
    record->ops.module = Move(ops.module);
    record->structOps.size = ops.size;
    record->structOps.alignment = ops.alignment;
    record->structOps.nativeType = ops.nativeType;
    record->structOps.construct = ops.construct;
    record->structOps.constructWith = ops.constructWith;
    record->structOps.constructContext = ops.constructContext;
    record->structOps.destroy = ops.destroy;
    record->structOps.trace = ops.trace;
    record->structOps.migrate = ops.migrate;
    record->structOps.copy = ops.copy;
    record->structOps.swap = ops.swap;
    record->structOps.validate = ops.validate;
    record->structOps.validateTree = ops.validateTree;
    record->structOps.reflectedBase = ops.reflectedBase;
    record->structOps.requiresWorldOnlyOwner = requiresWorldOnlyOwner;
    record->structOps.fields = {fieldOps, schema.fields.Size()};

    platform::LockGuard lock(gate_);
    if (replaced != nullptr) {
        RetireLocked(replaced, record);
    }

    PublishLocked(record, growth);
    if (base) {
        ++base->dependents;
    }

    for (usize fieldIndex = 0; fieldIndex < schema.fields.Size(); ++fieldIndex) {
        if (fieldTypes[fieldIndex] && fieldTypes[fieldIndex] != record) {
            ++fieldTypes[fieldIndex]->dependents;
        }

        if (fieldKeyTypes[fieldIndex]) {
            ++fieldKeyTypes[fieldIndex]->dependents;
        }
    }

    mutating_ = false;
    return Result<TypeRegistrationToken>::Success({domain_, record->generation, schema.id});
}

} // namespace rocks

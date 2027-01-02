#include "ExternalFields.h"
#include "TypeRegistryEditorMeta.h"
#include "TypeRegistryFunctions.h"
#include "TypeRegistryInternal.h"
#include "TypeRegistryNetMeta.h"
#include "TypeRegistryRegisterInternal.h"
#include "TypeRegistryInterfaces.h"
#include "TypeRegistrySubobjects.h"

#include <Base/PlacementNew.h>
#include <Object/TypeRegistry.h>
#include <Core/Algorithms.h>
#include <Core/Text/AsciiIdentifier.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>

// TypeRegistry 클래스 등록(Register)과 클래스·struct가 함께 쓰는 필드 서술 검사(ValidateFieldList·
// CarriesValueNativeType)·식별자 판정(IsAsciiIdentifier)이다. enum 등록은
// TypeRegistryRegisterEnum.cpp, struct 등록과 필드 값 타입 레코드 해석(ResolveValueTypes)은
// TypeRegistryRegisterStruct.cpp, 등록 파일이 함께 쓰는 도우미 선언은
// TypeRegistryRegisterInternal.h다.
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
constexpr uint32 KnownClassFlags =
    static_cast<uint32>(TypeFlags::Abstract) | static_cast<uint32>(TypeFlags::WorldOnly) |
    static_cast<uint32>(TypeFlags::Transient) | static_cast<uint32>(TypeFlags::Deprecated) |
    static_cast<uint32>(TypeFlags::EditorOnly) | static_cast<uint32>(TypeFlags::Script) |
    static_cast<uint32>(TypeFlags::NoDefaultRoot);

constexpr uint32 KnownFieldFlags =
    static_cast<uint32>(FieldFlags::Transient) | static_cast<uint32>(FieldFlags::ReadOnly) |
    static_cast<uint32>(FieldFlags::EditorOnly) | static_cast<uint32>(FieldFlags::Required) |
    static_cast<uint32>(FieldFlags::DuplicateTransient) |
    static_cast<uint32>(FieldFlags::NonTryoutDuplicateTransient) |
    static_cast<uint32>(FieldFlags::SaveGame) |
    static_cast<uint32>(FieldFlags::TextExportTransient) |
    static_cast<uint32>(FieldFlags::LazyLoad) | static_cast<uint32>(FieldFlags::TextMapMergeByKey) |
    static_cast<uint32>(FieldFlags::Notify) | static_cast<uint32>(FieldFlags::ScriptReadOnly) |
    static_cast<uint32>(FieldFlags::ScriptWritable) |
    static_cast<uint32>(FieldFlags::ScriptAssignable) | BindingUsageFieldFlags |
    static_cast<uint32>(FieldFlags::BindOptional) |
    static_cast<uint32>(FieldFlags::LooseReference) | static_cast<uint32>(FieldFlags::Packed);

// Sparks 노출 표지 셋이다(하나까지 — Docs/Design/ScriptRuntime/10-EI2g.ko.md g-D1).
constexpr uint32 ScriptFieldExposureFlags = static_cast<uint32>(FieldFlags::ScriptReadOnly) |
                                            static_cast<uint32>(FieldFlags::ScriptWritable) |
                                            static_cast<uint32>(FieldFlags::ScriptAssignable);

// 복제 제외 플래그다. Required와 함께 쓰면 InvalidArgument다(리플렉션 B9h1 — 복제본이 늘 null을
// 가져 패키지 저장의 rejectMissingRequired가 실패한다).
constexpr uint32 DuplicateExcludedFlags =
    static_cast<uint32>(FieldFlags::DuplicateTransient) |
    static_cast<uint32>(FieldFlags::NonTryoutDuplicateTransient);

// 이벤트 필드가 받는 플래그다(Docs/Design/EventReflection.ko.md ED15 — EditorOnly는 에디터 데이터
// 빌드에만 있다, Transient·SaveGame·복제 제외 둘은 바인딩 저장·복제(EV3a)가 쓴다 — 지금은 효과
// 없음, ScriptAssignable은 Sparks `on` 노출 — ScriptRuntime 10장 g-D1).
constexpr uint32 EventFieldFlags = static_cast<uint32>(FieldFlags::Transient) |
                                   static_cast<uint32>(FieldFlags::EditorOnly) |
                                   static_cast<uint32>(FieldFlags::SaveGame) |
                                   static_cast<uint32>(FieldFlags::DuplicateTransient) |
                                   static_cast<uint32>(FieldFlags::NonTryoutDuplicateTransient) |
                                   static_cast<uint32>(FieldFlags::ScriptAssignable);

bool SameBytes(Span<const char> left, Span<const char> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// 클래스 필드(structMember면 struct 멤버)의 값 종류로 등록할 수 있는지다. 종류는 성질 표
// (Meta/TypeSchema.h ValueKindProperties)로 판정하고, Opaque는 수동 메타데이터의 비typed 필드라 표
// 밖에서 받는다(struct는 typed 필드 수 검사가 Opaque 멤버를 거부한다).
bool SupportedFieldKind(ValueKind kind, bool structMember) noexcept {
    return kind == ValueKind::Opaque ||
           (structMember ? ValueKindCanBeStructMember(kind) : ValueKindCanBeField(kind));
}

// FieldValue로 통째 읽고 쓰지 않는 필드다(필드 단위 aggregate — struct 값·배열·Optional<값 struct>:
// read·write·writeStaged가 없어야 하고 Transient가 아니면 codec이 필수다).
bool IsAggregateField(const FieldSchema& field) noexcept {
    return FieldIsAggregate(field);
}

// Registry 참조·컨테이너 API가 쓸 수 있는 Notify 필드다(강한 참조와 aggregate — 함수표에 storage가
// 있어야 한다, Docs/Design/ChangeNotification.ko.md CN-D10).
bool NotifyNeedsStorage(const FieldSchema& field) noexcept {
    return HasFlag(field.flags, FieldFlags::Notify) &&
           (field.value.kind == ValueKind::ObjectReference || IsAggregateField(field));
}

// 클래스 함수표에서 필드 ID의 valueNativeType(key면 keyNativeType)을 찾는다(ResolveValueTypes의
// thunkType).
const void* ClassThunkType(const void* context, Guid fieldId, bool key) noexcept {
    const auto& fields = *static_cast<const Span<const RuntimeFieldOps>*>(context);
    for (const RuntimeFieldOps& field : fields) {
        if (field.fieldId == fieldId) {
            return key ? field.keyNativeType : field.valueNativeType;
        }
    }

    return nullptr;
}

} // namespace

namespace detail {

bool IsAsciiIdentifier(Span<const char> text) noexcept {
    return ::rocks::IsAsciiIdentifier(StringView(text.Data(), text.Size()));
}

Result<void> ValidateEditorOnlyFieldIds(Span<const FieldSchema> fields,
                                        Span<const Guid> ids) noexcept {
    // 필드 목록 상한(ValidateFieldList)과 같다.
    constexpr usize MaxEditorOnlyFieldIds = 4096;
    if (ids.Size() > MaxEditorOnlyFieldIds) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < ids.Size(); ++index) {
        if (ids[index] == Guid{}) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize previous = 0; previous < index; ++previous) {
            if (ids[previous] == ids[index]) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        for (usize field = 0; field < fields.Size(); ++field) {
            if (fields[field].id == ids[index] &&
                !HasFlag(fields[field].flags, FieldFlags::EditorOnly)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ValidateFieldList(Span<const FieldSchema> fields, bool structMembers,
                               usize& typedFields) noexcept {
    typedFields = 0;
    if (fields.Size() > 4096) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < fields.Size(); ++index) {
        const auto& field = fields[index];
        // 대상 형식은 배열이면 원소, Optional이면 내부, 아니면 값이다(Docs/Design/
        // ReflectionFoundations.ko.md 5.6절, ReflectionExtensions.ko.md 6절). Array 필드는
        // value.type 0, 원소 종류는 성질 표의 Array 원소 종류(Opaque·Array 거부), maxElements는 [1,
        // MaxArrayElements]이다. Optional 필드는 value.type 0, 내부 종류는 성질 표의 Optional 내부
        // 종류(참조·컨테이너·Optional 거부 — 참조 struct는 ResolveValueTypes가 거부한다),
        // maxElements 0이다. 그 밖의 필드는 element = {Opaque, 0}·maxElements 0이다.
        // Map 필드(리플렉션 B9f2)는 value.type 0, 키 종류는 성질 표의 Map 키 종류, 값 종류는 Map 값
        // 종류(ObjectReference는 ObjectRefMap — 리플렉션 B9f4, 참조 struct는 ResolveValueTypes가
        // 거부한다), maxElements는 배열과 같은 범위다. Set 필드는 원소 종류가
        // Set 원소 종류다. Map이 아닌 필드의 key는 {Opaque, 0}이다. StaticArray 필드(리플렉션
        // B9g)는 value.type 0, 원소 종류는 성질 표의 정적 배열 원소 종류(참조 struct 포함 —
        // Registry 컨테이너를 담은 원소 struct는 ResolveValueTypes가 거부한다), maxElements는
        // 정확한 원소 수 N으로 [1, MaxStaticArrayElements]이다.
        const bool array = field.value.kind == ValueKind::Array;
        const bool fixed = field.value.kind == ValueKind::StaticArray;
        const bool optional = field.value.kind == ValueKind::Optional;
        const bool map = field.value.kind == ValueKind::Map;
        const bool set = field.value.kind == ValueKind::Set;
        const ValueType& target = FieldTargetType(field);
        const ValueType& key = FieldKeyType(field);
        const bool counted = field.value.type == TypeId{} && field.maxElements >= 1 &&
                             field.maxElements <= MaxArrayElements;
        const bool arrayShape = array   ? counted && ValueKindCanBeArrayElement(field.element.kind)
                                : fixed ? field.value.type == TypeId{} && field.maxElements >= 1 &&
                                              field.maxElements <= MaxStaticArrayElements &&
                                              ValueKindCanBeStaticArrayElement(field.element.kind)
                                : optional ? field.value.type == TypeId{} &&
                                                 ValueKindCanBeOptionalInner(field.element.kind) &&
                                                 field.maxElements == 0
                                : map ? counted && ValueKindCanBeMapValue(field.element.kind) &&
                                            ValueKindCanBeMapKey(key.kind)
                                : set
                                    ? counted && ValueKindCanBeSetElement(field.element.kind)
                                    : field.element.kind == ValueKind::Opaque &&
                                          field.element.type == TypeId{} && field.maxElements == 0;
        // 키 대상 type은 키 종류가 대상 타입 종류일 때만 쓰고(Enum ID·ClassRef Base 필수, Soft 기대
        // 타입 선택) 그 밖은 0이다. Map이 아닌 필드의 key는 {Opaque, 0}이다.
        const bool keyShape =
            map ? (ValueKindHasTargetType(key.kind) || key.type == TypeId{}) &&
                      (!ValueKindRequiresTargetId(key.kind) || key.type != TypeId{})
                : key.kind == ValueKind::Opaque && key.type == TypeId{};
        // Required는 성질 표가 허용하는 대상 종류(typed 참조·소프트 참조, 배열이면 원소)에만 뜻이
        // 있다(저장이 null을 검사하려면 접근기·codec이 있어야 한다). Optional은 대상 종류가 내부
        // 종류이고 Optional 내부 종류는 모두 Required를 받지 않으므로 같은 판정이 거부한다(성질
        // 표의 불변식 — Meta/TypeSchema.h static_assert). 도구 이름은 비어 있거나 ASCII 식별자다.
        // 이벤트 필드(Docs/Design/EventReflection.ko.md ED15)는 클래스에만 두고 값 모양이 없다
        // (Opaque·0, bundle 없음), 이름은 ASCII 식별자, flag는 EventFieldFlags만이다. 인자는
        // ValidateEventList가 본다. 이벤트가 아닌 필드(struct 멤버 포함)는 인자가 없다.
        const bool event = IsEventField(field);
        if ((event && (structMembers || field.value.kind != ValueKind::Opaque ||
                       !IsAsciiIdentifier(field.name) || (field.flags & ~EventFieldFlags) != 0)) ||
            (!event && field.eventParameters.Size() != 0)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 변경 통지 대상은 클래스의 EditorOnly 아닌 값·참조 필드다(struct 멤버는 그것을 담은
        // 최상위 필드로 통지한다 — Docs/Design/ChangeNotification.ko.md CN-D1).
        if (HasFlag(field.flags, FieldFlags::Notify) &&
            (structMembers || HasFlag(field.flags, FieldFlags::EditorOnly))) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // Sparks 노출 표지는 하나까지이고, ScriptAssignable은 이벤트 필드만·이벤트 필드는
        // ScriptAssignable만이다(g-D1).
        const uint32 exposure = field.flags & ScriptFieldExposureFlags;
        if ((exposure & (exposure - 1)) != 0 ||
            (exposure != 0 &&
             (exposure == static_cast<uint32>(FieldFlags::ScriptAssignable)) != event)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // binding 용도 마커는 하나까지, BindOptional은 BindInput과 함께만, EditorOnly 필드에는 오지
        // 않는다(Docs/Design/StateTree/07-PropertyBinding.ko.md 7.3절 — MetaCompiler와 같은 규칙,
        // MetaCompiler를 거치지 않는 런타임 struct 등록도 같은 불변식).
        if (!ValidBindingFieldFlags(field.flags)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 느슨한 참조는 weak 참조(배열이면 원소)의 것이다.
        if (HasFlag(field.flags, FieldFlags::LooseReference) &&
            (field.value.kind == ValueKind::Array ? field.element.kind : field.value.kind) !=
                ValueKind::WeakObjectReference) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 묶음 저장은 struct 원소의 가변 배열만 고를 수 있다. 원소 struct의 조건은 대상 레코드를
        // 아는 ResolveValueTypes가 본다.
        if (HasFlag(field.flags, FieldFlags::Packed) &&
            (!array || field.element.kind != ValueKind::Struct)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (field.id == Guid{} || (field.flags & ~KnownFieldFlags) != 0 ||
            (HasFlag(field.flags, FieldFlags::Required) &&
             (field.flags & DuplicateExcludedFlags) != 0) ||
            (HasFlag(field.flags, FieldFlags::Required) &&
             !ValueKindAcceptsRequired(target.kind)) ||
            (field.kind != FieldKind::Value && field.kind != FieldKind::ObjectReference &&
             !event) ||
            !SupportedFieldKind(field.value.kind, structMembers) || !arrayShape || !keyShape ||
            !StringView(field.name.Data(), field.name.Size()).ValidateUtf8() ||
            !StringView(field.displayName.Data(), field.displayName.Size()).ValidateUtf8() ||
            (field.toolName.Size() != 0 && !IsAsciiIdentifier(field.toolName))) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // FieldKind::ObjectReference(강한 GC 간선) ⇔ 대상 형식이 ObjectReference(단일 참조,
        // ObjectRefArray, ObjectRef 원소 정적 배열 또는 ObjectRefMap). 대상 type은 성질 표의 대상
        // 타입 종류(참조·소프트 참조의 기대 대상, Enum·Struct의 대상 ID)에만 쓰고, 대상 ID 필수
        // 종류(Enum·Struct)는 ID가 있어야 한다.
        if (field.value.kind != ValueKind::Opaque) {
            ++typedFields;
            const bool reference = target.kind == ValueKind::ObjectReference;
            if (field.name.Size() == 0 || (field.kind == FieldKind::ObjectReference) != reference ||
                (!ValueKindHasTargetType(target.kind) && target.type != TypeId{}) ||
                (ValueKindRequiresTargetId(target.kind) && target.type == TypeId{})) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        } else if (field.value.type != TypeId{}) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize previous = 0; previous < index; ++previous) {
            if (field.id == fields[previous].id) {
                return Result<void>::Failure(ErrorCode::AlreadyExists);
            }

            // 실효 도구 이름(상속 필드 포함)은 대소문자 무시로 유일하다. 이름 없는 Opaque 필드는
            // 제외한다.
            const Span<const char> name = EffectiveToolName(field);
            if (name.Size() != 0 &&
                EqualsIgnoringAsciiCase(name, EffectiveToolName(fields[previous]))) {
                return Result<void>::Failure(ErrorCode::AlreadyExists);
            }
        }
    }

    return Result<void>::Success();
}

bool CarriesValueNativeType(const FieldSchema& field) noexcept {
    const ValueKind kind = FieldTargetType(field).kind;
    return kind == ValueKind::Enum || kind == ValueKind::Struct;
}

bool CarriesKeyNativeType(const FieldSchema& field) noexcept {
    return field.value.kind == ValueKind::Map && FieldKeyType(field).kind == ValueKind::Enum;
}

bool ContainsInheritedFields(Span<const FieldSchema> base,
                             Span<const FieldSchema> derived) noexcept {
    for (const FieldSchema& inherited : base) {
        bool matched = false;
        for (const FieldSchema& field : derived) {
            if (field.id == inherited.id && field.kind == inherited.kind &&
                field.value.kind == inherited.value.kind &&
                field.value.type == inherited.value.type &&
                field.element.kind == inherited.element.kind &&
                field.element.type == inherited.element.type &&
                field.key.kind == inherited.key.kind && field.key.type == inherited.key.type &&
                field.maxElements == inherited.maxElements && field.flags == inherited.flags &&
                SameBytes(EffectiveToolName(field), EffectiveToolName(inherited)) &&
                detail::SameFieldEditorMeta(field.editor, inherited.editor) &&
                detail::SameFieldNetMeta(field.net, inherited.net) &&
                detail::SameEventParameters(field, inherited)) {
                matched = true;
                break;
            }
        }

        if (!matched) {
            return false;
        }
    }

    return true;
}

} // namespace detail

Result<TypeRegistrationToken> TypeRegistry::Register(const TypeSchema& schema,
                                                     RuntimeTypeOps ops) noexcept {
    return RegisterClass(schema, Move(ops), nullptr);
}

Result<TypeRegistrationToken> TypeRegistry::RegisterRevision(TypeRegistrationToken current,
                                                             const TypeSchema& schema,
                                                             RuntimeTypeOps ops) noexcept {
    if (platform::CurrentThreadId() != ownerThread_) {
        return Result<TypeRegistrationToken>::Failure(ErrorCode::WrongThread);
    }

    if (current.type != schema.id) {
        return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
    }

    auto registered = RegisterClass(schema, Move(ops), &current);
    if (registered) {
        // 옛 revision이 이미 쓰이지 않으면 바로 해제한다(TR-D4).
        static_cast<void>(CollectRetired());
    }

    return registered;
}

Result<TypeRegistrationToken> TypeRegistry::RegisterRevision(TypeRegistrationToken current,
                                                             const TypeSchema& schema,
                                                             RuntimeStructOps ops) noexcept {
    if (platform::CurrentThreadId() != ownerThread_) {
        return Result<TypeRegistrationToken>::Failure(ErrorCode::WrongThread);
    }

    if (current.type != schema.id) {
        return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
    }

    auto registered = RegisterStructRecord(schema, Move(ops), &current);
    if (registered) {
        static_cast<void>(CollectRetired());
    }

    return registered;
}

Result<TypeRegistrationToken> TypeRegistry::RegisterRevision(TypeRegistrationToken current,
                                                             const EnumSchema& schema,
                                                             RuntimeEnumOps ops) noexcept {
    if (platform::CurrentThreadId() != ownerThread_) {
        return Result<TypeRegistrationToken>::Failure(ErrorCode::WrongThread);
    }

    if (current.type != schema.id) {
        return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
    }

    auto registered = RegisterEnumRecord(schema, Move(ops), &current);
    if (registered) {
        static_cast<void>(CollectRetired());
    }

    return registered;
}

Result<TypeRegistry::Record*>
TypeRegistry::FindReplacedLocked(const TypeRegistrationToken& replacing,
                                 TypeKind kind) const noexcept {
    Record* replaced = FindLocked(replacing.type);
    if (replacing.registry != domain_ || replaced == nullptr ||
        replaced->generation != replacing.generation) {
        return Result<Record*>::Failure(ErrorCode::StaleHandle);
    }

    if (replaced->kind != kind) {
        return Result<Record*>::Failure(ErrorCode::Unsupported);
    }

    return Result<Record*>::Success(replaced);
}

void TypeRegistry::RetireLocked(Record* replaced, Record* record) noexcept {
    // 옛 revision을 색인에서 떼고(같은 잠금 안에서 새 레코드를 넣는다 — ID·도구 이름·native 키가
    // 비거나 둘이 되는 순간이 없다) retired로 둔다. 레코드 목록에는 남는다(TR-D1·TR-D4).
    if (!byId_.Erase(replaced->schema.id)) {
        platform::Fatal("TypeRegistry id index lost a record");
    }

    idErased_ = true;
    const Span<const char> oldName = replaced->schema.toolName;
    if (oldName.Size() != 0) {
        if (!byToolName_.Erase(StringView(oldName.Data(), oldName.Size()))) {
            platform::Fatal("TypeRegistry tool name index lost a record");
        }

        toolNameErased_ = true;
    }

    if (replaced->kind != TypeKind::Class) {
        if (!byNative_.Erase(NativeIndexKey{replaced->ops.nativeType, replaced->kind})) {
            platform::Fatal("TypeRegistry native index lost a record");
        }

        nativeErased_ = true;
    }

    replaced->retired = true;
    record->revision = replaced->revision + 1;
}

Result<TypeRegistrationToken>
TypeRegistry::RegisterClass(const TypeSchema& schema, RuntimeTypeOps ops,
                            const TypeRegistrationToken* replacing) noexcept {
    if (platform::CurrentThreadId() != ownerThread_) {
        return Result<TypeRegistrationToken>::Failure(ErrorCode::WrongThread);
    }

    if (schema.id == Guid{} || schema.version == 0 || schema.fields.Size() > 4096 ||
        ops.fields.Size() > schema.fields.Size() || schema.baseType == schema.id ||
        (schema.flags & ~KnownClassFlags) != 0 ||
        (HasFlag(schema.flags, TypeFlags::Abstract) != (ops.construct == nullptr)) ||
        !ops.destroy || !ops.trace || !ops.nativeType || ops.size < sizeof(Object) ||
        ops.alignment < alignof(Object) || (ops.alignment & (ops.alignment - 1)) != 0 ||
        !StringView(schema.name.Data(), schema.name.Size()).ValidateUtf8() ||
        (schema.toolName.Size() != 0 && !IsTypeToolName(schema.toolName))) {
        return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
    }

    // 런타임 참조 칸(Docs/Design/ExternalFieldStorage.ko.md XF-D33)은 강한 간선이라 잎 타입이 가질
    // 수 없다.
    if (ops.referenceSlotCount > MaxReferenceSlots) {
        return Result<TypeRegistrationToken>::Failure(ErrorCode::CapacityExceeded);
    }

    if (ops.referenceSlotCount != 0 && !ops.hasStrongReferences) {
        return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
    }

    // native 편집 데이터 hook은 짝이다(Docs/Design/ChangeNotification.ko.md CN-D30 — 쓰는 형식과
    // 읽는 형식이 한 클래스의 것이어야 한다).
    if ((ops.editHooks.writeNativeEditData == nullptr) !=
        (ops.editHooks.readNativeEditData == nullptr)) {
        return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
    }

    usize typedFields = 0;
    if (auto validated = ValidateFieldList(schema.fields, false, typedFields); !validated) {
        return Result<TypeRegistrationToken>::Failure(validated.Error());
    }

    // 이벤트 필드는 typed 필드가 아니고 RuntimeFieldOps도 없다(RuntimeEventOps — ED15).
    usize eventFields = 0;
    for (const FieldSchema& field : schema.fields) {
        eventFields += IsEventField(field) ? 1 : 0;
    }

    const bool savableLayout = ops.completeFieldLayout || ops.ancestorFieldLayout;
    if (typedFields != ops.fields.Size() ||
        (savableLayout && typedFields + eventFields != schema.fields.Size())) {
        return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
    }

    auto eventsChecked = detail::ValidateEventList(schema, ops);
    if (!eventsChecked) {
        return Result<TypeRegistrationToken>::Failure(eventsChecked.Error());
    }

    detail::EventBlockLayout eventBlock = eventsChecked.Value();
    // 편집 메타데이터 블록(Docs/Design/EditorMetadata 1.1절 — 필드·타입)이다.
    auto fieldEditorChecked = detail::ValidateFieldEditorMetas(schema.fields);
    if (!fieldEditorChecked) {
        return Result<TypeRegistrationToken>::Failure(fieldEditorChecked.Error());
    }

    detail::EditorMetaBlockLayout fieldEditorBlock = fieldEditorChecked.Value();
    auto typeEditorChecked = detail::ValidateTypeEditorMeta(
        schema.editor, schema.name, schema.flags, false, schema.fields, schema.functions);
    if (!typeEditorChecked) {
        return Result<TypeRegistrationToken>::Failure(typeEditorChecked.Error());
    }

    detail::EditorMetaBlockLayout typeEditorBlock = typeEditorChecked.Value();
    // 복제 지정자 블록(Docs/Design/GameNetworking 6.16절)이다.
    auto netChecked =
        detail::ValidateFieldNetMetas(schema.fields, detail::NetMetaPlace::ClassField);
    if (!netChecked) {
        return Result<TypeRegistrationToken>::Failure(netChecked.Error());
    }

    detail::NetMetaBlockLayout netBlock = netChecked.Value();

    if (auto listed = ValidateEditorOnlyFieldIds(schema.fields, schema.editorOnlyFieldIds);
        !listed) {
        return Result<TypeRegistrationToken>::Failure(listed.Error());
    }

    // 리플렉션 함수 서술(Docs/Design/FunctionReflection.ko.md FD10)이다. 기반 체인과의 겹침은 잠금
    // 안에서 본다.
    auto functionsChecked = detail::ValidateFunctionList(schema.functions, ops.functions);
    if (!functionsChecked) {
        return Result<TypeRegistrationToken>::Failure(functionsChecked.Error());
    }

    detail::FunctionBlockLayout functionBlock = functionsChecked.Value();

    // 선언 subobject 표(Docs/Design/Prefab 10.2절)다. base 표와의 대조는 잠금 안에서 본다.
    auto subobjectsChecked = detail::ValidateSubobjectList(schema, ops);
    if (!subobjectsChecked) {
        return Result<TypeRegistrationToken>::Failure(subobjectsChecked.Error());
    }

    detail::SubobjectBlockLayout subobjectBlock = subobjectsChecked.Value();

    // interface 구현 표(Docs/Design/InterfaceReflection.ko.md IR-D5)다. interface 레코드·base
    // 표와의 대조는 잠금 안에서 본다.
    auto interfacesChecked = detail::ValidateInterfaceList(schema, ops);
    if (!interfacesChecked) {
        return Result<TypeRegistrationToken>::Failure(interfacesChecked.Error());
    }

    detail::InterfaceBlockLayout interfaceBlock = interfacesChecked.Value();

    // 완전한 필드 배치(조상 배치 선언 포함)를 선언한 타입은 그래프에 저장할 수 있어야 하므로
    // Transient가 아닌 모든 필드에 codec(encode·decode)이 있어야 한다(Docs/Design/
    // ReflectionFoundations.ko.md 6.4절).
    if (savableLayout) {
        for (usize schemaIndex = 0; schemaIndex < schema.fields.Size(); ++schemaIndex) {
            const auto& schemaField = schema.fields[schemaIndex];
            if (HasFlag(schemaField.flags, FieldFlags::Transient) || IsEventField(schemaField)) {
                continue;
            }

            bool coded = false;
            for (usize opsIndex = 0; opsIndex < ops.fields.Size(); ++opsIndex) {
                if (ops.fields[opsIndex].fieldId == schemaField.id) {
                    // 객체 밖 필드의 codec은 등록이 dispatcher로 채운다(XF-D4).
                    coded = ops.fields[opsIndex].encode != nullptr ||
                            ops.fields[opsIndex].external != nullptr;
                    break;
                }
            }

            if (!coded) {
                return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    bool hasExternalField = false;
    for (usize index = 0; index < ops.fields.Size(); ++index) {
        const auto& field = ops.fields[index];
        const FieldSchema* matched = nullptr;
        for (usize schemaIndex = 0; schemaIndex < schema.fields.Size(); ++schemaIndex) {
            const auto& schemaField = schema.fields[schemaIndex];
            if (schemaField.id == field.fieldId && schemaField.value.kind != ValueKind::Opaque &&
                CarriesValueNativeType(schemaField) == (field.valueNativeType != nullptr) &&
                CarriesKeyNativeType(schemaField) == (field.keyNativeType != nullptr)) {
                matched = &schemaField;
                break;
            }
        }

        if (matched && !detail::ValidateNetFieldOps(*matched, field)) {
            return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
        }

        // 런타임 참조 칸 필드(XF-D35)는 ObjectReference 단일 값이고 칸 번호가 칸 수 안이며 칸마다
        // 필드 하나다. 객체 밖 필드가 될 수 없고 객체 안 접근 칸(storage·getter·setter·path)이
        // 없다. Notify는 받지 않는다(통지는 storage 주소로 필드를 찾는데 칸 필드에는 없다 — 조용히
        // 빠지는 통지 대신 거부).
        if (field.referenceSlot != NoReferenceSlot) {
            if (!matched || field.external != nullptr ||
                field.referenceSlot >= ops.referenceSlotCount ||
                matched->value.kind != ValueKind::ObjectReference ||
                !HasFlag(matched->flags, FieldFlags::ReadOnly) ||
                HasFlag(matched->flags, FieldFlags::Notify) || field.storage != nullptr ||
                field.getter != nullptr || field.setter != nullptr || field.path != nullptr) {
                return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
            }

            for (usize previous = 0; previous < index; ++previous) {
                if (ops.fields[previous].referenceSlot == field.referenceSlot) {
                    return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
                }
            }
        }

        // 객체 밖 필드(Docs/Design/ExternalFieldStorage.ko.md XF-D4·XF-D5)는 객체 안 접근 칸이 모두
        // 비고 host 연산이 갖춰져야 한다. 아래 객체 안 규칙(접근 칸·저장소·setter)은 보지 않는다.
        if (field.external != nullptr) {
            if (!matched || !detail::IsValidExternalField(*matched, field)) {
                return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
            }

            hasExternalField = true;
            for (usize previous = 0; previous < index; ++previous) {
                if (field.fieldId == ops.fields[previous].fieldId) {
                    return Result<TypeRegistrationToken>::Failure(ErrorCode::AlreadyExists);
                }
            }

            continue;
        }

        // struct·배열 필드에는 read·write·writeStaged·readStaged가 없어야 하고(FieldValue로 통째
        // 읽고 쓰지 않는다 — 멤버·원소 단위는 B6 경로 접근) 그 밖의 필드는 read·write·writeStaged가
        // 다 있어야 한다(readStaged는 선택 — Required 실효 값 검사용).
        const bool aggregateField = matched && IsAggregateField(*matched);
        const bool accessors = aggregateField ? (!field.read && !field.write &&
                                                 !field.writeStaged && !field.readStaged)
                                              : (field.read && field.write && field.writeStaged);
        // struct·배열 필드는 Transient가 아니면 codec이 있어야 한다(그 밖은 completeFieldLayout
        // 규칙). 경로 접근 thunk(path)는 모든 필드가 가질 수 있다 — 게시된 객체의 최상위 단일 값
        // 읽기·쓰기는 그래도 read·write 한 경로이고, 단일 값의 thunk는 staged 객체·Detach·Attach가
        // 쓴다(리플렉션 B9i3c0).
        if (!matched || !accessors || (field.encode == nullptr) != (field.decode == nullptr) ||
            (aggregateField && !field.encode && !HasFlag(matched->flags, FieldFlags::Transient))) {
            return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
        }

        // 참조·컨테이너를 담을 수 있는 Notify 필드는 멤버 저장소 thunk가 있어야 한다(Registry 참조
        // API가 받은 멤버 주소로 통지할 필드를 찾는다 — Docs/Design/ChangeNotification.ko.md
        // CN-D10).
        if (NotifyNeedsStorage(*matched) && !field.storage) {
            return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
        }

        // setter·getter는 사본을 만들 수 있는 값 필드에만 둔다(CN-D14·CN-D25 — 강한 참조와 그
        // 원소는 Registry API로 제자리에 쓴다, 참조 struct 대상은 값 타입 해석 뒤에 본다). 상자
        // 경유가 path thunk로 분리·연산하므로 path가 있어야 한다.
        if ((field.setter || field.getter) &&
            (!field.path || matched->value.kind == ValueKind::ObjectReference ||
             matched->element.kind == ValueKind::ObjectReference)) {
            return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize previous = 0; previous < index; ++previous) {
            if (field.fieldId == ops.fields[previous].fieldId) {
                return Result<TypeRegistrationToken>::Failure(ErrorCode::AlreadyExists);
            }
        }
    }

    // 객체 밖 필드가 있는 구체 클래스는 instance 수명 hook이 둘 다 있어야 한다(XF-D6 — 사슬의 객체
    // 밖 필드는 한 host instance라 가장 파생된 레코드의 hook만 부른다). 기반 사슬까지 본 판정은
    // 기반을 찾은 뒤 잠금 안에서 한다.
    // hook은 attach·release가 함께다(host instance 수명 — 객체 밖 필드가 없는 스크립트 클래스도
    // VM instance가 붙으므로 둘 수 있다). context만 둔 표는 거부한다.
    const RuntimeExternalInstanceOps& instance = ops.externalInstance;
    const bool instanceHooks = instance.attach != nullptr && instance.release != nullptr;
    const bool partialHooks = (instance.attach == nullptr) != (instance.release == nullptr) ||
                              (instance.attach == nullptr && instance.context != nullptr);
    if (partialHooks || (hasExternalField && ops.construct != nullptr && !instanceHooks)) {
        return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
    }

    // 수명 통로(ScriptRuntime 11장 14절 EI3b1a): 비트는 통로 함수·instance hook과 함께이고, 범위 밖
    // 비트와 비트 없는 통로 함수는 거부한다.
    const bool lifecycleBits = instance.lifecycleHooks != 0;
    if ((instance.lifecycleHooks & ~ExternalLifecycleAllHooks) != 0 ||
        lifecycleBits != (instance.lifecycle != nullptr) || (lifecycleBits && !instanceHooks)) {
        return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
    }

    // 스크립트 재정의 dispatch(Docs/Design/ScriptRuntime/40-EI10-Plan.ko.md a-D6):
    // overrides·invoke는 함께이고 instance hook이 있어야 한다.
    if ((instance.overrides == nullptr) != (instance.invoke == nullptr) ||
        (instance.invoke != nullptr && !instanceHooks) ||
        (instance.pressButton != nullptr && !instanceHooks)) {
        return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
    }

    // 대리 연산(a-D6): construct·destroy는 함께이고, 대리가 없으면 baseCalls도 없다. 항목은
    // ID·호출이 있고 ID가 겹치지 않는다(사슬 대조는 잠금 안에서 한다).
    const RuntimeScriptProxyOps& proxy = ops.scriptProxy;
    if ((proxy.construct == nullptr) != (proxy.destroy == nullptr) ||
        (proxy.construct == nullptr && !proxy.baseCalls.IsEmpty()) ||
        proxy.baseCalls.Size() > MaxTypeFunctions) {
        return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < proxy.baseCalls.Size(); ++index) {
        const RuntimeScriptBaseCall& call = proxy.baseCalls[index];
        if (call.functionId == Guid{} || call.invoke == nullptr) {
            return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize previous = 0; previous < index; ++previous) {
            if (proxy.baseCalls[previous].functionId == call.functionId) {
                return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    // Tick 기본값(EI3b1d): 비트는 Tick 계열 hook과 함께이고 Phase는 Tick hook과 함께다. 값은 범위
    // 안이고 비트 없는 칸은 0이다.
    const ExternalTickDefaults& tick = instance.tickDefaults;
    const uint32 tickHooks = ExternalLifecycleHookBit(ExternalLifecycleHook::Tick) |
                             ExternalLifecycleHookBit(ExternalLifecycleHook::FixedTick) |
                             ExternalLifecycleHookBit(ExternalLifecycleHook::LateTick);
    const bool phaseSet = (tick.set & ExternalTickPhaseSet) != 0;
    const bool intervalSet = (tick.set & ExternalTickIntervalSet) != 0;
    const bool prioritySet = (tick.set & ExternalTickPrioritySet) != 0;
    const bool intervalValid =
        tick.intervalSeconds >= 0.0 && tick.intervalSeconds <= NumericLimits<double>::Max();
    if ((tick.set & ~ExternalTickAllSet) != 0 ||
        (tick.set != 0 && (instance.lifecycleHooks & tickHooks) == 0) ||
        (phaseSet &&
         (instance.lifecycleHooks & ExternalLifecycleHookBit(ExternalLifecycleHook::Tick)) == 0) ||
        static_cast<uint8>(tick.phase) >= static_cast<uint8>(ExternalTickPhase::Count) ||
        (!phaseSet && tick.phase != ExternalTickPhase::PrePhysics) ||
        (intervalSet ? !intervalValid : tick.intervalSeconds != 0.0) ||
        (!prioritySet && tick.priority != 0)) {
        return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
    }

    // descriptor와 함수표 자체도 한 블록에 복사한다. 입력 배열/scratch 수명을 빌리지 않는다.
    constexpr usize fieldOffset =
        (sizeof(Record) + alignof(FieldSchema) - 1) & ~(alignof(FieldSchema) - 1);
    const usize fieldEnd = fieldOffset + schema.fields.Size() * sizeof(FieldSchema);
    const usize opsOffset =
        (fieldEnd + alignof(RuntimeFieldOps) - 1) & ~(alignof(RuntimeFieldOps) - 1);
    const usize opsEnd = opsOffset + ops.fields.Size() * sizeof(RuntimeFieldOps);
    const usize typesOffset = (opsEnd + alignof(Record*) - 1) & ~(alignof(Record*) - 1);
    // 값 대상과 키 대상(리플렉션 B9f2) 레코드 포인터를 이어 둔다.
    const usize typesEnd = typesOffset + 2 * schema.fields.Size() * sizeof(Record*);
    // 필드 ID 정렬 색인과 스키마 위치 → 함수표 위치 색인(경로 접근의 FieldIndex·FieldOps).
    const usize orderOffset = (typesEnd + alignof(uint32) - 1) & ~(alignof(uint32) - 1);
    const usize opsIndexOffset = orderOffset + schema.fields.Size() * sizeof(uint32);
    // 리플렉션 함수 배열(서술·매개변수·연산 — FD10)을 색인 뒤에 둔다.
    const usize functionsEnd =
        functionBlock.Place(opsIndexOffset + schema.fields.Size() * sizeof(uint32));
    // 이벤트 필드 인자·연산(ED15)을 함수 배열 뒤에 둔다.
    const usize eventsEnd = eventBlock.Place(functionsEnd);
    // 선언 subobject 표·연산(Prefab 10.2절)을 이벤트 배열 뒤에 둔다.
    const usize subobjectsEnd = subobjectBlock.Place(eventsEnd);
    // interface 구현 표·slot·interface 레코드 포인터(IR-D4)를 subobject 배열 뒤에 둔다.
    const usize interfacesEnd = interfaceBlock.Place(subobjectsEnd);
    // 편집 메타데이터 블록(필드·타입)을 interface 배열 뒤에 둔다.
    const usize fieldEditorsEnd = fieldEditorBlock.Place(interfacesEnd);
    const usize typeEditorEnd = typeEditorBlock.Place(fieldEditorsEnd);
    // 복제 지정자 블록을 편집 메타데이터 뒤에 둔다.
    const usize netEnd = netBlock.Place(typeEditorEnd);
    // 대리 기반 호출 표(40-EI10-Plan a-D6 — 등록이 깊게 복사한다)를 복제 블록 뒤에 둔다.
    const usize baseCallsOffset =
        (netEnd + alignof(RuntimeScriptBaseCall) - 1) & ~(alignof(RuntimeScriptBaseCall) - 1);
    const usize baseCallsEnd =
        baseCallsOffset + ops.scriptProxy.baseCalls.Size() * sizeof(RuntimeScriptBaseCall);
    // EditorOnly 필드 ID 목록(Guid 정렬)을 문자열보다 먼저 둔다.
    const usize idsOffset = (baseCallsEnd + alignof(Guid) - 1) & ~(alignof(Guid) - 1);
    usize bytes = idsOffset + schema.editorOnlyFieldIds.Size() * sizeof(Guid);
    if (!AddBytes(bytes, schema.name.Size()) || !AddBytes(bytes, schema.toolName.Size()) ||
        !AddBytes(bytes, functionBlock.textBytes) || !AddBytes(bytes, eventBlock.textBytes) ||
        !AddBytes(bytes, fieldEditorBlock.textBytes) ||
        !AddBytes(bytes, typeEditorBlock.textBytes) || !AddBytes(bytes, netBlock.textBytes)) {
        return Result<TypeRegistrationToken>::Failure(ErrorCode::Overflow);
    }

    for (usize fieldIndex = 0; fieldIndex < schema.fields.Size(); ++fieldIndex) {
        const auto& field = schema.fields[fieldIndex];
        if (!AddBytes(bytes, field.name.Size()) || !AddBytes(bytes, field.attributes.Size()) ||
            !AddBytes(bytes, field.displayName.Size()) || !AddBytes(bytes, field.toolName.Size())) {
            return Result<TypeRegistrationToken>::Failure(ErrorCode::Overflow);
        }
    }

    Record* base = nullptr;
    // 새 revision이 대신할 현재 레코드다(TR-D2 — 등록이 끝나면 retired가 된다).
    Record* replaced = nullptr;
    uint32 notifyCount = 0;
    usize rpcCount = 0;
    {
        platform::LockGuard lock(gate_);
        if (closed_ || mutating_ || nextGeneration_ == 0) {
            return Result<TypeRegistrationToken>::Failure(closed_     ? ErrorCode::ShuttingDown
                                                          : mutating_ ? ErrorCode::Busy
                                                                      : ErrorCode::Overflow);
        }

        // 타입 도구 이름은 클래스·struct 사이에서 대소문자 무시로 유일하다. revision 등록은 같은
        // ID의 현재 레코드를 대신하므로 그 레코드 자신과의 겹침은 보지 않는다(TR-D2).
        if (replacing != nullptr) {
            auto found = FindReplacedLocked(*replacing, TypeKind::Class);
            if (!found) {
                return Result<TypeRegistrationToken>::Failure(found.Error());
            }

            replaced = found.Value();
        }

        const Record* sameName = FindToolNameLocked(schema.toolName);
        if ((replacing == nullptr && FindLocked(schema.id) != nullptr) ||
            (sameName != nullptr && sameName != replaced)) {
            return Result<TypeRegistrationToken>::Failure(ErrorCode::AlreadyExists);
        }

        if (schema.baseType != TypeId{}) {
            base = FindVisibleLocked(schema.baseType);
            // base는 클래스여야 한다(Acquire의 종류 규칙과 같다).
            if (base != nullptr && base->kind != TypeKind::Class) {
                return Result<TypeRegistrationToken>::Failure(ErrorCode::TypeMismatch);
            }
        }

        // Enum·Struct 필드가 가리키는 레코드는 먼저 등록되어 있어야 하고, 정적 thunk의 C++ 타입과
        // 같은 native 타입이어야 한다. WorldOnly가 아닌 클래스는 WorldOnly 소유자를 요구하는
        // struct를 필드로 둘 수 없다.
        if (auto resolved =
                ResolveValueTypes(schema.fields, &ClassThunkType, &ops.fields,
                                  HasFlag(schema.flags, TypeFlags::WorldOnly), nullptr, nullptr);
            !resolved) {
            return Result<TypeRegistrationToken>::Failure(resolved.Error());
        }

        // setter·getter 필드와 객체 밖 필드의 struct 대상(필드·원소·Optional 내부)은 강한 참조를
        // 담지 않는다(CN-D14·CN-D25 — 상자 사본을 만들 수 없다, ExternalFieldStorage XF-D5 —
        // 스크립트 상태는 GC root가 아니다).
        for (const RuntimeFieldOps& field : ops.fields) {
            if (!field.setter && !field.getter && !field.external) {
                continue;
            }

            for (const FieldSchema& schemaField : schema.fields) {
                if (schemaField.id != field.fieldId) {
                    continue;
                }

                const TypeId target =
                    schemaField.value.kind == ValueKind::Struct
                        ? schemaField.value.type
                        : (schemaField.element.kind == ValueKind::Struct ? schemaField.element.type
                                                                         : TypeId{});
                const Record* record = target == TypeId{} ? nullptr : FindVisibleLocked(target);
                if (record && record->containsStrongReference) {
                    return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
                }
            }
        }

        // 사슬(이 함수표 + 기반 레코드들)에 객체 밖 필드가 있으면 구체 클래스는 hook이 둘 다 있어야
        // 한다(XF-D6 — 기반의 객체 밖 필드도 같은 host instance다).
        bool chainExternal = hasExternalField;
        for (const Record* ancestor = base; ancestor != nullptr && !chainExternal;
             ancestor = ancestor->base) {
            for (const RuntimeFieldOps& inherited : ancestor->ops.fields) {
                chainExternal = chainExternal || inherited.external != nullptr;
            }
        }

        if (chainExternal && ops.construct != nullptr && !instanceHooks) {
            return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
        }

        if (schema.baseType != TypeId{}) {
            if (!base) {
                return Result<TypeRegistrationToken>::Failure(ErrorCode::NotFound);
            }

            const bool dependentsFull = base->dependents == NumericLimits<uint32>::Max();
            if (ops.nativeBaseType != base->ops.nativeType || dependentsFull) {
                return Result<TypeRegistrationToken>::Failure(
                    dependentsFull ? ErrorCode::Overflow : ErrorCode::TypeMismatch);
            }

            // nativeBaseType은 Resolve<기반>의 포인터 변환 근거다. C++ 상속 자체는 등록 코드의
            // static_assert(IsBaseOfV)가 보증하고, 여기서는 명백히 잘못된 수동 함수표(기반보다
            // 작거나 정렬이 약한 파생)를 거부한다.
            if (ops.size < base->ops.size || ops.alignment < base->ops.alignment) {
                return Result<TypeRegistrationToken>::Failure(ErrorCode::TypeMismatch);
            }

            // 런타임 참조 칸이 있는 기반의 파생은 native 배치를 바꾸지 않고 기반 칸을 이어 받는다
            // (XF-D33 — 칸 k의 위치가 사슬 안에서 하나다).
            if (base->ops.referenceSlotCount != 0 &&
                (ops.size != base->ops.size || ops.alignment != base->ops.alignment ||
                 ops.referenceSlotCount < base->ops.referenceSlotCount)) {
                return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
            }

            // 앞 칸은 기반과 같은 뜻이다(XF-D33): 기반의 칸 필드는 파생 함수표에 같은 칸 번호로
            // 있고, 파생이 새로 둔 칸 필드는 기반 칸 수 뒤다.
            for (const RuntimeFieldOps& inherited : base->ops.fields) {
                if (inherited.referenceSlot == NoReferenceSlot) {
                    continue;
                }

                bool kept = false;
                for (const RuntimeFieldOps& field : ops.fields) {
                    kept = kept || (field.fieldId == inherited.fieldId &&
                                    field.referenceSlot == inherited.referenceSlot);
                }

                if (!kept) {
                    return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
                }
            }

            for (const RuntimeFieldOps& field : ops.fields) {
                if (field.referenceSlot == NoReferenceSlot ||
                    field.referenceSlot >= base->ops.referenceSlotCount) {
                    continue;
                }

                bool inheritedSlot = false;
                for (const RuntimeFieldOps& inherited : base->ops.fields) {
                    inheritedSlot = inheritedSlot || inherited.fieldId == field.fieldId;
                }

                if (!inheritedSlot) {
                    return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
                }
            }

            // WorldOnly·Transient·Deprecated(리플렉션 B9h2)·EditorOnly(에셋 A4e2a)는 상속되는
            // 플래그다 — 수동 등록이 파생에서 빠뜨려도 받아들이지 않는다. Within은 파생이
            // 이어받는다 (base에 Within이 있으면 파생도 0이 아니어야 한다 — 파생 관계 판정은
            // MetaCompiler RMC2208).
            if ((base->schema.flags & InheritedTypeFlags & ~schema.flags) != 0 ||
                (base->schema.withinType != TypeId{} && schema.withinType == TypeId{})) {
                return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
            }

            // 파생이 Within을 다시 정하면 base Within의 파생이어야 한다(좁히기만 — MetaCompiler
            // RMC2208과 같은 규칙). 자기 자신이면 base 사슬로, 등록된 다른 클래스면 그 레코드
            // 사슬로 본다. 아직 등록되지 않은 Within 클래스(모듈 등록 순서)는 여기서 판정하지
            // 않는다.
            if (base->schema.withinType != TypeId{} &&
                schema.withinType != base->schema.withinType) {
                const auto derives = [&](const Record* record) noexcept {
                    for (; record; record = record->base) {
                        if (record->schema.id == base->schema.withinType) {
                            return true;
                        }
                    }

                    return false;
                };
                const Record* within =
                    schema.withinType == schema.id ? base : FindVisibleLocked(schema.withinType);
                if (within && !derives(within)) {
                    return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
                }
            }

            // 리플렉션 함수의 ID·실효 이름은 기반 체인의 함수와 겹치지 않는다(FD2·FD10 — 상속
            // 조회가 이름으로 기반 체인을 걷는다).
            for (const Record* inherited = base; inherited; inherited = inherited->base) {
                if (detail::FunctionsConflictWithBase(schema.functions,
                                                      inherited->schema.functions)) {
                    return Result<TypeRegistrationToken>::Failure(ErrorCode::AlreadyExists);
                }
            }

            // 파생 스키마는 base field를 동일한 안정 ID/표현으로 포함한다. 그래서 기반 타입의 필드
            // 함수(Resolve<기반> 경유)를 파생 객체에 써도 같은 필드를 가리킨다.
            if (!ContainsInheritedFields(base->schema.fields, schema.fields)) {
                return Result<TypeRegistrationToken>::Failure(ErrorCode::TypeMismatch);
            }

            // 상속 필드의 저장 모드(객체 안·밖)도 같다 — 기반의 객체 안 필드 thunk는 파생 객체
            // 메모리를, 객체 밖 필드는 host 저장소를 본다(ExternalFieldStorage XF-D1).
            for (const RuntimeFieldOps& inherited : base->ops.fields) {
                for (const RuntimeFieldOps& field : ops.fields) {
                    if (field.fieldId != inherited.fieldId) {
                        continue;
                    }

                    // 객체 밖 필드는 host 상자 형식도 같다(같은 값 ops — 다른 형식의 상자를 같은
                    // 필드로 주고받지 않는다).
                    const bool external = field.external != nullptr;
                    if (external != (inherited.external != nullptr) ||
                        (external && field.external->slot->value->nativeType !=
                                         inherited.external->slot->value->nativeType)) {
                        return Result<TypeRegistrationToken>::Failure(ErrorCode::TypeMismatch);
                    }
                }
            }

            // 파생 스키마는 base의 선언 subobject 표를 앞부분으로 싣고 소유 구조 지정자를
            // 이어받는다 (Prefab 10.2절 — 펼친 표). 상속 항목의 형은 base 항목 형의 엄격한
            // 파생으로만 바뀐다 (16.40절 — 교체 형이 아직 등록되지 않았으면 NotFound, 파생이 아니면
            // TypeMismatch).
            if (!detail::InheritsSubobjectShape(base->schema, schema)) {
                return Result<TypeRegistrationToken>::Failure(ErrorCode::TypeMismatch);
            }

            for (usize index = 0; index < base->schema.subobjects.Size(); ++index) {
                const TypeId inherited = base->schema.subobjects[index].type;
                const TypeId replacement = schema.subobjects[index].type;
                if (replacement == inherited) {
                    continue;
                }

                const Record* replaced = FindLocked(replacement);
                if (replaced == nullptr) {
                    return Result<TypeRegistrationToken>::Failure(ErrorCode::NotFound);
                }

                bool derives = false;
                for (const Record* chain = replaced->base; chain != nullptr && !derives;
                     chain = chain->base) {
                    derives = chain->schema.id == inherited;
                }

                if (!derives) {
                    return Result<TypeRegistrationToken>::Failure(ErrorCode::TypeMismatch);
                }
            }

            // interface 구현 표도 base 표를 앞부분으로 그대로 싣는다(IR-D4 — Object와 interface
            // 하위 객체가 모두 base 하위 객체 안이라 offset도 같다).
            if (!detail::InheritsInterfaces(base->schema, schema)) {
                return Result<TypeRegistrationToken>::Failure(ErrorCode::TypeMismatch);
            }
        } else if (ops.nativeBaseType != nullptr) {
            return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
        }

        // 대리 기반 호출 표는 사슬의 본문 있는 ScriptOverridable 함수와 하나씩 맞는다(40-EI10-Plan
        // a-D6 — 빠지면 InvokeBase가 조용히 Unsupported가 된다). 키는 함수 ID이고, 함수를 선언한
        // 레코드가 구현한 interface의 같은 C++ 이름 함수를 재정의하면(IR-D14 — 메타 RMC3311이 같은
        // C++ 이름을 보장한다) 그 interface 함수 ID다. 등록하는 타입이 더한 interface(EI10e의
        // Sparks 구현)는 선언 레코드의 것이 아니므로 키를 바꾸지 않는다.
        if (ops.scriptProxy.construct != nullptr) {
            usize required = 0;
            bool matched = true;
            const auto check = [&](const FunctionSchema& function,
                                   Span<const InterfaceImplSchema> declaring) noexcept {
                const uint32 flags = function.flags;
                if ((flags & static_cast<uint32>(FunctionFlags::ScriptOverridable)) == 0 ||
                    (flags & static_cast<uint32>(FunctionFlags::ScriptAbstract)) != 0) {
                    return;
                }

                Guid key = function.id;
                const StringView name(function.name.Data(), function.name.Size());
                for (const InterfaceImplSchema& implemented : declaring) {
                    const Record* interfaceRecord = FindLocked(implemented.interfaceType);
                    for (usize slot = 0; interfaceRecord != nullptr &&
                                         slot < interfaceRecord->schema.functions.Size();
                         ++slot) {
                        const FunctionSchema& candidate = interfaceRecord->schema.functions[slot];
                        if (StringView(candidate.name.Data(), candidate.name.Size()) == name) {
                            key = candidate.id;
                        }
                    }
                }

                // IR-D14 override는 interface 함수 ID와 자기 ID 두 항목이다(어느 handle로도 기반
                // 호출).
                required += key == function.id ? 1u : 2u;
                bool found = false;
                bool own = key == function.id;
                for (const RuntimeScriptBaseCall& call : ops.scriptProxy.baseCalls) {
                    found = found || call.functionId == key;
                    own = own || call.functionId == function.id;
                }

                matched = matched && found && own;
            };
            for (const FunctionSchema& function : schema.functions) {
                check(function, schema.interfaces);
            }

            for (const Record* chain = base; chain != nullptr; chain = chain->base) {
                for (const FunctionSchema& function : chain->schema.functions) {
                    check(function, chain->schema.interfaces);
                }
            }

            if (!matched || required != ops.scriptProxy.baseCalls.Size()) {
                return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
            }
        }

        // 자기 항목(base 표 뒤)의 형은 소유 필드의 T 그 자체다 — 형 교체는 상속 항목만
        // 한다(16.40절).
        if (!detail::OwnSubobjectTypesMatchFields(schema,
                                                  base ? base->schema.subobjects.Size() : 0)) {
            return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
        }

        // 선언 subobject 표의 타입은 먼저 등록된 클래스여야 한다(Prefab 10.6절 — 의존 계수로 잡아
        // subobject 기본값 레코드가 낡지 않게 한다, struct 필드 타입과 같은 규칙). 소유 목록
        // (ObjectRefArray<T>)이 그 subobject를 담으므로 표 타입은 목록 원소 타입 T의 파생이다(수동
        // 함수표·Sparks 소유 component — 생성 코드는 C++ 형식이 보장한다).
        TypeId listElement{};
        for (const FieldSchema& field : schema.fields) {
            if (schema.subobjectListField != Guid{} && field.id == schema.subobjectListField) {
                listElement = field.element.type;
            }
        }

        for (const SubobjectSchema& entry : schema.subobjects) {
            const Record* target = FindVisibleLocked(entry.type);
            if (target == nullptr) {
                return Result<TypeRegistrationToken>::Failure(ErrorCode::NotFound);
            }

            if (target->kind != TypeKind::Class ||
                target->dependents == NumericLimits<uint32>::Max()) {
                return Result<TypeRegistrationToken>::Failure(target->kind != TypeKind::Class
                                                                  ? ErrorCode::TypeMismatch
                                                                  : ErrorCode::Overflow);
            }

            bool listed = listElement == TypeId{};
            for (const Record* chain = target; chain != nullptr && !listed; chain = chain->base) {
                listed = chain->schema.id == listElement;
            }

            if (!listed) {
                return Result<TypeRegistrationToken>::Failure(ErrorCode::TypeMismatch);
            }
        }

        // 구현 표의 interface는 먼저 등록된 interface이고(모듈 의존 순서), slot 수가 그 interface
        // 사슬의 함수 수이며, 조상 interface 항목이 표에 있고, EditorOnly interface는 EditorOnly
        // 클래스만 구현한다(IR-D5).
        for (const InterfaceImplSchema& entry : schema.interfaces) {
            const Record* target = FindVisibleLocked(entry.interfaceType);
            if (target == nullptr) {
                return Result<TypeRegistrationToken>::Failure(ErrorCode::NotFound);
            }

            if (target->kind != TypeKind::Interface ||
                target->dependents == NumericLimits<uint32>::Max()) {
                return Result<TypeRegistrationToken>::Failure(target->kind != TypeKind::Interface
                                                                  ? ErrorCode::TypeMismatch
                                                                  : ErrorCode::Overflow);
            }

            usize functions = 0;
            for (const Record* chain = target; chain; chain = chain->base) {
                functions += chain->schema.functions.Size();
            }

            // C++ 구현 항목의 slot은 interface 사슬의 펼친 함수 목록(뿌리 interface부터 각자 선언
            // 순서) 그대로 interface 함수 자신의 ID다(IR-D3·IR-D4 개정 8 — 호출은 thunk의 가상
            // 호출이라 slot 내용을 쓰지 않는다).
            bool slotsMatch = entry.slots.Size() == functions;
            for (const Record* chain = target; chain && slotsMatch; chain = chain->base) {
                usize first = 0;
                for (const Record* ancestor = chain->base; ancestor; ancestor = ancestor->base) {
                    first += ancestor->schema.functions.Size();
                }

                for (usize index = 0; index < chain->schema.functions.Size() && slotsMatch;
                     ++index) {
                    slotsMatch = entry.slots[first + index] == chain->schema.functions[index].id;
                }
            }

            if (!slotsMatch) {
                return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
            }

            bool ancestorsListed = true;
            for (const Record* ancestor = target->base; ancestor && ancestorsListed;
                 ancestor = ancestor->base) {
                ancestorsListed = false;
                for (const InterfaceImplSchema& other : schema.interfaces) {
                    ancestorsListed = ancestorsListed || other.interfaceType == ancestor->schema.id;
                }
            }

            if (entry.slots.Size() != functions || !ancestorsListed ||
                (HasFlag(target->schema.flags, TypeFlags::EditorOnly) &&
                 !HasFlag(schema.flags, TypeFlags::EditorOnly))) {
                return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
            }
        }

        // 변경 통지 대상 수다(Docs/Design/ChangeNotification.ko.md CN-D2): 기반의 대상(번호 그대로)
        // 뒤에 자기 Notify 필드(파생 schema가 다시 싣는 상속 필드는 기반 몫)와 자기 Notify 함수가
        // 온다. 대상 ID는 겹칠 수 없다(번호 조회가 모호해진다).
        usize targets = base ? base->notifyCount : 0;
        const auto inherited = [&](Guid id) noexcept -> const FieldSchema* {
            if (base) {
                for (const FieldSchema& field : base->schema.fields) {
                    if (field.id == id) {
                        return &field;
                    }
                }
            }

            return nullptr;
        };
        const auto inBase = [&](Guid id) noexcept {
            for (uint32 index = 0; base && index < base->notifyCount; ++index) {
                if (base->notifyIds[index] == id) {
                    return true;
                }
            }

            return false;
        };
        for (const FieldSchema& field : schema.fields) {
            const bool notify = HasFlag(field.flags, FieldFlags::Notify);
            // 상속 필드는 기반 몫이다(flag가 기반과 다르면 위 상속 필드 대조가 이미
            // TypeMismatch다).
            if (inherited(field.id) != nullptr) {
                continue;
            }

            // 자기 Notify 필드의 ID는 기반의 통지 대상(기반 함수 포함)과 겹칠 수 없다.
            if (notify && inBase(field.id)) {
                return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
            }

            targets += notify ? 1 : 0;
        }

        for (const FunctionSchema& function : schema.functions) {
            if ((function.flags & static_cast<uint32>(FunctionFlags::Notify)) == 0) {
                continue;
            }

            bool clash = inBase(function.id);
            for (const FieldSchema& field : schema.fields) {
                clash =
                    clash || (HasFlag(field.flags, FieldFlags::Notify) && field.id == function.id);
            }

            if (clash) {
                return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
            }

            ++targets;
        }

        if (targets > MaxNotifyTargets) {
            return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
        }

        notifyCount = static_cast<uint32>(targets);

        // RPC 수는 기반을 합쳐 센다(RPC 번호의 폭이 상한을 넘지 않게).
        rpcCount = (base != nullptr ? base->netRpcCount : 0) + functionBlock.rpcs;
        if (rpcCount > MaxTypeRpcs) {
            return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
        }

        mutating_ = true;
    }

    // 통지 표(번호 → ID, ID 정렬 순의 번호)를 블록 끝에 두고, 복제 필드 표(번호 → schema 위치,
    // schema 위치 → 번호)를 그 뒤에 잇는다.
    const usize netTableEntries = netBlock.metas != 0 ? netBlock.metas + schema.fields.Size() : 0;
    const usize notifyIdsOffset = (bytes + alignof(Guid) - 1) & ~(alignof(Guid) - 1);
    const usize notifyOrderOffset = notifyIdsOffset + notifyCount * sizeof(Guid);
    const usize netTableOffset = notifyOrderOffset + notifyCount * sizeof(uint32);
    // RPC 표(번호 → 서술, ID 정렬 순의 번호)가 마지막이다.
    const usize rpcTableOffset =
        (netTableOffset + netTableEntries * sizeof(uint32) + alignof(void*) - 1) &
        ~(alignof(void*) - 1);
    bytes = notifyIdsOffset;
    if (!AddBytes(bytes, notifyCount * sizeof(Guid)) ||
        !AddBytes(bytes, notifyCount * sizeof(uint32)) ||
        !AddBytes(bytes, netTableEntries * sizeof(uint32)) ||
        !AddBytes(bytes, rpcTableOffset - bytes) ||
        !AddBytes(bytes, rpcCount * (sizeof(void*) + sizeof(uint32)))) {
        platform::LockGuard lock(gate_);
        mutating_ = false;
        return Result<TypeRegistrationToken>::Failure(ErrorCode::Overflow);
    }

    // 색인 공간은 레코드보다 먼저 준비한다(실패하면 아무것도 바꾸지 않는다).
    IndexGrowth growth(allocator_);
    if (auto prepared = PrepareIndexes(growth, false, schema.toolName.Size() != 0); !prepared) {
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
    auto* fields =
        reinterpret_cast<FieldSchema*>(static_cast<uint8*>(memory.Value()) + fieldOffset);
    auto* fieldOps =
        reinterpret_cast<RuntimeFieldOps*>(static_cast<uint8*>(memory.Value()) + opsOffset);
    auto* fieldTypes =
        reinterpret_cast<Record**>(static_cast<uint8*>(memory.Value()) + typesOffset);
    Record** fieldKeyTypes = fieldTypes + schema.fields.Size();
    auto* fieldOrder = reinterpret_cast<uint32*>(static_cast<uint8*>(memory.Value()) + orderOffset);
    auto* opsIndex =
        reinterpret_cast<uint32*>(static_cast<uint8*>(memory.Value()) + opsIndexOffset);
    uint8* cursor = static_cast<uint8*>(memory.Value()) + idsOffset;
    {
        // mutating_이 등록·해제를 막으므로 위에서 확인한 enum·struct 레코드가 그대로 있다.
        platform::LockGuard lock(gate_);
        Span<const RuntimeFieldOps> thunks = ops.fields;
        if (!ResolveValueTypes(schema.fields, &ClassThunkType, &thunks,
                               HasFlag(schema.flags, TypeFlags::WorldOnly), fieldTypes,
                               fieldKeyTypes)) {
            platform::Fatal("TypeRegistry value type dependency vanished during registration");
        }
    }

    record->fieldTypes = fieldTypes;
    record->fieldKeyTypes = fieldKeyTypes;
    record->schema.id = schema.id;
    record->schema.version = schema.version;
    record->schema.baseType = schema.baseType;
    record->schema.flags = schema.flags;
    record->schema.withinType = schema.withinType;
    record->schema.subobjectListField = schema.subobjectListField;
    record->schema.subobjectRootField = schema.subobjectRootField;
    record->schema.subobjectAttachField = schema.subobjectAttachField;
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
        fieldOrder[index] = static_cast<uint32>(index);
        opsIndex[index] = Record::NoOps;
    }

    algo::Sort(Span<uint32>(fieldOrder, schema.fields.Size()),
               [fields](uint32 left, uint32 right) noexcept {
                   const Guid a = fields[left].id;
                   const Guid b = fields[right].id;
                   return a.high != b.high ? a.high < b.high : a.low < b.low;
               });
    record->fieldOrder = fieldOrder;
    record->opsIndex = opsIndex;
    for (usize index = 0; index < ops.fields.Size(); ++index) {
        ::new (fieldOps + index) RuntimeFieldOps(ops.fields[index]);
        // 상속 필드의 setter·getter는 기반 레코드의 함수표에서
        // 물려받는다(Docs/Design/ChangeNotification.ko.md CN-D14·CN-D25 — 생성 코드는 자기 필드의
        // 칸만 채운다. 기반 thunk는 파생 객체에도 맞다). 상자 경유가 path thunk로 분리·연산하므로
        // path가 있는 항목만 받는다.
        // OnReplicated 함수도 기반에서 물려받는다(path와 무관하다).
        const bool inheritsAccess =
            fieldOps[index].path &&
            (!fieldOps[index].setter || !fieldOps[index].getter || !fieldOps[index].apply);
        if ((inheritsAccess || !fieldOps[index].onReplicated) && base) {
            for (const RuntimeFieldOps& inherited : base->ops.fields) {
                if (inherited.fieldId == fieldOps[index].fieldId) {
                    if (!fieldOps[index].onReplicated) {
                        fieldOps[index].onReplicated = inherited.onReplicated;
                    }

                    if (!inheritsAccess) {
                        break;
                    }

                    if (!fieldOps[index].setter) {
                        fieldOps[index].setter = inherited.setter;
                    }

                    if (!fieldOps[index].getter) {
                        fieldOps[index].getter = inherited.getter;
                    }

                    if (!fieldOps[index].apply) {
                        fieldOps[index].apply = inherited.apply;
                    }

                    break;
                }
            }
        }

        for (usize fieldIndex = 0; fieldIndex < schema.fields.Size(); ++fieldIndex) {
            if (fields[fieldIndex].id == fieldOps[index].fieldId) {
                opsIndex[fieldIndex] = static_cast<uint32>(index);
                // 원본 입력 함수표는 변경하지 않는다. 등록된 복사본에만 정책을 결합한다. 객체 밖
                // 필드는 값 단위 칸을 엔진 dispatcher로 채운다(XF-D4).
                if (fieldOps[index].external != nullptr) {
                    detail::BindExternalDispatch(fieldOps[index]);
                }

                fieldOps[index].write.Bind(*this, ops.nativeType, fields[fieldIndex],
                                           fieldOps[index], fieldOps[index].setter);
                break;
            }
        }
    }

    detail::CopyFieldEditorMetas(fieldEditorBlock, static_cast<uint8*>(memory.Value()),
                                 schema.fields, fields, cursor);
    detail::CopyFieldNetMetas(netBlock, static_cast<uint8*>(memory.Value()), schema.fields, fields,
                              cursor);
    record->schema.editor = detail::CopyTypeEditorMeta(
        typeEditorBlock, static_cast<uint8*>(memory.Value()), schema.editor, cursor);
    Span<const RuntimeFunctionOps> functionOps;
    detail::CopyFunctions(functionBlock, static_cast<uint8*>(memory.Value()), schema.functions,
                          ops.functions, cursor, record->schema.functions, functionOps);
    Span<const RuntimeEventOps> eventOps;
    detail::CopyEvents(eventBlock, static_cast<uint8*>(memory.Value()), schema, ops, cursor, fields,
                       eventOps);
    Span<const RuntimeSubobjectOps> subobjectOps;
    detail::CopySubobjects(subobjectBlock, static_cast<uint8*>(memory.Value()), schema, ops,
                           record->schema.subobjects, subobjectOps);
    RuntimeScriptBaseCall* baseCalls = reinterpret_cast<RuntimeScriptBaseCall*>(
        static_cast<uint8*>(memory.Value()) + baseCallsOffset);
    for (usize index = 0; index < ops.scriptProxy.baseCalls.Size(); ++index) {
        new (baseCalls + index) RuntimeScriptBaseCall(ops.scriptProxy.baseCalls[index]);
    }

    record->ops = Move(ops);
    record->ops.scriptProxy.baseCalls = {baseCalls, record->ops.scriptProxy.baseCalls.Size()};
    record->ops.fields = {fieldOps, record->ops.fields.Size()};
    record->ops.functions = functionOps;
    record->ops.events = eventOps;
    record->ops.subobjects = subobjectOps;
    // 편집 hook의 빈 칸은 기반 레코드에서 물려받는다(Docs/Design/ChangeNotification.ko.md CN-D17 —
    // 기반의 private hook·파생의 이름 가림·수동 함수표). mutating_이 등록·해제를 막으므로 기반
    // 레코드가 그대로다.
    if (base) {
        RuntimeTypeOps::EditHookOps& hooks = record->ops.editHooks;
        const RuntimeTypeOps::EditHookOps& inherited = base->ops.editHooks;
        hooks.beforeEdit = hooks.beforeEdit ? hooks.beforeEdit : inherited.beforeEdit;
        hooks.afterEdit = hooks.afterEdit ? hooks.afterEdit : inherited.afterEdit;
        hooks.afterUndo = hooks.afterUndo ? hooks.afterUndo : inherited.afterUndo;
        hooks.canEdit = hooks.canEdit ? hooks.canEdit : inherited.canEdit;
        hooks.collectEditCompanions = hooks.collectEditCompanions ? hooks.collectEditCompanions
                                                                  : inherited.collectEditCompanions;
        // native 편집 데이터 짝은 함께 물려받는다(한쪽만 물려받으면 기반 형식과 파생 형식이 섞인다
        // — 위에서 자기 짝이 둘 다 있거나 둘 다 없음을 확인했다).
        if (hooks.writeNativeEditData == nullptr) {
            hooks.writeNativeEditData = inherited.writeNativeEditData;
            hooks.readNativeEditData = inherited.readNativeEditData;
        }

        // 쿠킹 레벨 데이터 hook도 물려받는다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.6절
        // — 파생 지형 component가 base 쿠커로 쿠킹한 행을 읽는다).
        if (record->ops.readCookedLevelData == nullptr) {
            record->ops.readCookedLevelData = base->ops.readCookedLevelData;
        }

        // 조상 배치 타입은 스키마 버전이 조상 것이라 기반 마이그레이션을 물려받는다(Prefab
        // 27장 G3 — 기반이 native 파생이면 그 기반이 이미 물려받았다).
        if (record->ops.ancestorFieldLayout && record->ops.migrate == nullptr) {
            record->ops.migrate = base->ops.migrate;
        }
    }

    if (subobjectBlock.count != 0) {
        // mutating_이 등록·해제를 막으므로 위에서 확인한 subobject 타입 레코드가 그대로 있다.
        platform::LockGuard lock(gate_);
        auto** types = reinterpret_cast<Record**>(static_cast<uint8*>(memory.Value()) +
                                                  subobjectBlock.typesOffset);
        for (usize index = 0; index < subobjectBlock.count; ++index) {
            types[index] = FindVisibleLocked(schema.subobjects[index].type);
            if (types[index] == nullptr) {
                platform::Fatal(
                    "TypeRegistry subobject type dependency vanished during registration");
            }
        }

        record->subobjectTypes = types;
    }

    detail::CopyInterfaces(interfaceBlock, static_cast<uint8*>(memory.Value()), schema,
                           record->schema.interfaces);
    if (interfaceBlock.count != 0) {
        // mutating_이 등록·해제를 막으므로 위에서 확인한 interface 레코드가 그대로 있다.
        platform::LockGuard lock(gate_);
        auto** types = reinterpret_cast<Record**>(static_cast<uint8*>(memory.Value()) +
                                                  interfaceBlock.typesOffset);
        for (usize index = 0; index < interfaceBlock.count; ++index) {
            types[index] = FindVisibleLocked(schema.interfaces[index].interfaceType);
            if (types[index] == nullptr) {
                platform::Fatal("TypeRegistry interface dependency vanished during registration");
            }
        }

        record->interfaceTypes = types;
    }
    record->base = base;
    if (notifyCount != 0) {
        record->notifyIds =
            reinterpret_cast<Guid*>(static_cast<uint8*>(memory.Value()) + notifyIdsOffset);
        record->notifyOrder =
            reinterpret_cast<uint32*>(static_cast<uint8*>(memory.Value()) + notifyOrderOffset);
        record->notifyCount = notifyCount;
        // 번호: 기반의 번호 그대로(기반 lease로 얻은 번호가 파생 객체에서도 같은 대상이다) → 자기
        // Notify 필드(schema 순서, 상속 필드 제외) → 자기 Notify 함수(선언 순서). mutating_이 등록·
        // 해제를 막으므로 기반 레코드가 그대로다.
        uint32 next = 0;
        for (uint32 index = 0; base && index < base->notifyCount; ++index) {
            record->notifyIds[next++] = base->notifyIds[index];
        }

        for (const FieldSchema& field : record->schema.fields) {
            bool own = HasFlag(field.flags, FieldFlags::Notify);
            for (usize index = 0; own && base && index < base->schema.fields.Size(); ++index) {
                own = base->schema.fields[index].id != field.id;
            }

            if (own) {
                record->notifyIds[next++] = field.id;
            }
        }

        for (const FunctionSchema& function : record->schema.functions) {
            if ((function.flags & static_cast<uint32>(FunctionFlags::Notify)) != 0) {
                record->notifyIds[next++] = function.id;
            }
        }

        for (uint32 index = 0; index < notifyCount; ++index) {
            record->notifyOrder[index] = index;
        }

        Guid* ids = record->notifyIds;
        algo::Sort(Span<uint32>(record->notifyOrder, notifyCount),
                   [ids](uint32 left, uint32 right) noexcept {
                       const Guid a = ids[left];
                       const Guid b = ids[right];
                       return a.high != b.high ? a.high < b.high : a.low < b.low;
                   });
    }

    if (netTableEntries != 0) {
        // 번호는 기반의 복제 필드가 앞(기반과 같은 번호), 자기 필드가 선언 순서로 뒤다.
        record->netFieldCount = static_cast<uint32>(netBlock.metas);
        record->netFields =
            reinterpret_cast<uint32*>(static_cast<uint8*>(memory.Value()) + netTableOffset);
        record->netNumbers = record->netFields + netBlock.metas;
        detail::NumberNetFields(record->schema.fields,
                                base != nullptr ? base->schema.fields : Span<const FieldSchema>(),
                                base != nullptr ? base->netNumbers : nullptr,
                                base != nullptr ? base->netFieldCount : 0, record->netFields,
                                record->netNumbers);
    }

    if (rpcCount != 0) {
        record->netRpcCount = static_cast<uint32>(rpcCount);
        record->netRpcs = reinterpret_cast<const FunctionSchema**>(
            static_cast<uint8*>(memory.Value()) + rpcTableOffset);
        record->netRpcOrder = reinterpret_cast<uint32*>(record->netRpcs + rpcCount);
        detail::NumberNetRpcs(record->schema.functions, base != nullptr ? base->netRpcs : nullptr,
                              base != nullptr ? base->netRpcCount : 0, record->netRpcs,
                              record->netRpcOrder);
    }

    platform::LockGuard lock(gate_);
    if (replaced != nullptr) {
        RetireLocked(replaced, record);
    }

    PublishLocked(record, growth);
    if (base) {
        ++base->dependents;
    }

    for (usize index = 0; record->subobjectTypes != nullptr && index < subobjectBlock.count;
         ++index) {
        ++record->subobjectTypes[index]->dependents;
    }

    for (usize index = 0; record->interfaceTypes != nullptr && index < interfaceBlock.count;
         ++index) {
        ++record->interfaceTypes[index]->dependents;
    }

    for (usize fieldIndex = 0; fieldIndex < schema.fields.Size(); ++fieldIndex) {
        if (fieldTypes[fieldIndex]) {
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

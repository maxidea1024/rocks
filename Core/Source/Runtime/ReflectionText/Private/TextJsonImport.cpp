#include "TextAssignApplyInternal.h"
#include "TextJsonInternal.h"
#include <Object/FieldValueWire.h>
#include <Object/ValueText.h>

// JSON import다(리플렉션 B9i4 — ReflectionText/TextJson.h의 ImportJson). JSON 객체를 스키마와 함께
// 따라가며 struct는 멤버마다 내려가고(병합), 그 밖의 자리는 대입 하나(미리 읽은 값 — 통째 교체,
// Optional null은 Unset)로 대입 묶음에 넣는다(ProcessResolvedAssignment). struct 원소 배열·Map 값
// struct는 비우기 대입 뒤 원소·항목마다 `{}` 대입과 멤버 병합으로 펼친다(명령행 `a=`·`a[i]={}`·
// `m[k]={}`와 같다).
namespace rocks::reflection_text {

namespace {

using detail::FieldSlot;
using detail::JsonPathBuilder;
using detail::PartSlot;
using detail::SchemaScope;

constexpr ValueKind NullableKinds[] = {ValueKind::ObjectReference, ValueKind::WeakObjectReference,
                                       ValueKind::SoftObjectReference, ValueKind::ClassReference};

bool IsNullableKind(ValueKind kind) noexcept {
    for (const ValueKind nullable : NullableKinds) {
        if (kind == nullable) {
            return true;
        }
    }

    return false;
}

bool IsNumberKind(ValueKind kind) noexcept {
    switch (kind) {
    case ValueKind::UInt8:
    case ValueKind::UInt16:
    case ValueKind::UInt32:
    case ValueKind::UInt64:
    case ValueKind::Int8:
    case ValueKind::Int16:
    case ValueKind::Int32:
    case ValueKind::Int64:
    case ValueKind::Float32:
    case ValueKind::Float64:
        return true;
    default:
        return false;
    }
}

// JSON import 한 번의 상태다.
struct Importer {
    detail::AssignmentState& state;
    JsonPathBuilder path;
    uint32 depth = 0;

    TextCodecContext& Context() noexcept {
        return state.context;
    }

    bool Stopped() const noexcept {
        return state.context.Diagnostics().Full();
    }

    // 진단이 쌓인 수다(저장한 것과 넘친 것).
    uint64 DiagnosticCount() const noexcept {
        return state.context.Diagnostics().Count() + state.context.Diagnostics().Omitted();
    }

    Result<void> PathText(String& out) noexcept;
    Result<void> Report(TextDiagnosticCode code, JsonValue at, StringView message) noexcept;
    Result<void> Enter() noexcept;
    Result<void> Members(const SchemaScope& scope, uint32 flags, JsonValue object,
                         bool instanced = false) noexcept;
    Result<void> InstancedAt(const TextSlot& slot, JsonValue value) noexcept;
    Result<void> ContentAt(const TextSlot& slot, JsonValue value) noexcept;
    Result<void> BagAt(const TextSlot& slot, JsonValue value) noexcept;
    Result<bool> BagDescs(JsonValue list, TextValue& out) noexcept;
    Result<bool> BagDesc(JsonValue item, PropertyBagPropertyDesc& desc) noexcept;
    Result<bool> BagKind(JsonValue word, JsonValue object, PropertyBagPropertyType& type,
                         TypeId& id) noexcept;
    Result<void> Field(const SchemaScope& scope, usize index, uint32 flags,
                       JsonValue value) noexcept;
    Result<void> Whole(const TextSlot& slot, JsonValue value) noexcept;
    Result<void> StructAt(const TextSlot& slot, JsonValue value) noexcept;
    Result<void> ScalarAt(const TextSlot& slot, JsonValue value) noexcept;
    Result<void> Elements(const TextSlot& slot, JsonValue value) noexcept;
    Result<void> Entries(const TextSlot& slot, JsonValue value) noexcept;
    Result<bool> Scalar(const TextScalarType& type, JsonValue value, StringView pathText,
                        FieldValue& out) noexcept;
    Result<bool> FlagNames(const TextScalarType& type, JsonValue value, StringView pathText,
                           FieldValue& out) noexcept;
    Result<bool> TextAt(JsonValue value, StringView pathText, FieldValue& out) noexcept;
    Result<bool> CodeTextAt(JsonValue value, JsonValue key, StringView pathText,
                            FieldValue& out) noexcept;
    Result<void> Assign(AssignmentKind kind, const TextSlot& slot, JsonValue at,
                        TextValue* value) noexcept;
};

// 지금 경로의 텍스트다(진단 경로). 쓸 수 없는 key(resolver가 쓰지 못한 Soft 등)면 빈 텍스트다.
Result<void> Importer::PathText(String& out) noexcept {
    // InstancedStruct 내용 멤버도 쓰도록 묶음의 준비 상태 resolver로 쓴다(리플렉션 B9j).
    return detail::FormatAssignmentPath(state, path.View(), out);
}

Result<void> Importer::Report(TextDiagnosticCode code, JsonValue at, StringView message) noexcept {
    String text(state.allocator);
    if (auto made = PathText(text); !made) {
        return made;
    }

    return detail::Diagnose(state, code, TextSource::Json(at.Position()), text.View(), message);
}

// JSON 컨테이너 하나에 들어간다(나올 때 depth를 줄인다). 오류: maxJsonDepth를 넘으면
// CapacityExceeded.
Result<void> Importer::Enter() noexcept {
    if (depth >= Context().Options().maxJsonDepth) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    ++depth;
    return Result<void>::Success();
}

Result<void> Importer::Members(const SchemaScope& scope, uint32 flags, JsonValue object,
                               bool instanced) noexcept {
    if (!object.IsObject()) {
        return Report(TextDiagnosticCode::InvalidValue, object, "expected an object");
    }

    if (auto entered = Enter(); !entered) {
        return entered;
    }

    Result<void> result = Result<void>::Success();
    const auto& fields = scope.Schema().fields;
    Array<bool> seen(state.allocator);
    const bool fits = object.Size() <= Context().Options().maxElements;
    if (!fits) {
        result = Report(TextDiagnosticCode::OutOfRange, object, "too many members");
    } else {
        result = seen.TryResize(fields.Size());
    }

    for (usize member = 0; result && fits && member < object.Size() && !Stopped(); ++member) {
        const StringView key = object.KeyAt(member);
        const JsonValue value = object.ValueAt(member);
        if (auto charged = Context().ChargeInput(key.ByteCount()); !charged) {
            result = Move(charged);
            break;
        }

        // InstancedStruct 객체의 타입 키는 InstancedAt이 읽었다(리플렉션 B9j).
        if (instanced && key == detail::InstancedTypeKey) {
            continue;
        }

        // 객체 키는 필드 도구 이름이고 대소문자를 무시한다(경로 규칙과 같다).
        usize found = IndexNone;
        for (usize index = 0; index < fields.Size(); ++index) {
            if (EqualsIgnoringAsciiCase(EffectiveToolName(fields[index]),
                                        Span<const char>(key.Data(), key.ByteCount()))) {
                found = index;
                break;
            }
        }

        if (found == IndexNone) {
            String text(state.allocator);
            result = PathText(text);
            if (result && path.Depth() != 0) {
                result = text.TryAppend(".");
            }

            if (result) {
                result = text.TryAppend(key);
            }

            if (result) {
                result = detail::Diagnose(state, TextDiagnosticCode::UnknownProperty,
                                          TextSource::Json(value.Position()), text.View(),
                                          "unknown property");
            }

            continue;
        }

        if (seen[found]) {
            // 경로가 깊이 한계면 바깥 경로로 보고한다(진단을 빠뜨리지 않는다).
            const bool pushed = path.Push(fields[found].id);
            result = Report(TextDiagnosticCode::DuplicateKey, value,
                            "the same property is given twice (keys ignore case)");
            if (pushed) {
                path.Pop();
            }

            continue;
        }

        seen[found] = true;
        result = Field(scope, found, flags, value);
    }

    --depth;
    return result;
}

Result<void> Importer::Field(const SchemaScope& scope, usize index, uint32 flags,
                             JsonValue value) noexcept {
    const TextSlot slot = FieldSlot(scope, index, flags);
    if (!path.Push(slot.field->id)) {
        return Report(TextDiagnosticCode::Unsupported, value, "property path is too deep");
    }

    Result<void> result = Result<void>::Success();
    if (ClassifyTextInput(Context().Options().use, Context().Options().JudgedFlags(slot.flags)) ==
        TextFieldInput::Excluded) {
        result = Report(TextDiagnosticCode::ExcludedProperty, value,
                        "property is excluded from input for this use");
    } else if (detail::HasNoJsonForm(*slot.field)) {
        result = Report(TextDiagnosticCode::Unsupported, value, "property has no JSON form");
    } else {
        result = Whole(slot, value);
    }

    path.Pop();
    return result;
}

Result<void> Importer::Whole(const TextSlot& slot, JsonValue value) noexcept {
    const FieldSchema& field = *slot.field;
    switch (field.value.kind) {
    case ValueKind::Struct:
        return Members(SchemaScope{nullptr, slot.structView}, slot.flags, value);
    case ValueKind::InstancedStruct:
        return InstancedAt(slot, value);
    case ValueKind::PropertyBag:
        return BagAt(slot, value);
    case ValueKind::Optional:
        if (value.IsNull()) {
            return Assign(AssignmentKind::Unset, slot, value, nullptr);
        }

        return field.element.kind == ValueKind::Struct ? StructAt(slot, value)
                                                       : ScalarAt(slot, value);
    case ValueKind::Array:
    case ValueKind::StaticArray:
    case ValueKind::Set:
        return Elements(slot, value);
    case ValueKind::Map:
        return Entries(slot, value);
    default:
        return ScalarAt(slot, value);
    }
}

// struct 자리(struct 원소·Map 값 struct·Optional<struct>)를 기본값으로 만든 뒤(`{}` 대입) 멤버를
// 병합한다. `{}` 대입이 진단을 남기면 멤버는 보지 않는다.
Result<void> Importer::StructAt(const TextSlot& slot, JsonValue value) noexcept {
    if (!value.IsObject()) {
        return Report(TextDiagnosticCode::InvalidValue, value, "expected an object");
    }

    TextValue reset(state.allocator);
    reset.shape = TextValueShape::StructDefault;
    const uint64 before = DiagnosticCount();
    if (auto assigned = Assign(AssignmentKind::Set, slot, value, &reset); !assigned) {
        return assigned;
    }

    if (DiagnosticCount() != before) {
        return Result<void>::Success();
    }

    return Members(SchemaScope{nullptr, slot.structView}, slot.flags, value);
}

// InstancedStruct 자리(필드·원소·Map 값 — 리플렉션 B9j, Docs/Design/ReflectionExtensions.ko.md
// 10.4절)다: null과 `{}`는 비우기, `{"_structType": "<타입 도구 이름>", 멤버...}`는 그 struct 기본
// 값으로 형을 바꾼 뒤(통째 교체) 멤버를 병합한다. `_structType`가 없는 비지 않은 객체·문자열이 아닌
// 타입은 InvalidValue, 형 바꾸기가 진단을 남기면 멤버는 보지 않는다.
Result<void> Importer::InstancedAt(const TextSlot& slot, JsonValue value) noexcept {
    TextValue type(state.allocator);
    if (value.IsNull() || (value.IsObject() && value.Size() == 0)) {
        type.shape = TextValueShape::InstancedType;
        type.single.kind = ValueKind::InstancedStruct;
        return Assign(AssignmentKind::Set, slot, value, &type);
    }

    if (!value.IsObject()) {
        return Report(TextDiagnosticCode::InvalidValue, value, "expected an object or null");
    }

    usize at = IndexNone;
    for (usize index = 0; index < value.Size(); ++index) {
        if (value.KeyAt(index) == detail::InstancedTypeKey) {
            at = index;
            break;
        }
    }

    if (at == IndexNone || !value.ValueAt(at).IsString()) {
        return Report(TextDiagnosticCode::InvalidValue, value,
                      "an instanced struct object needs a \"_structType\" string");
    }

    String text(state.allocator);
    if (auto made = PathText(text); !made) {
        return made;
    }

    const JsonValue name = value.ValueAt(at);
    auto parsed = ParseTextValue(Context(), slot, name.GetString(),
                                 TextSource::Json(name.Position()), text.View(), type);
    if (!parsed || !parsed.Value()) {
        state.failed = state.failed || (parsed && !parsed.Value());
        return parsed ? Result<void>::Success() : Result<void>::Failure(parsed.Error());
    }

    if (type.single.guid == Guid{}) {
        return Report(TextDiagnosticCode::InvalidValue, name,
                      "\"_structType\" must name a struct type");
    }

    auto content = Context().Types().AcquireValueType(type.single.guid, TypeKind::Struct);
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    const uint64 before = DiagnosticCount();
    if (auto assigned = Assign(AssignmentKind::Set, slot, value, &type); !assigned) {
        return assigned;
    }

    if (DiagnosticCount() != before) {
        return Result<void>::Success();
    }

    return Members(SchemaScope{nullptr, content.Value().Struct()}, slot.flags, value, true);
}

// 내용 값 자리(InstancedStruct·PropertyBag)를 종류에 따라 읽는다.
Result<void> Importer::ContentAt(const TextSlot& slot, JsonValue value) noexcept {
    return detail::IsBagSlot(slot) ? BagAt(slot, value) : InstancedAt(slot, value);
}

// PropertyBag 자리(필드·원소·Map 값 — 리플렉션 B9n3b, Docs/Design/ReflectionExtensions.ko.md
// 28.5절)다: null과 `{}`는 비우기, `descs`가 있으면 그 목록으로 서술을 바꾸고(통째 교체) `values`를
// 새 배치에 병합한다. `descs` 없이 `values`만 있으면 지금 배치에 병합한다. 모르는 키·배열이 아닌
// descs·서술 위반은 진단이고, 서술 바꾸기가 진단을 남기면 값은 보지 않는다.
Result<void> Importer::BagAt(const TextSlot& slot, JsonValue value) noexcept {
    TextValue bag(state.allocator);
    bag.shape = TextValueShape::PropertyBag;
    if (value.IsNull() || (value.IsObject() && value.Size() == 0)) {
        return Assign(AssignmentKind::Set, slot, value, &bag);
    }

    if (!value.IsObject()) {
        return Report(TextDiagnosticCode::InvalidValue, value, "expected an object or null");
    }

    usize descsAt = IndexNone;
    usize valuesAt = IndexNone;
    for (usize index = 0; index < value.Size(); ++index) {
        const StringView key = value.KeyAt(index);
        if (auto charged = Context().ChargeInput(key.ByteCount()); !charged) {
            return charged;
        }

        if (key == detail::BagDescsKey) {
            descsAt = index;
        } else if (key == detail::BagValuesKey) {
            valuesAt = index;
        } else {
            return Report(TextDiagnosticCode::InvalidValue, value.ValueAt(index),
                          "unknown property bag key");
        }
    }

    if (descsAt != IndexNone) {
        auto read = BagDescs(value.ValueAt(descsAt), bag);
        if (!read || !read.Value()) {
            return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
        }

        const uint64 before = DiagnosticCount();
        if (auto assigned = Assign(AssignmentKind::Set, slot, value, &bag); !assigned) {
            return assigned;
        }

        if (DiagnosticCount() != before) {
            return Result<void>::Success();
        }
    }

    if (valuesAt == IndexNone) {
        return Result<void>::Success();
    }

    // 값은 준비 상태(같은 import의 서술 바꾸기 뒤 상자)의 배치로 병합한다.
    TypeLease layout;
    if (auto prepared = detail::PreparedInstancedType(state, path.View(), layout); !prepared) {
        return prepared;
    }

    if (!layout.IsValid()) {
        return Report(TextDiagnosticCode::InvalidValue, value.ValueAt(valuesAt),
                      "property bag has no properties for values");
    }

    return Members(SchemaScope{nullptr, layout.Struct()}, slot.flags, value.ValueAt(valuesAt));
}

// `descs` 배열을 out(모양 PropertyBag — 값은 없음)에 읽는다. 진단을 남기면 false다.
Result<bool> Importer::BagDescs(JsonValue list, TextValue& out) noexcept {
    if (!list.IsArray()) {
        auto reported = Report(TextDiagnosticCode::InvalidValue, list, "expected a descs array");
        return reported ? Result<bool>::Success(false) : Result<bool>::Failure(reported.Error());
    }

    if (list.Size() > Context().Options().maxElements) {
        auto reported =
            Report(TextDiagnosticCode::OutOfRange, list, "too many property bag properties");
        return reported ? Result<bool>::Success(false) : Result<bool>::Failure(reported.Error());
    }

    if (auto reserved = out.descs.TryReserve(list.Size()); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    if (auto reserved = out.values.TryReserve(list.Size()); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    bool ok = true;
    for (usize index = 0; index < list.Size() && !Stopped(); ++index) {
        PropertyBagPropertyDesc desc(state.allocator);
        auto read = BagDesc(list.At(index), desc);
        if (!read) {
            return read;
        }

        ok = ok && read.Value();
        FieldValue none(state.allocator);
        none.present = false;
        (void)out.descs.TryPushBack(Move(desc)); // 예약했다
        (void)out.values.TryPushBack(Move(none));
    }

    if (!ok) {
        return Result<bool>::Success(false);
    }

    detail::ScalarFailure failure;
    auto named = detail::CheckBagDescNames(out.descs.View(), failure);
    if (!named || named.Value()) {
        return named;
    }

    auto reported = Report(failure.code, list, failure.message);
    return reported ? Result<bool>::Success(false) : Result<bool>::Failure(reported.Error());
}

// 서술 객체 하나를 desc에 읽는다(`id`가 없으면 0 — 적용 때 이름으로 정한다). 진단을 남기면 false다.
Result<bool> Importer::BagDesc(JsonValue item, PropertyBagPropertyDesc& desc) noexcept {
    const auto fail = [this](JsonValue at, TextDiagnosticCode code,
                             StringView message) noexcept -> Result<bool> {
        auto reported = Report(code, at, message);
        return reported ? Result<bool>::Success(false) : Result<bool>::Failure(reported.Error());
    };

    if (!item.IsObject()) {
        return fail(item, TextDiagnosticCode::InvalidValue, "expected a property bag desc object");
    }

    constexpr StringView Keys[] = {detail::BagIdKey,           detail::BagNameKey,
                                   detail::BagTypeKey,         detail::BagTypeObjectKey,
                                   detail::BagContainerKey,    detail::BagKeyTypeKey,
                                   detail::BagKeyTypeObjectKey};
    constexpr usize KeyCount = sizeof(Keys) / sizeof(Keys[0]);
    JsonValue fields[KeyCount];
    constexpr usize IdSlot = 0;
    constexpr usize NameSlot = 1;
    constexpr usize TypeSlot = 2;
    constexpr usize TypeObjectSlot = 3;
    constexpr usize ContainerSlot = 4;
    constexpr usize KeyTypeSlot = 5;
    constexpr usize KeyTypeObjectSlot = 6;
    for (usize index = 0; index < item.Size(); ++index) {
        const StringView key = item.KeyAt(index);
        const JsonValue field = item.ValueAt(index);
        if (auto charged = Context().ChargeInput(key.ByteCount()); !charged) {
            return Result<bool>::Failure(charged.Error());
        }

        usize slotIndex = IndexNone;
        for (usize known = 0; known < KeyCount; ++known) {
            if (key == Keys[known]) {
                slotIndex = known;
                break;
            }
        }

        if (slotIndex == IndexNone) {
            return fail(field, TextDiagnosticCode::InvalidValue, "unknown property bag desc key");
        }

        if (!field.IsString()) {
            return fail(field, TextDiagnosticCode::InvalidValue, "expected a string");
        }

        if (auto charged = Context().ChargeInput(field.GetString().ByteCount()); !charged) {
            return Result<bool>::Failure(charged.Error());
        }

        fields[slotIndex] = field;
    }

    if (!fields[NameSlot].IsValid() || !fields[TypeSlot].IsValid()) {
        return fail(item, TextDiagnosticCode::InvalidValue,
                    "a property bag desc needs a name and a type");
    }

    if (fields[IdSlot].IsValid()) {
        // 0은 "id 없음"과 구별되지 않으므로 받지 않는다(id를 빼면 적용 때 정한다).
        auto id = TryParseGuid(fields[IdSlot].GetString());
        if (!id || id.Value() == Guid{}) {
            return fail(fields[IdSlot], TextDiagnosticCode::InvalidValue,
                        "a property bag desc id is a nonzero Guid");
        }

        desc.id = id.Value();
    }

    if (auto named = desc.name.TryAssign(fields[NameSlot].GetString()); !named) {
        return Result<bool>::Failure(named.Error());
    }

    auto kind = BagKind(fields[TypeSlot], fields[TypeObjectSlot], desc.valueType, desc.valueTypeId);
    if (!kind || !kind.Value()) {
        return kind;
    }

    if (fields[ContainerSlot].IsValid() &&
        !detail::ParseBagContainerWord(fields[ContainerSlot].GetString(), desc.container)) {
        return fail(fields[ContainerSlot], TextDiagnosticCode::InvalidValue,
                    "unknown property bag container");
    }

    if (desc.container != PropertyBagContainerType::Map) {
        if (fields[KeyTypeSlot].IsValid() || fields[KeyTypeObjectSlot].IsValid()) {
            return fail(item, TextDiagnosticCode::InvalidValue, "only a map desc has a key type");
        }

        return Result<bool>::Success(true);
    }

    if (!fields[KeyTypeSlot].IsValid()) {
        return fail(item, TextDiagnosticCode::InvalidValue, "a map desc needs a key type");
    }

    return BagKind(fields[KeyTypeSlot], fields[KeyTypeObjectSlot], desc.keyType, desc.keyTypeId);
}

// 서술 객체의 종류 칸(word)과 대상 칸(object — 없으면 IsValid가 거짓)을 읽는다.
Result<bool> Importer::BagKind(JsonValue word, JsonValue object, PropertyBagPropertyType& type,
                               TypeId& id) noexcept {
    const auto fail = [this](JsonValue at, TextDiagnosticCode code,
                             StringView message) noexcept -> Result<bool> {
        auto reported = Report(code, at, message);
        return reported ? Result<bool>::Success(false) : Result<bool>::Failure(reported.Error());
    };

    if (!detail::ParseBagTypeWord(word.GetString(), type)) {
        return fail(word, TextDiagnosticCode::InvalidValue, "unknown property bag type spelling");
    }

    id = TypeId{};
    if (!detail::BagTypeNeedsObject(type)) {
        return object.IsValid() ? fail(object, TextDiagnosticCode::InvalidValue,
                                       "this property bag type takes no type object")
                                : Result<bool>::Success(true);
    }

    if (!object.IsValid()) {
        return fail(word, TextDiagnosticCode::InvalidValue,
                    "this property bag type needs a type object");
    }

    detail::ScalarFailure failure;
    auto resolved = detail::ResolveBagObject(Context(), type, object.GetString(), id, failure);
    if (!resolved || resolved.Value()) {
        return resolved;
    }

    return fail(object, failure.code, failure.message);
}

Result<void> Importer::ScalarAt(const TextSlot& slot, JsonValue value) noexcept {
    String text(state.allocator);
    if (auto made = PathText(text); !made) {
        return made;
    }

    TextValue single(state.allocator);
    auto parsed = Scalar(SlotValueType(slot), value, text.View(), single.single);
    if (!parsed || !parsed.Value()) {
        state.failed = state.failed || (parsed && !parsed.Value());
        return parsed ? Result<void>::Success() : Result<void>::Failure(parsed.Error());
    }

    single.shape = TextValueShape::Single;
    return Assign(AssignmentKind::Set, slot, value, &single);
}

Result<void> Importer::Elements(const TextSlot& slot, JsonValue value) noexcept {
    const FieldSchema& field = *slot.field;
    // 바이트 배열은 Base64 문자열 하나다(Docs/Design/CurveData/README.ko.md D18 — 통째 교체).
    if (::rocks::detail::IsByteArrayField(field)) {
        if (!value.IsString()) {
            return Report(TextDiagnosticCode::InvalidValue, value, "expected a Base64 string");
        }

        String text(state.allocator);
        if (auto made = PathText(text); !made) {
            return made;
        }

        TextValue bytes(state.allocator);
        auto parsed = detail::ParseByteList(Context(), field, value.GetString(),
                                            TextSource::Json(value.Position()), text.View(), bytes);
        if (!parsed) {
            return Result<void>::Failure(parsed.Error());
        }

        if (!parsed.Value()) {
            state.failed = true;
            return Result<void>::Success();
        }

        return Assign(AssignmentKind::Set, slot, value, &bytes);
    }

    if (!value.IsArray()) {
        return Report(TextDiagnosticCode::InvalidValue, value, "expected an array");
    }

    String text(state.allocator);
    if (auto made = PathText(text); !made) {
        return made;
    }

    if (auto entered = Enter(); !entered) {
        return entered;
    }

    Result<void> result = Result<void>::Success();
    const TextSource source = TextSource::Json(value.Position());
    auto fits = detail::CheckElementCount(Context(), field, value.Size(), source, text.View());
    if (!fits || !fits.Value()) {
        state.failed = state.failed || (fits && !fits.Value());
        --depth;
        return fits ? Result<void>::Success() : Result<void>::Failure(fits.Error());
    }

    // ObjectRef 정적 배열은 통째 값 단위가 없어(원소마다 참조 단위 — 리플렉션 B9i3c2) 원소마다
    // `a[i]=v`로 쓴다.
    if (field.value.kind == ValueKind::StaticArray &&
        field.element.kind == ValueKind::ObjectReference) {
        const TextSlot element = PartSlot(slot, TextSlotPart::Element);
        for (usize index = 0; result && index < value.Size() && !Stopped(); ++index) {
            path.SetIndex(static_cast<uint32>(index));
            result = ScalarAt(element, value.At(index));
            path.ClearSelector();
        }

        --depth;
        return result;
    }

    if (field.element.kind == ValueKind::InstancedStruct ||
        field.element.kind == ValueKind::PropertyBag) {
        // InstancedStruct 원소(리플렉션 B9j)·PropertyBag 원소(B9n3b): Array는 비운 뒤
        // `a[i]=<값>`이 끝에 원소를 더하고, 정적 배열은 원소마다 바꾼다.
        const TextSlot element = PartSlot(slot, TextSlotPart::Element);
        if (field.value.kind == ValueKind::Array) {
            TextValue cleared(state.allocator);
            cleared.shape = TextValueShape::List;
            result = Assign(AssignmentKind::Set, slot, value, &cleared);
        }

        for (usize index = 0; result && index < value.Size() && !Stopped(); ++index) {
            path.SetIndex(static_cast<uint32>(index));
            result = ContentAt(element, value.At(index));
            path.ClearSelector();
        }

        --depth;
        return result;
    }

    if (field.element.kind == ValueKind::Struct) {
        const TextSlot element = PartSlot(slot, TextSlotPart::Element);
        if (field.value.kind == ValueKind::Array) {
            // StructRefArray도 같다: 비운 뒤 `a[i]={}`가 끝에 원소를 더한다(리플렉션 B9i5).
            TextValue cleared(state.allocator);
            cleared.shape = TextValueShape::List;
            result = Assign(AssignmentKind::Set, slot, value, &cleared);
        }

        for (usize index = 0; result && index < value.Size() && !Stopped(); ++index) {
            path.SetIndex(static_cast<uint32>(index));
            result = StructAt(element, value.At(index));
            path.ClearSelector();
        }

        --depth;
        return result;
    }

    const bool set = field.value.kind == ValueKind::Set;
    const TextScalarType type = set ? SlotKeyType(slot) : SlotValueType(slot);
    TextValue list(state.allocator);
    detail::KeySet keys(state.allocator);
    bool ok = true;
    result = list.elements.TryReserve(value.Size());
    for (usize index = 0; result && index < value.Size() && !Stopped(); ++index) {
        const JsonValue item = value.At(index);
        FieldValue element(state.allocator);
        auto parsed = Scalar(type, item, text.View(), element);
        if (!parsed) {
            result = Result<void>::Failure(parsed.Error());
            break;
        }

        if (!parsed.Value()) {
            ok = false;
            continue;
        }

        if (set) {
            auto added = keys.Add(Context(), type, element);
            if (!added) {
                result = Result<void>::Failure(added.Error());
                break;
            }

            if (!added.Value()) {
                ok = false;
                result = detail::Diagnose(state, TextDiagnosticCode::DuplicateKey,
                                          TextSource::Json(item.Position()), text.View(),
                                          "duplicate set element");
                continue;
            }
        }

        result = list.elements.TryPushBack(Move(element));
    }

    --depth;
    if (!result) {
        return result;
    }

    if (!ok || list.elements.Size() != value.Size()) {
        state.failed = true;
        return Result<void>::Success();
    }

    list.shape = TextValueShape::List;
    return Assign(AssignmentKind::Set, slot, value, &list);
}

Result<void> Importer::Entries(const TextSlot& slot, JsonValue value) noexcept {
    const FieldSchema& field = *slot.field;
    if (!value.IsObject()) {
        return Report(TextDiagnosticCode::InvalidValue, value, "expected an object");
    }

    String text(state.allocator);
    if (auto made = PathText(text); !made) {
        return made;
    }

    if (auto entered = Enter(); !entered) {
        return entered;
    }

    Result<void> result = Result<void>::Success();
    auto fits = detail::CheckElementCount(Context(), field, value.Size(),
                                          TextSource::Json(value.Position()), text.View());
    if (!fits || !fits.Value()) {
        state.failed = state.failed || (fits && !fits.Value());
        --depth;
        return fits ? Result<void>::Success() : Result<void>::Failure(fits.Error());
    }

    const TextScalarType keyType = SlotKeyType(slot);
    const TextScalarType valueType = SlotValueType(slot);
    const TextSlot entrySlot = PartSlot(slot, TextSlotPart::MapValue);
    const bool structValue = field.element.kind == ValueKind::Struct;
    // InstancedStruct 값(리플렉션 B9j)·PropertyBag 값(B9n3b)은 항목마다 통째 교체다(MergeByKey여도
    // 그 항목은 교체).
    const bool instancedValue = field.element.kind == ValueKind::InstancedStruct ||
                                field.element.kind == ValueKind::PropertyBag;
    // 옵션 MergeByKey는 모든 Map을, 필드 플래그 TextMapMergeByKey는 그 Map만 키별로
    // 병합한다(플래그는 전파하지 않는다 — 자기 필드의 flags만 본다).
    const bool merge = Context().Options().mapMerge == MapMergeMode::MergeByKey ||
                       HasFlag(field.flags, FieldFlags::TextMapMergeByKey);
    // 통째 교체: struct 값 Map은 비운 뒤 항목마다 펼치고, 단일 값 Map은 항목 목록 대입 하나다.
    TextValue entries(state.allocator);
    if ((structValue || instancedValue) && !merge) {
        entries.shape = TextValueShape::Entries;
        result = Assign(AssignmentKind::Set, slot, value, &entries);
    }

    detail::KeySet keys(state.allocator);
    bool ok = true;
    for (usize index = 0; result && index < value.Size() && !Stopped(); ++index) {
        const JsonValue item = value.ValueAt(index);
        const TextSource source = TextSource::Json(item.Position());
        FieldValue key(state.allocator);
        auto parsed =
            ParseTextScalar(Context(), keyType, value.KeyAt(index), source, text.View(), key);
        if (!parsed) {
            result = Result<void>::Failure(parsed.Error());
            break;
        }

        if (!parsed.Value()) {
            ok = false;
            continue;
        }

        auto added = keys.Add(Context(), keyType, key);
        if (!added) {
            result = Result<void>::Failure(added.Error());
            break;
        }

        if (!added.Value()) {
            ok = false;
            result = detail::Diagnose(state, TextDiagnosticCode::DuplicateKey, source, text.View(),
                                      "duplicate map key");
            continue;
        }

        if (structValue || instancedValue || merge) {
            result = path.SetKey(state.options.names, state.allocator, key);
            if (!result) {
                break;
            }

            if (instancedValue) {
                result = ContentAt(entrySlot, item);
            } else if (!structValue) {
                result = ScalarAt(entrySlot, item);
            } else if (merge) {
                // 있던 항목은 멤버 병합, 없던 항목은 기본값 뒤 멤버 병합이다. 있는지는 준비
                // 상태(같은 import의 앞 대입이 바꾼 상자)로 본다(리플렉션 B9i 리뷰 반영).
                auto present = detail::PreparedContains(state, path.View());
                if (!present) {
                    result = Result<void>::Failure(present.Error());
                } else {
                    result = present.Value()
                                 ? Members(SchemaScope{nullptr, slot.structView}, slot.flags, item)
                                 : StructAt(entrySlot, item);
                }
            } else {
                result = StructAt(entrySlot, item);
            }

            path.ClearSelector();
            continue;
        }

        FieldValue entry(state.allocator);
        auto read = Scalar(valueType, item, text.View(), entry);
        if (!read) {
            result = Result<void>::Failure(read.Error());
            break;
        }

        if (!read.Value()) {
            ok = false;
            continue;
        }

        result = entries.elements.TryPushBack(Move(key));
        if (result) {
            result = entries.values.TryPushBack(Move(entry));
        }
    }

    --depth;
    if (!result) {
        return result;
    }

    if (!ok) {
        state.failed = true;
        return Result<void>::Success();
    }

    if (structValue || instancedValue || merge || Stopped()) {
        return Result<void>::Success();
    }

    entries.shape = TextValueShape::Entries;
    return Assign(AssignmentKind::Set, slot, value, &entries);
}

// JSON 값 하나를 type의 단일 값으로 읽는다(10.4절 JSON 열). false면 진단을 남겼다.
Result<bool> Importer::Scalar(const TextScalarType& type, JsonValue value, StringView pathText,
                              FieldValue& out) noexcept {
    const TextSource source = TextSource::Json(value.Position());
    const ValueKind kind = type.type.kind;
    StringView message;
    if (kind == ValueKind::Text) {
        return TextAt(value, pathText, out);
    }

    if (kind == ValueKind::Bool) {
        if (value.IsBool()) {
            out.kind = ValueKind::Bool;
            out.boolean = value.GetBool();
            out.present = true;
            return Result<bool>::Success(true);
        }

        message = "expected true or false";
    } else if (IsNumberKind(kind)) {
        const bool real = kind == ValueKind::Float32 || kind == ValueKind::Float64;
        if (value.IsNumber()) {
            // JSON5 문서의 비유한 수(토큰 "NaN"·"Infinity"·"-Infinity" — Core Json.h)는 실수
            // 필드에서 텍스트 표기 nan·inf·-inf와 같다(사람이 고치는 설정 파일 —
            // ConfigSystem 4.1절).
            StringView number = value.RawNumber();
            if (real) {
                number = number == "NaN"         ? StringView("nan")
                         : number == "Infinity"  ? StringView("inf")
                         : number == "-Infinity" ? StringView("-inf")
                                                 : number;
            }

            return ParseTextScalar(Context(), type, number, source, pathText, out);
        }

        if (real && value.IsString() && detail::IsNonFiniteText(value.GetString())) {
            return ParseTextScalar(Context(), type, value.GetString(), source, pathText, out);
        }

        message = real ? "expected a number (or \"nan\", \"inf\", \"-inf\")" : "expected a number";
    } else if (kind == ValueKind::Enum && type.enumSchema &&
               HasFlag(type.enumSchema->flags, EnumFlags::Flags)) {
        if (value.IsArray()) {
            return FlagNames(type, value, pathText, out);
        }

        message = "expected an array of enumerator names";
    } else if (IsNullableKind(kind)) {
        if (value.IsNull()) {
            return ParseTextScalar(Context(), type, "none", source, pathText, out);
        }

        if (value.IsString()) {
            return ParseTextScalar(Context(), type, value.GetString(), source, pathText, out);
        }

        message = "expected a string or null";
    } else {
        if (value.IsString()) {
            return ParseTextScalar(Context(), type, value.GetString(), source, pathText, out);
        }

        message = kind == ValueKind::Enum ? "expected an enumerator name" : "expected a string";
    }

    return detail::Report(Context(), TextDiagnosticCode::InvalidValue, source, pathText, message);
}

// Text 값(리플렉션 B9l — 10.4절 JSON 열)을 읽는다: null은 비어 있음, 문자열은 Invariant
// 원문(명령행과 같은 해석 — 빈 문자열은 비어 있음), 객체는 정확히 키 셋 `{"id": "<TextId>",
// "revision": <u64>, "source": "<fallback>"}`의 Localized이거나 정확히 키 둘 `{"key": "<코드 문구
// 키>", "source": "<저장 당시 원문>"}`의 코드 문구(CodeLiteral — Docs/Design/Localization 4.9절)다.
// 코드 문구는 키로 지금 원문을 찾는다(Text::CodeLiteral). 그 밖의 모양·모르는 키·빠진 키·id
// 0·revision 0·잘못된 원문은 InvalidValue 진단이다. 노드는 out의 allocator로 만든다.
Result<bool> Importer::TextAt(JsonValue value, StringView pathText, FieldValue& out) noexcept {
    const TextSource source = TextSource::Json(value.Position());
    const TextScalarType type{ValueType{ValueKind::Text, {}}, nullptr};
    if (value.IsString()) {
        return ParseTextScalar(Context(), type, value.GetString(), source, pathText, out);
    }

    if (value.IsNull()) {
        return ParseTextScalar(Context(), type, StringView(), source, pathText, out);
    }

    if (!value.IsObject()) {
        return detail::Report(Context(), TextDiagnosticCode::InvalidValue, source, pathText,
                              "expected a string, null or a localized text object");
    }

    const JsonValue code = value.Find(detail::TextKeyKey);
    if (code.IsValid()) {
        return CodeTextAt(value, code, pathText, out);
    }

    const JsonValue id = value.Find(detail::TextIdKey);
    const JsonValue revision = value.Find(detail::TextRevisionKey);
    const JsonValue text = value.Find(detail::TextSourceKey);
    if (value.Size() != 3 || !id.IsValid() || !id.IsString() || !revision.IsValid() ||
        !revision.IsNumber() || !text.IsValid() || !text.IsString()) {
        return detail::Report(Context(), TextDiagnosticCode::InvalidValue, source, pathText,
                              "expected exactly \"id\", \"revision\" and \"source\"");
    }

    if (auto started = Context().Start(); !started) {
        return Result<bool>::Failure(started.Error());
    }

    if (auto charged =
            Context().ChargeInput(id.GetString().ByteCount() + text.GetString().ByteCount());
        !charged) {
        return Result<bool>::Failure(charged.Error());
    }

    auto parsedId = ParseScalarText(ValueType{ValueKind::Guid, {}}, nullptr, id.GetString());
    auto parsedRevision = revision.TryGetUInt64();
    if (!parsedId || !parsedRevision) {
        return detail::Report(Context(), TextDiagnosticCode::InvalidValue, source, pathText,
                              "invalid localized text id or revision");
    }

    auto made = Text::Localized(parsedId.Value().guid, parsedRevision.Value(), text.GetString());
    if (!made) {
        if (made.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(made.Error());
        }

        return detail::Report(Context(), TextDiagnosticCode::InvalidValue, source, pathText,
                              "invalid localized text (zero id or revision, bad or long source)");
    }

    out.kind = ValueKind::Text;
    out.present = true;
    out.text = Move(made.Value());
    return Result<bool>::Success(true);
}

// 코드 문구 객체 `{"key": ..., "source": ...}`를 읽는다(TextAt이 "key"를 보고 부른다).
Result<bool> Importer::CodeTextAt(JsonValue value, JsonValue key, StringView pathText,
                                  FieldValue& out) noexcept {
    const TextSource source = TextSource::Json(value.Position());
    const JsonValue text = value.Find(detail::TextSourceKey);
    if (value.Size() != 2 || !key.IsString() || !text.IsValid() || !text.IsString()) {
        return detail::Report(Context(), TextDiagnosticCode::InvalidValue, source, pathText,
                              "expected exactly \"key\" and \"source\"");
    }

    if (auto started = Context().Start(); !started) {
        return Result<bool>::Failure(started.Error());
    }

    if (auto charged =
            Context().ChargeInput(key.GetString().ByteCount() + text.GetString().ByteCount());
        !charged) {
        return Result<bool>::Failure(charged.Error());
    }

    auto made = Text::CodeLiteral(key.GetString(), text.GetString());
    if (!made) {
        if (made.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(made.Error());
        }

        return detail::Report(Context(), TextDiagnosticCode::InvalidValue, source, pathText,
                              "invalid code text (bad key, or bad or long source)");
    }

    out.kind = ValueKind::Text;
    out.present = true;
    out.text = Move(made.Value());
    return Result<bool>::Success(true);
}

// Flags enum의 이름 배열을 읽는다(명령행 표기 `A+B`로 이어 같은 해석을 쓴다 — 빈 배열은 0).
Result<bool> Importer::FlagNames(const TextScalarType& type, JsonValue value, StringView pathText,
                                 FieldValue& out) noexcept {
    const TextSource source = TextSource::Json(value.Position());
    if (value.Size() > Context().Options().maxElements) {
        return detail::Report(Context(), TextDiagnosticCode::OutOfRange, source, pathText,
                              "too many elements");
    }

    if (auto entered = Enter(); !entered) {
        return Result<bool>::Failure(entered.Error());
    }

    StringBuilder<128> joined(state.allocator);
    Result<bool> result = Result<bool>::Success(true);
    for (usize index = 0; index < value.Size(); ++index) {
        const JsonValue name = value.At(index);
        const StringView text = name.IsString() ? name.GetString() : StringView();
        bool valid = !text.IsEmpty();
        for (usize at = 0; valid && at < text.ByteCount(); ++at) {
            valid = text.Data()[at] != '+' && text.Data()[at] != '|';
        }

        if (!valid) {
            result = detail::Report(Context(), TextDiagnosticCode::InvalidValue,
                                    TextSource::Json(name.Position()), pathText,
                                    "expected an enumerator name");
            break;
        }

        // 입력 byte는 이름 문자열만 센다(이어 붙이는 `+`는 입력이 아니다 — 리플렉션 B9i 리뷰 반영).
        Result<void> appended = Context().ChargeInput(text.ByteCount());
        if (appended && index != 0) {
            appended = joined.TryAppend("+");
        }

        if (appended) {
            appended = joined.TryAppend(text);
        }

        if (!appended) {
            result = Result<bool>::Failure(appended.Error());
            break;
        }
    }

    --depth;
    if (!result || !result.Value()) {
        return result;
    }

    detail::ScalarFailure failure;
    auto parsed = detail::ParseScalarCore(Context(), type, joined.View(), out, failure);
    if (!parsed || parsed.Value()) {
        return parsed;
    }

    return detail::Report(Context(), failure.code, source, pathText, failure.message);
}

Result<void> Importer::Assign(AssignmentKind kind, const TextSlot& slot, JsonValue at,
                              TextValue* value) noexcept {
    if (Stopped()) {
        return Result<void>::Success();
    }

    // 대입 하나마다 작업량 1 byte를 청구한다: 문자열 byte가 없는 값(`{}`·bool·null·struct 원소의
    // 펼침)도 maxInputBytes 안에서 세어 작은 입력이 큰 작업을 만들지 않게 한다(리플렉션 B9i 리뷰
    // 반영).
    if (auto charged = Context().ChargeInput(1); !charged) {
        return charged;
    }

    String text(state.allocator);
    if (auto made = PathText(text); !made) {
        return made;
    }

    const TextAssignment assignment{kind, text.View(), StringView(), 0};
    return detail::ProcessResolvedAssignment(state, assignment, TextSource::Json(at.Position()),
                                             path.View(), slot, value);
}

} // namespace

Result<PreparedAssignments> ImportJson(JsonValue root, const AssignmentTarget& target,
                                       const TextCodecOptions& options,
                                       TextDiagnostics& diagnostics) noexcept {
    using ImportResult = Result<PreparedAssignments>;
    if (!root.IsValid()) {
        return ImportResult::Failure(ErrorCode::InvalidArgument);
    }

    // 입력을 받지 않는 용도(Report)는 맨 앞에서 거부한다.
    if (auto excluded = TextInputExcludedFlags(options.use); !excluded) {
        return ImportResult::Failure(excluded.Error());
    }

    auto begun = detail::BeginAssignments(target, options, diagnostics);
    if (!begun) {
        return ImportResult::Failure(begun.Error());
    }

    detail::AssignmentState& state = *begun.Value();
    Importer importer{state, JsonPathBuilder(state.allocator)};
    const TypeLease& type = state.lease;
    const SchemaScope scope = type.Kind() == TypeKind::Struct ? SchemaScope{nullptr, type.Struct()}
                                                              : SchemaScope{&type, StructView{}};
    if (auto read = importer.Members(scope, 0, root); !read) {
        return ImportResult::Failure(read.Error());
    }

    if (auto checked = detail::CheckReadOnlyUnits(state); !checked) {
        return ImportResult::Failure(checked.Error());
    }

    if (state.failed) {
        return ImportResult::Failure(ErrorCode::InvalidArgument);
    }

    return ImportResult::Success(detail::AssignmentAccess::Wrap(Move(begun.Value())));
}

} // namespace rocks::reflection_text

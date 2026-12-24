#include "TextJsonInternal.h"

#include <Core/Math/MathUtility.h>
#include <Object/ConstructionContext.h>
#include <Object/FieldValueWire.h>
#include <Object/ValueText.h>

// JSON export다(리플렉션 B9i4 — ReflectionText/TextJson.h의 ExportJson). 대상의 스키마를 따라
// 경로를 만들며 단일 값은 PathRead, 배열은 PathCount와 원소 경로, Map·Set은 PathReadKeys와 key
// 경로로 읽어 쓴다.
namespace rocks::reflection_text {

namespace detail {

Result<void> JsonPathBuilder::SetKey(NamePool* names, Allocator& allocator,
                                     const FieldValue& key) noexcept {
    ClearSelector();
    Array<uint8> wire(allocator);
    if (auto made = AppendValuePathKey(names, allocator, key, wire); !made) {
        return made;
    }

    if (auto reserved = keys_.TryReserve(keys_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto pushed = wires_.TryPushBack(Move(wire)); !pushed) {
        return pushed;
    }

    // 용량을 먼저 잡았으므로 실패하지 않는다. wire는 옮겨도 버퍼가 그대로라 view가 유효하다.
    const Array<uint8>& stored = wires_[wires_.Size() - 1];
    [[maybe_unused]] auto pushed = keys_.TryPushBack(PathKey{key.kind, stored.View()});
    PathStep& last = steps_[count_ - 1];
    last.selector = PathSelector::Key;
    last.index = static_cast<uint32>(keys_.Size() - 1);
    return Result<void>::Success();
}

Result<void> JsonPathBuilder::Assign(PropertyPath path, Allocator& allocator) noexcept {
    count_ = 0;
    keys_.Clear();
    wires_.Clear();
    if (path.steps.Size() > MaxPropertyPathSteps) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = keys_.TryReserve(path.keys.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < path.keys.Size(); ++index) {
        Array<uint8> wire(allocator);
        Result<void> copied = wire.TryAppend(path.keys[index].wire);
        if (copied) {
            copied = wires_.TryPushBack(Move(wire));
        }

        if (!copied) {
            wires_.Clear();
            return copied;
        }
    }

    // wire는 옮겨도 버퍼가 그대로라 view가 유효하다(용량은 위에서 잡았다).
    for (usize index = 0; index < path.keys.Size(); ++index) {
        (void)keys_.TryPushBack(PathKey{path.keys[index].kind, wires_[index].View()});
    }

    for (usize index = 0; index < path.steps.Size(); ++index) {
        steps_[index] = path.steps[index];
    }

    count_ = path.steps.Size();
    return Result<void>::Success();
}

Result<TypeLease> ReadTargetRoot(const AssignmentTarget& target, PathTarget& root) noexcept {
    root = PathTarget(target.Handle());
    switch (target.GetKind()) {
    case AssignmentTarget::Kind::Live:
        return target.Registry().AcquireType(target.Access(), target.Handle());
    case AssignmentTarget::Kind::Staged:
        root = PathTarget::Staged(*target.Transaction(), target.Handle());
        return target.Transaction()->AcquireType(target.Handle());
    case AssignmentTarget::Kind::Value:
        break;
    }

    const TypeLease* type = target.StructType();
    if (!type || !type->IsValid() || type->Kind() != TypeKind::Struct || !target.Storage()) {
        return Result<TypeLease>::Failure(ErrorCode::InvalidArgument);
    }

    root = PathTarget::Value(*type, type->Struct(), target.Storage(), target.ValueAllocator());
    return type->Clone();
}

} // namespace detail

namespace {

using detail::FieldSlot;
using detail::JsonPathBuilder;
using detail::PartSlot;
using detail::SchemaScope;

// 대상 하나의 JSON 쓰기다.
struct Exporter {
    TextCodecContext& context;
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    PathTarget root;
    JsonWriter& writer;
    Allocator& allocator;
    JsonPathBuilder path;

    Result<void> WriteStruct(const SchemaScope& scope, uint32 flags) noexcept;
    Result<void> WriteInstanced(uint32 flags) noexcept;
    Result<void> WriteBag(uint32 flags) noexcept;
    Result<void> WriteBagDesc(const PropertyBagPropertyDesc& desc) noexcept;
    Result<void> WriteBagKind(StringView typeKey, StringView objectKey,
                              PropertyBagPropertyType type, TypeId id) noexcept;
    Result<void> WriteBagMember(StringView key, StringView value) noexcept;
    Result<void> WriteField(const SchemaScope& scope, usize index, uint32 flags) noexcept;
    Result<void> WriteValue(const TextSlot& slot) noexcept;
    Result<void> WriteArray(const TextSlot& slot) noexcept;
    Result<void> WriteKeyed(const TextSlot& slot) noexcept;
    Result<void> WriteRead(const TextScalarType& type) noexcept;
    Result<void> WriteScalar(const TextScalarType& type, const FieldValue& value) noexcept;
    Result<void> WriteText(const Text& value) noexcept;
};

// Text 값(리플렉션 B9l — 10.4절 JSON 열)은 비어 있으면 null, Invariant면 원문 문자열, Localized면
// `{"id": "<TextId>", "revision": <sourceRevision>, "source": "<fallback>"}`, 코드 문구(CodeLiteral
// — Docs/Design/Localization 4.9절)면 `{"key": "<키>", "source": "<지금 원문>"}`이다.
// Format·Integer 이력은 Unsupported다(JSON 표기가 없다 — Docs/Design/Localization 11.3절).
Result<void> Exporter::WriteText(const Text& value) noexcept {
    TextPersistentView view;
    if (auto got = value.TryGetPersistentForm(view); !got) {
        return got;
    }

    if (view.form == TextPersistentForm::Empty) {
        return writer.Null();
    }

    if (view.form == TextPersistentForm::Invariant) {
        return writer.String(view.source);
    }

    if (view.form == TextPersistentForm::CodeLiteral) {
        Result<void> code = writer.BeginObject();
        if (code) {
            code = writer.Key(detail::TextKeyKey);
        }

        if (code) {
            code = writer.String(view.key);
        }

        if (code) {
            code = writer.Key(detail::TextSourceKey);
        }

        if (code) {
            code = writer.String(view.source);
        }

        if (!code) {
            return code;
        }

        return writer.EndObject();
    }

    StringBuilder<64> id(allocator);
    if (auto formatted = id.TryAppendFormat("{}", view.id); !formatted) {
        return formatted;
    }

    Result<void> written = writer.BeginObject();
    if (written) {
        written = writer.Key(detail::TextIdKey);
    }

    if (written) {
        written = writer.String(id.View());
    }

    if (written) {
        written = writer.Key(detail::TextRevisionKey);
    }

    if (written) {
        written = writer.UInt64(view.sourceRevision);
    }

    if (written) {
        written = writer.Key(detail::TextSourceKey);
    }

    if (written) {
        written = writer.String(view.source);
    }

    if (!written) {
        return written;
    }

    return writer.EndObject();
}

Result<void> Exporter::WriteStruct(const SchemaScope& scope, uint32 flags) noexcept {
    if (auto begun = writer.BeginObject(); !begun) {
        return begun;
    }

    const auto& fields = scope.Schema().fields;
    for (usize index = 0; index < fields.Size(); ++index) {
        if (auto written = WriteField(scope, index, flags); !written) {
            return written;
        }
    }

    return writer.EndObject();
}

// InstancedStruct 값(리플렉션 B9j — Docs/Design/ReflectionExtensions.ko.md 10.4절)은 비어 있으면
// null, 아니면 `{"_structType": "<타입 도구 이름>", 멤버...}`다(멤버는 지금 담긴 struct의 경로로
// 읽는다). 도구 이름이 없는 struct(수동 등록)는 Unsupported다.
Result<void> Exporter::WriteInstanced(uint32 flags) noexcept {
    auto type = PathReadInstancedType(registry, access, root, path.View());
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (!type.Value().IsValid()) {
        return writer.Null();
    }

    const Span<const char> name = type.Value().Schema().toolName;
    if (name.Size() == 0) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (auto begun = writer.BeginObject(); !begun) {
        return begun;
    }

    if (auto keyed = writer.Key(detail::InstancedTypeKey); !keyed) {
        return keyed;
    }

    if (auto named = writer.String(StringView(name.Data(), name.Size())); !named) {
        return named;
    }

    const SchemaScope scope{nullptr, type.Value().Struct()};
    const auto& fields = scope.Schema().fields;
    for (usize index = 0; index < fields.Size(); ++index) {
        if (auto written = WriteField(scope, index, flags); !written) {
            return written;
        }
    }

    return writer.EndObject();
}

Result<void> Exporter::WriteField(const SchemaScope& scope, usize index, uint32 flags) noexcept {
    const TextSlot slot = FieldSlot(scope, index, flags);
    // 용도의 출력 제외 플래그가 경로의 어느 단계에 있으면 그 필드를 통째로 뺀다(10.1절).
    if (IsTextOutputExcluded(context.Options().use, context.Options().JudgedFlags(slot.flags))) {
        return Result<void>::Success();
    }

    // 이벤트 필드는 값이 아니라 텍스트 표기가 없다 — 통째로 뺀다(Docs/Design/EventReflection.ko.md
    // 3.1절).
    if (IsEventField(*slot.field)) {
        return Result<void>::Success();
    }

    if (detail::HasNoJsonForm(*slot.field)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (!path.Push(slot.field->id)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    detail::GetterFieldScope getter(registry.ObjectAllocator());
    if (auto entered = getter.Enter(registry, access, root, scope, index, path.View()); !entered) {
        path.Pop();
        return entered;
    }

    Result<void> written = writer.Key(detail::FieldToolName(*slot.field));
    if (written) {
        written = WriteValue(slot);
    }

    path.Pop();
    return written;
}

// PropertyBag 값(리플렉션 B9n3b — Docs/Design/ReflectionExtensions.ko.md 28.5절)은 비어 있으면
// null, 아니면 `{"descs": [서술...], "values": {배치 struct 멤버...}}`다. 서술 객체는
// id·name·type과 해당할 때만 typeObject·container·keyType·keyTypeObject를 쓴다(형식 단어·대상
// 텍스트는 명령행과 같다).
Result<void> Exporter::WriteBag(uint32 flags) noexcept {
    Array<PropertyBagPropertyDesc> descs(allocator);
    if (auto read = PathReadPropertyBagDescs(registry, access, root, path.View(), descs); !read) {
        return read;
    }

    if (descs.IsEmpty()) {
        return writer.Null();
    }

    auto type = PathReadInstancedType(registry, access, root, path.View());
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (auto begun = writer.BeginObject(); !begun) {
        return begun;
    }

    if (auto keyed = writer.Key(detail::BagDescsKey); !keyed) {
        return keyed;
    }

    if (auto begun = writer.BeginArray(); !begun) {
        return begun;
    }

    for (const PropertyBagPropertyDesc& desc : descs) {
        if (auto written = WriteBagDesc(desc); !written) {
            return written;
        }
    }

    if (auto ended = writer.EndArray(); !ended) {
        return ended;
    }

    if (auto keyed = writer.Key(detail::BagValuesKey); !keyed) {
        return keyed;
    }

    if (auto written = WriteStruct(SchemaScope{nullptr, type.Value().Struct()}, flags); !written) {
        return written;
    }

    return writer.EndObject();
}

// 서술 객체 하나다.
Result<void> Exporter::WriteBagDesc(const PropertyBagPropertyDesc& desc) noexcept {
    if (auto begun = writer.BeginObject(); !begun) {
        return begun;
    }

    char idText[::rocks::detail::GuidTextBytes];
    const Span<const char> id = ::rocks::detail::FormatGuidText(desc.id, idText);
    if (auto written = WriteBagMember(detail::BagIdKey, StringView(id.Data(), id.Size()));
        !written) {
        return written;
    }

    if (auto written = WriteBagMember(detail::BagNameKey, desc.name.View()); !written) {
        return written;
    }

    if (auto written = WriteBagKind(detail::BagTypeKey, detail::BagTypeObjectKey, desc.valueType,
                                    desc.valueTypeId);
        !written) {
        return written;
    }

    if (desc.container != PropertyBagContainerType::None) {
        const StringView container = detail::BagContainerWord(desc.container);
        if (container.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto written = WriteBagMember(detail::BagContainerKey, container); !written) {
            return written;
        }
    }

    if (desc.container == PropertyBagContainerType::Map) {
        if (auto written = WriteBagKind(detail::BagKeyTypeKey, detail::BagKeyTypeObjectKey,
                                        desc.keyType, desc.keyTypeId);
            !written) {
            return written;
        }
    }

    return writer.EndObject();
}

// 서술 객체의 종류 칸(typeKey)과 대상 칸(objectKey — 대상이 필요한 종류만)이다.
Result<void> Exporter::WriteBagKind(StringView typeKey, StringView objectKey,
                                    PropertyBagPropertyType type, TypeId id) noexcept {
    const StringView word = detail::BagTypeWord(type);
    if (word.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto written = WriteBagMember(typeKey, word); !written) {
        return written;
    }

    if (!detail::BagTypeNeedsObject(type)) {
        return Result<void>::Success();
    }

    String object(allocator);
    if (auto appended = detail::AppendBagObject(context, type, id, object); !appended) {
        return appended;
    }

    return WriteBagMember(objectKey, object.View());
}

Result<void> Exporter::WriteBagMember(StringView key, StringView value) noexcept {
    if (auto keyed = writer.Key(key); !keyed) {
        return keyed;
    }

    return writer.String(value);
}

Result<void> Exporter::WriteValue(const TextSlot& slot) noexcept {
    const FieldSchema& field = *slot.field;
    switch (field.value.kind) {
    case ValueKind::Struct:
        return WriteStruct(SchemaScope{nullptr, slot.structView}, slot.flags);
    case ValueKind::InstancedStruct:
        return WriteInstanced(slot.flags);
    case ValueKind::PropertyBag:
        return WriteBag(slot.flags);
    case ValueKind::Optional:
        if (field.element.kind == ValueKind::Struct) {
            auto set = PathIsOptionalSet(registry, access, root, path.View());
            if (!set) {
                return Result<void>::Failure(set.Error());
            }

            return set.Value() ? WriteStruct(SchemaScope{nullptr, slot.structView}, slot.flags)
                               : writer.Null();
        }

        return WriteRead(SlotValueType(slot));
    case ValueKind::Array:
    case ValueKind::StaticArray:
        return WriteArray(slot);
    case ValueKind::Map:
    case ValueKind::Set:
        return WriteKeyed(slot);
    default:
        return WriteRead(SlotValueType(slot));
    }
}

Result<void> Exporter::WriteArray(const TextSlot& slot) noexcept {
    const FieldSchema& field = *slot.field;
    usize count = field.maxElements;
    if (field.value.kind == ValueKind::Array) {
        auto counted = PathCount(registry, access, root, path.View());
        if (!counted) {
            return Result<void>::Failure(counted.Error());
        }

        count = counted.Value();
    }

    // 바이트 배열은 Base64 문자열 하나다(Docs/Design/CurveData/README.ko.md D18 — 명령행과 같은
    // 텍스트).
    if (::rocks::detail::IsByteArrayField(field)) {
        Array<uint8> bytes(allocator);
        if (auto reserved = bytes.TryReserve(count); !reserved) {
            return reserved;
        }

        FieldValue value(allocator);
        for (usize index = 0; index < count; ++index) {
            path.SetIndex(static_cast<uint32>(index));
            auto read = PathRead(registry, access, root, path.View(), value);
            path.ClearSelector();
            if (!read) {
                return read;
            }

            if (auto pushed = bytes.TryPushBack(static_cast<uint8>(value.unsignedInteger));
                !pushed) {
                return pushed;
            }
        }

        String text(allocator);
        if (auto encoded = detail::AppendByteText(allocator, bytes.View(), text); !encoded) {
            return encoded;
        }

        return writer.String(text.View());
    }

    if (auto begun = writer.BeginArray(); !begun) {
        return begun;
    }

    const bool structElement = field.element.kind == ValueKind::Struct;
    for (usize index = 0; index < count; ++index) {
        path.SetIndex(static_cast<uint32>(index));
        auto written =
            structElement ? WriteStruct(SchemaScope{nullptr, slot.structView}, slot.flags)
            : field.element.kind == ValueKind::InstancedStruct ? WriteInstanced(slot.flags)
            : field.element.kind == ValueKind::PropertyBag     ? WriteBag(slot.flags)
                                                               : WriteRead(SlotValueType(slot));
        if (!written) {
            path.ClearSelector();
            return written;
        }
    }

    path.ClearSelector();
    return writer.EndArray();
}

Result<void> Exporter::WriteKeyed(const TextSlot& slot) noexcept {
    const FieldSchema& field = *slot.field;
    Array<FieldValue> keys(allocator);
    if (auto read = PathReadKeys(registry, access, root, path.View(), keys); !read) {
        return read;
    }

    const bool set = field.value.kind == ValueKind::Set;
    const TextScalarType keyType = SlotKeyType(slot);
    if (set) {
        if (auto begun = writer.BeginArray(); !begun) {
            return begun;
        }

        for (usize index = 0; index < keys.Size(); ++index) {
            if (auto written = WriteScalar(keyType, keys[index]); !written) {
                return written;
            }
        }

        return writer.EndArray();
    }

    if (auto begun = writer.BeginObject(); !begun) {
        return begun;
    }

    const bool structValue = field.element.kind == ValueKind::Struct;
    StringBuilder<128> text(allocator);
    for (usize index = 0; index < keys.Size(); ++index) {
        text.Clear();
        if (auto formatted = FormatTextScalar(context, keyType, keys[index], text); !formatted) {
            return formatted;
        }

        if (auto keyed = writer.Key(text.View()); !keyed) {
            return keyed;
        }

        if (auto selected = path.SetKey(context.Options().names, allocator, keys[index]);
            !selected) {
            return selected;
        }

        auto written =
            structValue ? WriteStruct(SchemaScope{nullptr, slot.structView}, slot.flags)
            : field.element.kind == ValueKind::InstancedStruct ? WriteInstanced(slot.flags)
            : field.element.kind == ValueKind::PropertyBag     ? WriteBag(slot.flags)
                                                               : WriteRead(SlotValueType(slot));
        path.ClearSelector();
        if (!written) {
            return written;
        }
    }

    return writer.EndObject();
}

Result<void> Exporter::WriteRead(const TextScalarType& type) noexcept {
    FieldValue value(allocator);
    if (auto read = PathRead(registry, access, root, path.View(), value); !read) {
        return read;
    }

    // unset Optional은 null이다.
    if (!value.present) {
        return writer.Null();
    }

    return WriteScalar(type, value);
}

Result<void> Exporter::WriteScalar(const TextScalarType& type, const FieldValue& value) noexcept {
    switch (value.kind) {
    case ValueKind::Bool:
        return writer.Bool(value.boolean);
    case ValueKind::Int8:
    case ValueKind::Int16:
    case ValueKind::Int32:
    case ValueKind::Int64:
        return writer.Int64(value.signedInteger);
    case ValueKind::UInt8:
    case ValueKind::UInt16:
    case ValueKind::UInt32:
    case ValueKind::UInt64:
        return writer.UInt64(value.unsignedInteger);
    case ValueKind::Float32:
        if (math::IsFinite(value.float32)) {
            return writer.Float(value.float32);
        }

        break;
    case ValueKind::Float64:
        if (math::IsFinite(value.float64)) {
            return writer.Double(value.float64);
        }

        break;
    case ValueKind::ObjectReference:
    case ValueKind::WeakObjectReference:
        if (value.reference.IsNull()) {
            return writer.Null();
        }

        break;
    case ValueKind::SoftObjectReference:
        if (value.guid == Guid{} && value.string.View().IsEmpty()) {
            return writer.Null();
        }

        break;
    case ValueKind::ClassReference:
        if (value.guid == Guid{}) {
            return writer.Null();
        }

        break;
    case ValueKind::Text:
        return WriteText(value.text);
    default:
        break;
    }

    StringBuilder<128> text(allocator);
    if (auto formatted = FormatTextScalar(context, type, value, text); !formatted) {
        return formatted;
    }

    const bool flags = value.kind == ValueKind::Enum && type.enumSchema &&
                       HasFlag(type.enumSchema->flags, EnumFlags::Flags);
    if (!flags) {
        return writer.String(text.View());
    }

    // Flags enum은 이름 배열이다(명령행 표기 `A+B`를 나눈다 — 0은 빈 배열).
    if (auto begun = writer.BeginArray(); !begun) {
        return begun;
    }

    const StringView joined = text.View();
    usize start = 0;
    for (usize at = 0; at <= joined.ByteCount() && !joined.IsEmpty(); ++at) {
        if (at != joined.ByteCount() && joined.Data()[at] != '+') {
            continue;
        }

        if (auto written = writer.String(StringView(joined.Data() + start, at - start)); !written) {
            return written;
        }

        start = at + 1;
    }

    return writer.EndArray();
}

} // namespace

Result<void> ExportJson(const AssignmentTarget& target, JsonWriter& writer,
                        const TextCodecOptions& options) noexcept {
    ObjectRegistry& registry = target.Registry();
    TextCodecOptions effective = options;
    if (!effective.names) {
        effective.names = registry.Names();
    } else if (effective.names != registry.Names()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = target.ValueAllocator();
    // export는 진단을 남기지 않는다(값 쓰기 실패는 호출 오류다) — 문맥이 요구하는 빈 모음이다.
    TextDiagnostics diagnostics(allocator);
    TextCodecContext context(registry.Types(), effective, diagnostics, allocator);
    if (auto started = context.Start(); !started) {
        return started;
    }

    const ObjectAccessContext& access = target.Access();
    PathTarget root = PathTarget(target.Handle());
    auto lease = detail::ReadTargetRoot(target, root);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    Exporter exporter{
        context, registry, access, root, writer, allocator, JsonPathBuilder(allocator)};
    const TypeLease& type = lease.Value();
    const SchemaScope scope = type.Kind() == TypeKind::Struct ? SchemaScope{nullptr, type.Struct()}
                                                              : SchemaScope{&type, StructView{}};
    return exporter.WriteStruct(scope, 0);
}

} // namespace rocks::reflection_text

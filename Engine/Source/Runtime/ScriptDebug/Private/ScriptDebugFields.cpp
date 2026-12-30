#include "ScriptDebugFields.h"

#include <Localization/TextContext.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <Object/ObjectRegistry.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeRegistry.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/ScriptValueNames.h>
#include <Tags/Tag.generated.h>

namespace rocks::script_debug_detail {

namespace {

// 한 줄 표기에 적는 멤버 수다(SparksVm의 표기와 같다).
constexpr usize PreviewMembers = 8;

StringView ToView(Span<const char> text) noexcept {
    return StringView(text.Data(), text.Size());
}

// 언어의 수학 타입으로 보이는 Core 타입이다(없으면 빈 글자). SparksBinding의 MathMirrors와 같다.
StringView MathTypeName(TypeId type) noexcept {
    const struct {
        TypeId id;
        StringView name;
    } names[] = {{TypeIdOf<Vec2>(), "vec2"},
                 {TypeIdOf<Vec2d>(), "vec2"},
                 {TypeIdOf<Vec3>(), "vec3"},
                 {TypeIdOf<Vec3d>(), "vec3"},
                 {TypeIdOf<Vec4>(), "vec4"},
                 {TypeIdOf<Vec4d>(), "vec4"},
                 {TypeIdOf<Quat>(), "quat"},
                 {TypeIdOf<Quatd>(), "quat"},
                 {TypeIdOf<Rotator<float>>(), "Rotator"},
                 {TypeIdOf<Rotator<double>>(), "Rotator"},
                 {TypeIdOf<Transform>(), "Transform"},
                 {TypeIdOf<Transform3f>(), "Transform"},
                 {TypeIdOf<Transform3d>(), "Transform"},
                 {TypeIdOf<LinearColor>(), "Color"}};
    for (const auto& entry : names) {
        if (entry.id == type) {
            return entry.name;
        }
    }

    return {};
}

// 경로 문법의 따옴표 key 안에서 이스케이프로 적는 글자의 표기다(그대로 적는 글자는 빈 글자).
StringView KeyEscape(char character) noexcept {
    switch (character) {
    case '"':
        return "\\\"";
    case '\\':
        return "\\\\";
    case '\n':
        return "\\n";
    case '\r':
        return "\\r";
    case '\t':
        return "\\t";
    default:
        return {};
    }
}

} // namespace

FieldCollector::FieldCollector(ScriptDebugObjects& objects, ScriptRuntime& runtime,
                               const reflection_text::TextCodecOptions& options, StringView within,
                               uint32 first, uint32 count, Array<ScriptDebugField>& out) noexcept
    : objects_(objects), runtime_(runtime), registry_(runtime.Host().Registry()), within_(within),
      first_(first), count_(count), out_(out), diagnostics_(objects.allocator_),
      context_(registry_.Types(), options, diagnostics_, objects.allocator_),
      levels_(objects.allocator_), name_(objects.allocator_), content_(objects.allocator_),
      text_(objects.allocator_) {
}

Result<void> FieldCollector::Finish(const Result<void>& visited) noexcept {
    if (failed_ || (!visited && visited.Error() == ErrorCode::OutOfMemory)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (visited) {
        return Result<void>::Success();
    }

    if (!open_) {
        ScriptDebugField field(objects_.allocator_);
        if (auto named = field.name.TryAssign("(unreadable)"); !named) {
            return named;
        }

        if (auto pushed = out_.TryPushBack(Move(field)); !pushed) {
            return pushed;
        }
    }

    text_.Clear();
    text_.AppendFormat("<unreadable: {}>", ErrorCodeName(visited.Error()));
    out_[out_.Size() - 1].expandable = false;
    return FinishChild();
}

FieldCollector::Use FieldCollector::Choose(Level& parent) noexcept {
    const usize index = parent.next++;
    if (!parent.named) {
        types_ = Types{};
        types_.value = parent.types.element;
    }

    switch (parent.mode) {
    case Mode::Walk: {
        if (parent.types.value.kind != ValueKind::Map && !parent.named) {
            name_.Clear();
            name_.AppendFormat("[{}]", index);
        }

        // 잘린 이름으로 견주지 않는다.
        if (!name_.Status()) {
            failed_ = true;
            return Use::Nothing;
        }

        const StringView name = name_.View();
        const bool dotted = parent.path != 0 && name.Data()[0] != '[';
        const usize end = parent.path + (dotted ? 1 : 0) + name.ByteCount();
        if (within_.ByteCount() < end ||
            within_.SliceBytes(end - name.ByteCount(), name.ByteCount()) != name ||
            (dotted && within_.Data()[parent.path] != '.') ||
            (within_.ByteCount() != end && within_.Data()[end] != '.' &&
             within_.Data()[end] != '[')) {
            return Use::Nothing;
        }

        walked_ = end;
        return Use::Pass;
    }
    case Mode::Capture: {
        if (!InRange(index)) {
            return Use::Nothing;
        }

        if (parent.types.value.kind != ValueKind::Map && !parent.named) {
            name_.Clear();
            name_.AppendFormat("[{}]", index);
        }

        StringBuilder<128> type(objects_.allocator_);
        AppendType(types_, type);
        ScriptDebugField field(objects_.allocator_);
        if (!name_.Status() || !type.Status() || !field.name.TryAssign(name_.View()) ||
            !field.type.TryAssign(type.View()) || !out_.TryPushBack(Move(field))) {
            failed_ = true;
            return Use::Nothing;
        }

        text_.Clear();
        open_ = true;
        return Use::Child;
    }
    case Mode::Preview:
        out_[out_.Size() - 1].expandable = true;
        if (index >= PreviewMembers) {
            text_.Append(index == PreviewMembers ? ", …" : "");
            return Use::Nothing;
        }

        if (!name_.Status()) {
            failed_ = true;
            return Use::Nothing;
        }

        text_.Append(index == 0 ? "" : ", ");
        text_.Append(name_.View());
        text_.Append(": ");
        return Use::Member;
    case Mode::Tag:
        return Use::Member;
    case Mode::Skip:
        break;
    }

    return Use::Nothing;
}

bool FieldCollector::WantsValue() noexcept {
    use_ = hiddenField_ ? Use::Nothing : Choose(levels_[levels_.Size() - 1]);
    hiddenField_ = false;
    return use_ != Use::Nothing;
}

Result<void> FieldCollector::Field(StringView name, const FieldSchema& field, uint32) noexcept {
    const Level& parent = levels_[levels_.Size() - 1];
    if (parent.mode == Mode::Skip) {
        return Result<void>::Success();
    }

    if (hidden_ != nullptr && levels_.Size() == 1) {
        const usize index = hidden_->FieldIndex(field.id);
        hiddenField_ = index != TypeLease::NoField && hidden_->IsExternalField(index);
    }

    // 스크립트에서 쓰는 이름처럼 첫 글자를 대문자로 적는다(경로는 대소문자를 가리지 않는다). ASCII
    // 소문자가 아니면 통째로 붙인다(PropertyBag의 이름은 여러 byte 글자로 시작할 수 있다).
    name_.Clear();
    if (!name.IsEmpty() && name.Data()[0] >= 'a' && name.Data()[0] <= 'z') {
        const char upper = static_cast<char>(name.Data()[0] - 'a' + 'A');
        name_.Append(StringView(&upper, 1));
        name_.Append(name.SliceBytes(1, name.ByteCount() - 1));
    } else {
        name_.Append(name);
    }

    types_ = Types{field.value, field.element, field.key};
    return Result<void>::Success();
}

Result<void> FieldCollector::MapKey(const FieldValue& key) noexcept {
    const Level& parent = levels_[levels_.Size() - 1];
    if (parent.mode == Mode::Walk || (parent.mode == Mode::Capture && InRange(parent.next))) {
        AppendKey(parent.types.key, key);
    }

    return Result<void>::Success();
}

Result<void> FieldCollector::Enter(Mode mode, bool named, bool set) noexcept {
    Level level;
    level.mode = mode;
    level.named = named;
    level.set = set;
    level.path = walked_;
    level.types = types_;
    use_ = Use::Nothing;
    return levels_.TryPushBack(level);
}

Result<void> FieldCollector::Leave() noexcept {
    static_cast<void>(levels_.TryPopBack());
    // 모으던 자식에서 나왔다.
    if (open_ && levels_[levels_.Size() - 1].mode == Mode::Capture) {
        return FinishChild();
    }

    return Result<void>::Success();
}

Result<void> FieldCollector::FinishChild() noexcept {
    open_ = false;
    // 값 글자는 연쇄로 붙였다. 잘린 값을 성공으로 내지 않는다.
    if (auto status = text_.Status(); !status) {
        return status;
    }

    return out_[out_.Size() - 1].value.TryAssign(text_.View());
}

Result<void> FieldCollector::BeginStruct() noexcept {
    // 대상 자신이다.
    if (levels_.IsEmpty()) {
        return Enter(within_.IsEmpty() ? Mode::Capture : Mode::Walk, true, false);
    }

    const ValueType type = Single();
    if (use_ == Use::Pass) {
        return Enter(walked_ == within_.ByteCount() ? Mode::Capture : Mode::Walk, true, false);
    }

    if (use_ == Use::Nothing) {
        return Enter(Mode::Skip, true, false);
    }

    if (type.kind == ValueKind::Struct && type.type == TypeIdOf<tags::Tag>()) {
        return Enter(Mode::Tag, true, false);
    }

    if (use_ == Use::Member) {
        text_.Append("{…}");
        return Enter(Mode::Skip, true, false);
    }

    if (type.kind == ValueKind::Struct) {
        AppendTypeName(type.type, TypeKind::Struct, text_);
    } else {
        text_.Append(content_.View());
    }

    text_.Append(" {");
    return Enter(Mode::Preview, true, false);
}

Result<void> FieldCollector::EndStruct() noexcept {
    // 대상 자신이면 순회가 끝났다.
    if (levels_.Size() == 1) {
        levels_.Clear();
        return Result<void>::Success();
    }

    if (levels_[levels_.Size() - 1].mode == Mode::Preview) {
        text_.Append("}");
    }

    return Leave();
}

Result<void> FieldCollector::BeginContainer(usize count, bool set) noexcept {
    if (use_ == Use::Pass) {
        return Enter(walked_ == within_.ByteCount() ? Mode::Capture : Mode::Walk, false, set);
    }

    if (use_ != Use::Nothing) {
        text_.AppendFormat(count == 1 ? "{} item" : "{} items", count);
        if (use_ == Use::Child) {
            out_[out_.Size() - 1].expandable = count != 0;
        }
    }

    return Enter(Mode::Skip, false, set);
}

Result<void> FieldCollector::BeginArray(usize count) noexcept {
    return BeginContainer(count, false);
}

Result<void> FieldCollector::EndArray() noexcept {
    return Leave();
}

Result<void> FieldCollector::BeginSet(usize count) noexcept {
    return BeginContainer(count, true);
}

Result<void> FieldCollector::EndSet() noexcept {
    return Leave();
}

Result<void> FieldCollector::BeginMap(usize count) noexcept {
    return BeginContainer(count, false);
}

Result<void> FieldCollector::EndMap() noexcept {
    return Leave();
}

Result<void> FieldCollector::Value(const FieldValue& value) noexcept {
    Level& level = levels_[levels_.Size() - 1];
    if (level.set && !WantsValue()) {
        return Result<void>::Success();
    }

    if (level.mode == Mode::Tag) {
        const uint64 tag = runtime_.Host().TagNumberOf(value.guid);
        if (value.guid == Guid{}) {
            text_.Append("None");
        } else if (tag == 0 || !runtime_.Host().AppendName(tag, text_)) {
            text_.AppendFormat("<unknown tag {}>", value.guid);
        }

        return Result<void>::Success();
    }

    if (use_ != Use::Child && use_ != Use::Member) {
        return Result<void>::Success();
    }

    AppendValue(Single(), value);
    return use_ == Use::Child ? FinishChild() : Result<void>::Success();
}

Result<void> FieldCollector::Absent() noexcept {
    if (use_ == Use::Child || use_ == Use::Member) {
        text_.Append("null");
    }

    return use_ == Use::Child ? FinishChild() : Result<void>::Success();
}

Result<void> FieldCollector::Bytes(Span<const uint8> bytes) noexcept {
    if (use_ == Use::Child || use_ == Use::Member) {
        text_.AppendFormat(bytes.Size() == 1 ? "{} byte" : "{} bytes", bytes.Size());
    }

    return use_ == Use::Child ? FinishChild() : Result<void>::Success();
}

Result<void> FieldCollector::Instanced(TypeId type, StringView toolName) noexcept {
    content_.Clear();
    if (toolName.IsEmpty() && types_.value.kind != ValueKind::PropertyBag &&
        types_.value.kind != ValueKind::Opaque) {
        AppendTypeName(type, TypeKind::Struct, content_);
    } else {
        content_.Append(toolName.IsEmpty() ? StringView("PropertyBag") : toolName);
    }

    return Result<void>::Success();
}

void FieldCollector::AppendValue(const ValueType& type, const FieldValue& value) noexcept {
    switch (value.kind) {
    case ValueKind::ObjectReference:
    case ValueKind::WeakObjectReference: {
        if (value.reference == ObjectHandle{}) {
            text_.Append("null");
            return;
        }

        ScriptHost& host = runtime_.Host();
        ScriptValueNames(objects_.allocator_, host).AppendObject(value.reference, text_);
        const auto object = host.ToVm(value.reference);
        if (use_ == Use::Child && object && registry_.AcquireType(host.Access(), value.reference)) {
            out_[out_.Size() - 1].object = object.Value();
        }

        return;
    }
    case ValueKind::Text: {
        const TextContextProvider* const provider = DefaultTextContextProvider();
        auto shown = ResolveText(value.text, provider != nullptr ? provider->Acquire()
                                                                 : TextContextSnapshot::Source());
        sparks::VmAppendQuoted(shown ? shown.Value().value.View() : value.text.SourcePattern(),
                               text_);
        return;
    }
    default:
        AppendScalar(type, value, text_);
        return;
    }
}

void FieldCollector::AppendScalar(const ValueType& type, const FieldValue& value,
                                  StringBuilderBase& out) noexcept {
    switch (value.kind) {
    case ValueKind::Utf8String:
        sparks::VmAppendQuoted(value.string.View(), out);
        return;
    case ValueKind::SoftObjectReference:
        if (value.guid == Guid{}) {
            out.Append("null");
            return;
        }

        out.AppendFormat("{}", value.guid);
        if (!value.string.IsEmpty()) {
            out.AppendFormat(":{}", value.string.View());
        }

        return;
    case ValueKind::ClassReference:
        if (value.guid == Guid{}) {
            out.Append("null");
            return;
        }

        break;
    default:
        break;
    }

    reflection_text::TextScalarType scalar;
    scalar.type = type;
    TypeLease enumeration;
    if (type.kind == ValueKind::Enum) {
        if (auto lease = registry_.Types().AcquireValueType(type.type, TypeKind::Enum)) {
            enumeration = Move(lease.Value());
            scalar.enumSchema = &enumeration.Enum();
        }
    }

    StringBuilder<64> text(objects_.allocator_);
    if (!reflection_text::FormatTextScalar(context_, scalar, value, text)) {
        // 이름 없는 enum 값처럼 텍스트가 없는 값이다.
        if (value.kind == ValueKind::Enum) {
            out.AppendFormat("{}", value.signedInteger);
        } else {
            out.Append("<no text form>");
        }

        return;
    }

    out.Append(text.View());
    if (value.kind == ValueKind::Float32 || value.kind == ValueKind::Float64) {
        for (const char c : text.View()) {
            if (c != '-' && (c < '0' || c > '9')) {
                return; // 이미 실수로 읽힌다(`1.5`, `1e20`, `nan`)
            }
        }

        out.Append(".0");
    }
}

void FieldCollector::AppendKey(const ValueType& type, const FieldValue& key) noexcept {
    // 경로 문법의 key다: 글자는 따옴표로, 나머지는 그대로 적는다. 줄이지 않는다.
    name_.Clear();
    name_.Append("[");
    if (key.kind == ValueKind::Utf8String || key.kind == ValueKind::Name) {
        StringBuilder<128> text(objects_.allocator_);
        if (key.kind == ValueKind::Utf8String) {
            text.Append(key.string.View());
        } else {
            reflection_text::TextScalarType scalar;
            scalar.type = type;
            static_cast<void>(reflection_text::FormatTextScalar(context_, scalar, key, text));
        }

        name_.Append("\"");
        // 이스케이프할 글자 사이는 통째로 붙인다(byte 하나씩 붙이면 여러 byte 글자가 잘못된 UTF-8로
        // 거절된다).
        const StringView raw = text.View();
        usize start = 0;
        for (usize index = 0; index < raw.ByteCount(); ++index) {
            const StringView escape = KeyEscape(raw.Data()[index]);
            if (escape.IsEmpty()) {
                continue;
            }

            name_.Append(raw.SliceBytes(start, index - start)).Append(escape);
            start = index + 1;
        }

        name_.Append(raw.SliceBytes(start, raw.ByteCount() - start));
        name_.Append("\"");
    } else {
        AppendScalar(type, key, name_);
    }

    name_.Append("]");
}

void FieldCollector::AppendTypeName(TypeId type, TypeKind kind, StringBuilderBase& out) noexcept {
    const StringView math = MathTypeName(type);
    if (!math.IsEmpty()) {
        out.Append(math);
        return;
    }

    auto lease = kind == TypeKind::Class ? registry_.Types().AcquireReferenceTarget(type)
                                         : registry_.Types().AcquireValueType(type, kind);
    if (!lease) {
        out.Append("Object");
        return;
    }

    if (kind == TypeKind::Enum) {
        out.Append(ShortTypeName(ToView(lease.Value().Enum().name)));
        return;
    }

    const TypeSchema& schema = lease.Value().Schema();
    out.Append(ToView(schema.toolName.Size() != 0 ? schema.toolName : schema.name));
}

void FieldCollector::AppendElementType(const ValueType& type, bool top,
                                       StringBuilderBase& out) noexcept {
    const auto generic = [&](StringView name) {
        out.Append(name);
        out.Append("<");
        AppendTypeName(type.type, TypeKind::Class, out);
        out.Append(top ? ">?" : ">");
    };
    switch (type.kind) {
    case ValueKind::Bool:
        out.Append("bool");
        return;
    case ValueKind::UInt8:
        out.Append("uint8");
        return;
    case ValueKind::UInt16:
        out.Append("uint16");
        return;
    case ValueKind::UInt32:
        out.Append("uint32");
        return;
    case ValueKind::UInt64:
        out.Append("uint64");
        return;
    case ValueKind::Int8:
        out.Append("int8");
        return;
    case ValueKind::Int16:
        out.Append("int16");
        return;
    case ValueKind::Int32:
        out.Append("int32");
        return;
    case ValueKind::Int64:
        out.Append("int");
        return;
    case ValueKind::Float32:
        out.Append("float32");
        return;
    case ValueKind::Float64:
        out.Append("float");
        return;
    case ValueKind::Utf8String:
        out.Append("string");
        return;
    case ValueKind::Enum:
        AppendTypeName(type.type, TypeKind::Enum, out);
        return;
    case ValueKind::Struct:
        AppendTypeName(type.type, TypeKind::Struct, out);
        return;
    case ValueKind::ObjectReference:
    case ValueKind::WeakObjectReference:
        AppendTypeName(type.type, TypeKind::Class, out);
        out.Append(top ? "?" : "");
        return;
    case ValueKind::SoftObjectReference:
        generic("Soft");
        return;
    case ValueKind::ClassReference:
        generic("Class");
        return;
    case ValueKind::Text:
        out.Append("Text");
        return;
    // 언어에 없는 형식은 엔진 이름으로 적는다.
    case ValueKind::Name:
        out.Append("Name");
        return;
    case ValueKind::Guid:
        out.Append("Guid");
        return;
    case ValueKind::AssetId:
        out.Append("AssetId");
        return;
    case ValueKind::Digest256:
        out.Append("ContentHash");
        return;
    case ValueKind::InstancedStruct:
        out.Append("InstancedStruct");
        return;
    case ValueKind::PropertyBag:
        out.Append("PropertyBag");
        return;
    default:
        out.Append("unknown");
        return;
    }
}

void FieldCollector::AppendType(const Types& types, StringBuilderBase& out) noexcept {
    switch (types.value.kind) {
    case ValueKind::Optional:
        AppendElementType(types.element, false, out);
        out.Append("?");
        return;
    case ValueKind::Array:
    case ValueKind::StaticArray:
        out.Append("Array<");
        break;
    case ValueKind::Set:
        out.Append("Set<");
        break;
    case ValueKind::Map:
        out.Append("Map<");
        AppendElementType(types.key, false, out);
        out.Append(", ");
        break;
    default:
        AppendElementType(types.value, true, out);
        return;
    }

    AppendElementType(types.element, false, out);
    out.Append(">");
}

} // namespace rocks::script_debug_detail

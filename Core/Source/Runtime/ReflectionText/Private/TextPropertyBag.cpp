#include "TextInternal.h"

#include <Core/Guid.h>
#include <Core/Text/StringSplit.h>
#include <Object/PropertyBagLayouts.h>
#include <Object/ValueText.h>

// PropertyBag 자리의 명령행 표기 `bag(<이름>:<형식>[=<값>],…)`와 형식 철자다(리플렉션 B9n3b —
// Docs/Design/ReflectionExtensions.ko.md 28.5절). JSON 내보내기·가져오기도 형식 철자·대상 텍스트를
// 이 파일의 도우미로 쓴다.
//
// 항목은 escape되지 않은 `,`로 나누되 형식 부분(첫 `:` 뒤 첫 `=` 앞)의 `<>` 안 `,`(Map<K,V>)는
// 나누지 않는다. escape 쌍은 목록 escape 표와 같다(`\` + `,`·`;`·`:`). 이름은 `:`·`=`·`<>`·`()`를
// 담을 수 없다(IsPropertyBagNameValid) — 그래서 나눔이 모호하지 않다.
namespace rocks::reflection_text {

namespace {

constexpr StringView BagOpenText = "bag(";
constexpr char BagCloseCharacter = ')';
// 항목 이름 뒤 서술 id의 구분자다(`<이름>#<id>:<형식>`).
constexpr char BagIdSeparator = '#';
// rocksids 표기의 TypeId 텍스트 길이다(하이픈 없는 32자 소문자 16진 — ClassRef 텍스트와 같다).
constexpr usize BagCompactTypeIdBytes = 32;

struct BagTypeWordEntry {
    PropertyBagPropertyType type;
    StringView word;
};

constexpr BagTypeWordEntry BagTypeWords[] = {{PropertyBagPropertyType::Bool, "Bool"},
                                             {PropertyBagPropertyType::Int8, "Int8"},
                                             {PropertyBagPropertyType::UInt8, "UInt8"},
                                             {PropertyBagPropertyType::Int16, "Int16"},
                                             {PropertyBagPropertyType::UInt16, "UInt16"},
                                             {PropertyBagPropertyType::Int32, "Int32"},
                                             {PropertyBagPropertyType::UInt32, "UInt32"},
                                             {PropertyBagPropertyType::Int64, "Int64"},
                                             {PropertyBagPropertyType::UInt64, "UInt64"},
                                             {PropertyBagPropertyType::Float32, "Float32"},
                                             {PropertyBagPropertyType::Float64, "Float64"},
                                             {PropertyBagPropertyType::Name, "Name"},
                                             {PropertyBagPropertyType::String, "String"},
                                             {PropertyBagPropertyType::Text, "Text"},
                                             {PropertyBagPropertyType::Enum, "Enum"},
                                             {PropertyBagPropertyType::Struct, "Struct"},
                                             {PropertyBagPropertyType::Object, "Object"},
                                             {PropertyBagPropertyType::SoftObject, "SoftObject"},
                                             {PropertyBagPropertyType::Class, "Class"}};

struct BagContainerWordEntry {
    PropertyBagContainerType container;
    StringView word;
};

constexpr BagContainerWordEntry BagContainerWords[] = {{PropertyBagContainerType::Array, "Array"},
                                                       {PropertyBagContainerType::Set, "Set"},
                                                       {PropertyBagContainerType::Map, "Map"}};

Result<bool> FailBag(detail::ScalarFailure& failure, TextDiagnosticCode code,
                     StringView message) noexcept {
    failure.code = code;
    failure.message = message;
    return Result<bool>::Success(false);
}

// index가 escape 쌍(`\` + 목록 escape 글자)의 `\`인지다.
bool IsBagEscape(StringView text, usize index) noexcept {
    const char* data = text.Data();
    const usize size = text.ByteCount();
    if (data[index] != '\\' || index + 1 >= size) {
        return false;
    }

    const char next = data[index + 1];
    return next == ',' || next == ';' || next == ':';
}

// 항목 하나의 부분이다(나눔 상태).
enum class BagItemPart : uint8 {
    Name,
    Type,
    Value
};

// text(괄호 안)의 start부터 다음 항목의 끝(그 항목 뒤 `,` 위치 또는 길이)이다.
usize FindBagItemEnd(StringView text, usize start) noexcept {
    const char* data = text.Data();
    const usize size = text.ByteCount();
    BagItemPart part = BagItemPart::Name;
    usize depth = 0;
    for (usize index = start; index < size; ++index) {
        if (IsBagEscape(text, index)) {
            ++index;
            continue;
        }

        const char c = data[index];
        switch (part) {
        case BagItemPart::Name:
            if (c == ':') {
                part = BagItemPart::Type;
            } else if (c == ',') {
                return index;
            }

            break;
        case BagItemPart::Type:
            if (c == '<') {
                ++depth;
            } else if (c == '>' && depth != 0) {
                --depth;
            } else if (depth == 0 && c == '=') {
                part = BagItemPart::Value;
            } else if (depth == 0 && c == ',') {
                return index;
            }

            break;
        case BagItemPart::Value:
            if (c == ',') {
                return index;
            }

            break;
        }
    }

    return size;
}

// text에서 escape되지 않은 첫 c의 위치다(없으면 NotFound). depth가 있으면 `<>` 밖에서만 찾는다.
usize FindBagCharacter(StringView text, char c, bool outsideAngles) noexcept {
    const char* data = text.Data();
    usize depth = 0;
    for (usize index = 0; index < text.ByteCount(); ++index) {
        if (IsBagEscape(text, index)) {
            ++index;
            continue;
        }

        if (outsideAngles && data[index] == '<') {
            ++depth;
        } else if (outsideAngles && data[index] == '>' && depth != 0) {
            --depth;
        } else if (data[index] == c && depth == 0) {
            return index;
        }
    }

    return StringView::NotFound;
}

bool FindBagTypeWord(StringView word, PropertyBagPropertyType& out) noexcept {
    for (const BagTypeWordEntry& entry : BagTypeWords) {
        if (detail::TextEqualsIgnoringCase(word, entry.word)) {
            out = entry.type;
            return true;
        }
    }

    return false;
}

bool FindBagContainerWord(StringView word, PropertyBagContainerType& out) noexcept {
    for (const BagContainerWordEntry& entry : BagContainerWords) {
        if (detail::TextEqualsIgnoringCase(word, entry.word)) {
            out = entry.container;
            return true;
        }
    }

    return false;
}

// TypeId 텍스트(36자 소문자 하이픈 또는 32자 소문자 16진)인지 보고 읽는다.
bool ParseBagTypeIdText(StringView text, TypeId& out) noexcept {
    const usize size = text.ByteCount();
    if (size != ::rocks::detail::GuidTextBytes && size != BagCompactTypeIdBytes) {
        return false;
    }

    for (usize index = 0; index < size; ++index) {
        const char c = text.Data()[index];
        const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        if (!hex && !(c == '-' && size == ::rocks::detail::GuidTextBytes)) {
            return false;
        }
    }

    auto parsed = TryParseGuid(text);
    if (!parsed) {
        return false;
    }

    out = parsed.Value();
    return true;
}

// 종류에 맞는 대상 레코드를 연다(배치 표의 대상 검사와 같은 조회).
Result<TypeLease> AcquireBagObject(TypeRegistry& types, PropertyBagPropertyType type,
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
        return Result<TypeLease>::Failure(ErrorCode::InvalidArgument);
    }
}

// 단일 형식 철자(`Int32`·`Enum<…>` — 컨테이너가 아님)를 읽는다.
Result<bool> ParseBagSingle(TextCodecContext& context, StringView spelling,
                            PropertyBagPropertyType& type, TypeId& id,
                            detail::ScalarFailure& failure) noexcept {
    const usize open = FindBagCharacter(spelling, '<', false);
    const StringView word =
        open == StringView::NotFound ? spelling : StringView(spelling.Data(), open);
    PropertyBagContainerType container = PropertyBagContainerType::None;
    if (FindBagContainerWord(word, container)) {
        return FailBag(failure, TextDiagnosticCode::InvalidValue,
                       "property bag containers cannot be nested");
    }

    if (!FindBagTypeWord(word, type)) {
        return FailBag(failure, TextDiagnosticCode::InvalidValue,
                       "unknown property bag type spelling");
    }

    id = TypeId{};
    if (!detail::BagTypeNeedsObject(type)) {
        if (open != StringView::NotFound) {
            return FailBag(failure, TextDiagnosticCode::InvalidValue,
                           "this property bag type takes no type argument");
        }

        return Result<bool>::Success(true);
    }

    const usize size = spelling.ByteCount();
    if (open == StringView::NotFound || size < open + 2 || spelling.Data()[size - 1] != '>') {
        return FailBag(failure, TextDiagnosticCode::InvalidValue,
                       "this property bag type needs a type argument in <>");
    }

    const StringView object(spelling.Data() + open + 1, size - open - 2);
    return detail::ResolveBagObject(context, type, object, id, failure);
}

// 형식 철자 하나(컨테이너 포함)를 desc의 종류 칸에 읽는다.
Result<bool> ParseBagSpelling(TextCodecContext& context, StringView spelling,
                              PropertyBagPropertyDesc& desc,
                              detail::ScalarFailure& failure) noexcept {
    desc.container = PropertyBagContainerType::None;
    desc.keyType = PropertyBagPropertyType::None;
    desc.keyTypeId = TypeId{};
    const usize open = FindBagCharacter(spelling, '<', false);
    PropertyBagContainerType container = PropertyBagContainerType::None;
    if (open == StringView::NotFound ||
        !FindBagContainerWord(StringView(spelling.Data(), open), container)) {
        return ParseBagSingle(context, spelling, desc.valueType, desc.valueTypeId, failure);
    }

    const usize size = spelling.ByteCount();
    if (size < open + 2 || spelling.Data()[size - 1] != '>') {
        return FailBag(failure, TextDiagnosticCode::InvalidValue,
                       "a property bag container needs its element type in <>");
    }

    const StringView inner(spelling.Data() + open + 1, size - open - 2);
    desc.container = container;
    if (container != PropertyBagContainerType::Map) {
        return ParseBagSingle(context, inner, desc.valueType, desc.valueTypeId, failure);
    }

    const usize comma = FindBagCharacter(inner, ',', true);
    if (comma == StringView::NotFound) {
        return FailBag(failure, TextDiagnosticCode::InvalidValue,
                       "a property bag map needs a key and a value type");
    }

    auto key = ParseBagSingle(context, StringView(inner.Data(), comma), desc.keyType,
                              desc.keyTypeId, failure);
    if (!key || !key.Value()) {
        return key;
    }

    return ParseBagSingle(context,
                          StringView(inner.Data() + comma + 1, inner.ByteCount() - comma - 1),
                          desc.valueType, desc.valueTypeId, failure);
}

// 단일 형식 철자를 out 뒤에 붙인다.
Result<void> AppendBagSingle(TextCodecContext& context, PropertyBagPropertyType type, TypeId id,
                             String& out) noexcept {
    const StringView word = detail::BagTypeWord(type);
    if (word.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto appended = out.TryAppend(word); !appended) {
        return appended;
    }

    if (!detail::BagTypeNeedsObject(type)) {
        return Result<void>::Success();
    }

    if (auto appended = out.TryAppend("<"); !appended) {
        return appended;
    }

    if (auto appended = detail::AppendBagObject(context, type, id, out); !appended) {
        return appended;
    }

    return out.TryAppend(">");
}

// 항목 하나(`이름:형식=값` 조각 — escape를 풀지 않음)를 desc·value로 읽는다.
Result<bool> ParseBagItem(TextCodecContext& context, StringView item, TextSource source,
                          StringView pathText, PropertyBagPropertyDesc& desc,
                          FieldValue& value) noexcept {
    const usize colon = FindBagCharacter(item, ':', false);
    if (colon == StringView::NotFound) {
        return detail::Report(context, TextDiagnosticCode::InvalidValue, source, pathText,
                              "a property bag item needs <name>:<type>");
    }

    // 이름 뒤 `#<id>`는 서술 id다(이름 금지 문자라 모호하지 않다). 없으면 0 — 적용 때 정한다.
    const StringView head(item.Data(), colon);
    const usize hash = FindBagCharacter(head, BagIdSeparator, false);
    if (hash != StringView::NotFound) {
        TypeId id{};
        const StringView idText(head.Data() + hash + 1, head.ByteCount() - hash - 1);
        if (!ParseBagTypeIdText(idText, id) || id == Guid{}) {
            return detail::Report(context, TextDiagnosticCode::InvalidValue, source, pathText,
                                  "a property bag property id is a nonzero Guid text");
        }

        desc.id = id;
    }

    StringBuilder<64> name(context.GetAllocator());
    const StringView nameText = hash == StringView::NotFound ? head : StringView(head.Data(), hash);
    if (auto unescaped = TryAppendUnescaped(name, nameText, TextListEscapeCharacters); !unescaped) {
        if (unescaped.Error() == ErrorCode::InvalidArgument) {
            return detail::Report(context, TextDiagnosticCode::InvalidValue, source, pathText,
                                  "not valid UTF-8");
        }

        return Result<bool>::Failure(unescaped.Error());
    }

    if (auto named = desc.name.TryAssign(name.View()); !named) {
        return Result<bool>::Failure(named.Error());
    }

    const StringView rest(item.Data() + colon + 1, item.ByteCount() - colon - 1);
    const usize equals = FindBagCharacter(rest, '=', true);
    const StringView spelling =
        equals == StringView::NotFound ? rest : StringView(rest.Data(), equals);
    detail::ScalarFailure failure;
    auto spelled = ParseBagSpelling(context, spelling, desc, failure);
    if (!spelled) {
        return spelled;
    }

    if (!spelled.Value()) {
        return detail::Report(context, failure.code, source, pathText, failure.message);
    }

    value.present = equals != StringView::NotFound;
    if (!value.present) {
        return Result<bool>::Success(true);
    }

    if (desc.container != PropertyBagContainerType::None ||
        desc.valueType == PropertyBagPropertyType::Struct) {
        return detail::Report(context, TextDiagnosticCode::InvalidValue, source, pathText,
                              "set container and struct property bag members by path");
    }

    StringBuilder<128> text(context.GetAllocator());
    const StringView raw(rest.Data() + equals + 1, rest.ByteCount() - equals - 1);
    if (auto unescaped = TryAppendUnescaped(text, raw, TextListEscapeCharacters); !unescaped) {
        if (unescaped.Error() == ErrorCode::InvalidArgument) {
            return detail::Report(context, TextDiagnosticCode::InvalidValue, source, pathText,
                                  "not valid UTF-8");
        }

        return Result<bool>::Failure(unescaped.Error());
    }

    TextScalarType type;
    auto lease = detail::BagScalarType(context, desc, type);
    if (!lease) {
        return Result<bool>::Failure(lease.Error());
    }

    auto parsed = detail::ParseScalarCore(context, type, text.View(), value, failure);
    if (!parsed || parsed.Value()) {
        value.present = true;
        return parsed;
    }

    return detail::Report(context, failure.code, source, pathText, failure.message);
}

} // namespace

namespace detail {

bool IsBagSlot(const TextSlot& slot) noexcept {
    return SlotValueType(slot).type.kind == ValueKind::PropertyBag;
}

bool BagTypeNeedsObject(PropertyBagPropertyType type) noexcept {
    return type == PropertyBagPropertyType::Enum || type == PropertyBagPropertyType::Struct ||
           type == PropertyBagPropertyType::Object || type == PropertyBagPropertyType::SoftObject ||
           type == PropertyBagPropertyType::Class;
}

StringView BagTypeWord(PropertyBagPropertyType type) noexcept {
    for (const BagTypeWordEntry& entry : BagTypeWords) {
        if (entry.type == type) {
            return entry.word;
        }
    }

    return StringView();
}

StringView BagContainerWord(PropertyBagContainerType container) noexcept {
    for (const BagContainerWordEntry& entry : BagContainerWords) {
        if (entry.container == container) {
            return entry.word;
        }
    }

    return StringView();
}

bool ParseBagTypeWord(StringView word, PropertyBagPropertyType& out) noexcept {
    return FindBagTypeWord(word, out);
}

bool ParseBagContainerWord(StringView word, PropertyBagContainerType& out) noexcept {
    return FindBagContainerWord(word, out);
}

Result<bool> ResolveBagObject(TextCodecContext& context, PropertyBagPropertyType type,
                              StringView text, TypeId& out, ScalarFailure& failure) noexcept {
    TypeId id{};
    if (!ParseBagTypeIdText(text, id)) {
        if (type == PropertyBagPropertyType::Enum) {
            return FailBag(failure, TextDiagnosticCode::InvalidValue,
                           "enum types are named by TypeId");
        }

        auto named =
            context.Types().AcquireByToolName(Span<const char>(text.Data(), text.ByteCount()));
        if (!named) {
            if (named.Error() == ErrorCode::NotFound ||
                named.Error() == ErrorCode::InvalidArgument) {
                return FailBag(failure, TextDiagnosticCode::UnknownType, "unknown type");
            }

            return Result<bool>::Failure(named.Error());
        }

        id = named.Value().Id();
    }

    auto acquired = AcquireBagObject(context.Types(), type, id);
    if (!acquired) {
        switch (acquired.Error()) {
        case ErrorCode::NotFound:
            return FailBag(failure, TextDiagnosticCode::UnknownType, "unknown type");
        case ErrorCode::TypeMismatch:
        case ErrorCode::InvalidArgument:
            return FailBag(failure, TextDiagnosticCode::InvalidValue,
                           "type kind does not fit the property bag type");
        default:
            return Result<bool>::Failure(acquired.Error());
        }
    }

    out = id;
    return Result<bool>::Success(true);
}

Result<void> AppendBagObject(TextCodecContext& context, PropertyBagPropertyType type, TypeId id,
                             String& out) noexcept {
    if (type != PropertyBagPropertyType::Enum) {
        auto acquired = AcquireBagObject(context.Types(), type, id);
        if (!acquired) {
            return Result<void>::Failure(acquired.Error());
        }

        const Span<const char> name = acquired.Value().Schema().toolName;
        if (name.Size() != 0) {
            return out.TryAppend(StringView(name.Data(), name.Size()));
        }
    }

    char text[::rocks::detail::GuidTextBytes];
    const Span<const char> formatted = ::rocks::detail::FormatGuidText(id, text);
    return out.TryAppend(StringView(formatted.Data(), formatted.Size()));
}

Result<void> AppendBagSpelling(TextCodecContext& context, const PropertyBagPropertyDesc& desc,
                               String& out) noexcept {
    if (desc.container == PropertyBagContainerType::None) {
        return AppendBagSingle(context, desc.valueType, desc.valueTypeId, out);
    }

    const StringView word = BagContainerWord(desc.container);
    if (word.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto appended = out.TryAppend(word); !appended) {
        return appended;
    }

    if (auto appended = out.TryAppend("<"); !appended) {
        return appended;
    }

    if (desc.container == PropertyBagContainerType::Map) {
        if (auto appended = AppendBagSingle(context, desc.keyType, desc.keyTypeId, out);
            !appended) {
            return appended;
        }

        if (auto appended = out.TryAppend(","); !appended) {
            return appended;
        }
    }

    if (auto appended = AppendBagSingle(context, desc.valueType, desc.valueTypeId, out);
        !appended) {
        return appended;
    }

    return out.TryAppend(">");
}

Result<TypeLease> BagScalarType(TextCodecContext& context, const PropertyBagPropertyDesc& desc,
                                TextScalarType& out) noexcept {
    out = TextScalarType{};
    out.type.type = desc.valueTypeId;
    switch (desc.valueType) {
    case PropertyBagPropertyType::Bool:
        out.type.kind = ValueKind::Bool;
        break;
    case PropertyBagPropertyType::UInt8:
        out.type.kind = ValueKind::UInt8;
        break;
    case PropertyBagPropertyType::Int8:
        out.type.kind = ValueKind::Int8;
        break;
    case PropertyBagPropertyType::Int16:
        out.type.kind = ValueKind::Int16;
        break;
    case PropertyBagPropertyType::UInt16:
        out.type.kind = ValueKind::UInt16;
        break;
    case PropertyBagPropertyType::Int32:
        out.type.kind = ValueKind::Int32;
        break;
    case PropertyBagPropertyType::UInt32:
        out.type.kind = ValueKind::UInt32;
        break;
    case PropertyBagPropertyType::Int64:
        out.type.kind = ValueKind::Int64;
        break;
    case PropertyBagPropertyType::UInt64:
        out.type.kind = ValueKind::UInt64;
        break;
    case PropertyBagPropertyType::Float32:
        out.type.kind = ValueKind::Float32;
        break;
    case PropertyBagPropertyType::Float64:
        out.type.kind = ValueKind::Float64;
        break;
    case PropertyBagPropertyType::Name:
        out.type.kind = ValueKind::Name;
        break;
    case PropertyBagPropertyType::String:
        out.type.kind = ValueKind::Utf8String;
        break;
    case PropertyBagPropertyType::Text:
        out.type.kind = ValueKind::Text;
        break;
    case PropertyBagPropertyType::Enum: {
        out.type.kind = ValueKind::Enum;
        auto lease = context.Types().AcquireValueType(desc.valueTypeId, TypeKind::Enum);
        if (!lease) {
            return lease;
        }

        out.enumSchema = &lease.Value().Enum();
        return lease;
    }
    case PropertyBagPropertyType::Object:
        out.type.kind = ValueKind::WeakObjectReference;
        break;
    case PropertyBagPropertyType::SoftObject:
        out.type.kind = ValueKind::SoftObjectReference;
        break;
    case PropertyBagPropertyType::Class:
        out.type.kind = ValueKind::ClassReference;
        break;
    case PropertyBagPropertyType::Struct:
    case PropertyBagPropertyType::None:
        return Result<TypeLease>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<TypeLease>::Success(TypeLease{});
}

Result<bool> CheckBagDescNames(Span<const PropertyBagPropertyDesc> descs,
                               ScalarFailure& failure) noexcept {
    for (usize index = 0; index < descs.Size(); ++index) {
        const StringView name = descs[index].name.View();
        if (!IsPropertyBagNameValid(name)) {
            return FailBag(failure, TextDiagnosticCode::InvalidValue,
                           "invalid property bag property name");
        }

        for (usize other = 0; other < index; ++other) {
            if (TextEqualsIgnoringCase(descs[other].name.View(), name)) {
                return FailBag(failure, TextDiagnosticCode::InvalidValue,
                               "duplicate property bag property name");
            }
        }
    }

    return Result<bool>::Success(true);
}

Result<bool> ParseBagText(TextCodecContext& context, StringView text, TextSource source,
                          StringView pathText, TextValue& out) noexcept {
    out.shape = TextValueShape::PropertyBag;
    const usize size = text.ByteCount();
    const usize openBytes = BagOpenText.ByteCount();
    if (size < openBytes + 1 ||
        !TextEqualsIgnoringCase(StringView(text.Data(), openBytes), BagOpenText) ||
        text.Data()[size - 1] != BagCloseCharacter) {
        out.Reset();
        return Report(context, TextDiagnosticCode::InvalidValue, source, pathText,
                      "a property bag value is bag(<name>:<type>[=<value>],...)");
    }

    const StringView inner(text.Data() + openBytes, size - openBytes - 1);
    if (inner.IsEmpty()) {
        return Result<bool>::Success(true);
    }

    usize count = 0;
    for (usize start = 0; start <= inner.ByteCount(); ++count) {
        start = FindBagItemEnd(inner, start) + 1;
    }

    if (count > context.Options().maxElements) {
        out.Reset();
        return Report(context, TextDiagnosticCode::OutOfRange, source, pathText,
                      "too many property bag properties");
    }

    // 실패(진단·오류)하면 out을 비운다 — 일부 서술을 담은 묶음 모양이 남지 않는다.
    const auto failed = [&out](ErrorCode code) noexcept {
        out.Reset();
        return Result<bool>::Failure(code);
    };
    if (auto reserved = out.descs.TryReserve(count); !reserved) {
        return failed(reserved.Error());
    }

    if (auto reserved = out.values.TryReserve(count); !reserved) {
        return failed(reserved.Error());
    }

    bool ok = true;
    for (usize start = 0; start <= inner.ByteCount();) {
        const usize end = FindBagItemEnd(inner, start);
        const StringView item(inner.Data() + start, end - start);
        start = end + 1;
        PropertyBagPropertyDesc desc(context.GetAllocator());
        FieldValue value(context.GetAllocator());
        auto parsed = ParseBagItem(context, item, source, pathText, desc, value);
        if (!parsed) {
            return failed(parsed.Error());
        }

        ok = ok && parsed.Value();
        (void)out.descs.TryPushBack(Move(desc)); // 예약했다
        (void)out.values.TryPushBack(Move(value));
    }

    if (!ok) {
        out.Reset();
        return Result<bool>::Success(false);
    }

    ScalarFailure failure;
    auto named = CheckBagDescNames(out.descs.View(), failure);
    if (!named) {
        return failed(named.Error());
    }

    if (!named.Value()) {
        out.Reset();
        return Report(context, failure.code, source, pathText, failure.message);
    }

    return Result<bool>::Success(true);
}

Result<void> FormatBagText(TextCodecContext& context, Span<const PropertyBagPropertyDesc> descs,
                           Span<const FieldValue> values, String& out) noexcept {
    if (!values.IsEmpty() && values.Size() != descs.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto appended = out.TryAppend(BagOpenText); !appended) {
        return appended;
    }

    for (usize index = 0; index < descs.Size(); ++index) {
        const PropertyBagPropertyDesc& desc = descs[index];
        const bool last = index + 1 == descs.Size();
        if (index != 0) {
            if (auto appended = out.TryAppend(","); !appended) {
                return appended;
            }
        }

        if (auto appended = AppendListItem(desc.name.View(), true, false, out); !appended) {
            return appended;
        }

        // 이름에서 만든 id와 다른 id만 쓴다(줄 복사·붙여넣기가 id를 보존한다 — 0은 적용 때 정함).
        if (desc.id != Guid{} && desc.id != PropertyBagLayouts::IdFromName(desc.name.View())) {
            char idText[::rocks::detail::GuidTextBytes];
            const Span<const char> id = ::rocks::detail::FormatGuidText(desc.id, idText);
            if (auto appended = out.TryAppend(StringView(&BagIdSeparator, 1)); !appended) {
                return appended;
            }

            if (auto appended = out.TryAppend(StringView(id.Data(), id.Size())); !appended) {
                return appended;
            }
        }

        if (auto appended = out.TryAppend(":"); !appended) {
            return appended;
        }

        if (auto appended = AppendBagSpelling(context, desc, out); !appended) {
            return appended;
        }

        if (values.IsEmpty() || !values[index].present) {
            continue;
        }

        TextScalarType type;
        auto lease = BagScalarType(context, desc, type);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        StringBuilder<128> text(context.GetAllocator());
        if (auto formatted = FormatTextScalar(context, type, values[index], text); !formatted) {
            return formatted;
        }

        if (auto appended = out.TryAppend("="); !appended) {
            return appended;
        }

        if (auto appended = AppendListItem(text.View(), false, last, out); !appended) {
            return appended;
        }
    }

    return out.TryAppend(")");
}

} // namespace detail

} // namespace rocks::reflection_text

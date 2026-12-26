#include "LocalizationInternal.h"
#include "TextHistoryTags.h"
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Guid.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Time/DateTime.h>
#include <Core/Time/TimeSpan.h>
#include <Localization/TextCurrency.h>
#include <Localization/TextHistory.h>
#include <Localization/TextJson.h>
#include <Localization/TextKey.h>
#include <Localization/TextMemory.h>
#include <Platform/PlatformMath.h>

// 문구의 JSON 표기다(TextJson.h — Docs/Design/Localization 4.9절 "LZ17 구현 규칙"). 조합 문구는
// 이력 byte(TextHistory.h)와 JSON을 서로 옮긴다: 자리·한도·거부 규칙이 byte 형식과 갈라지지 않는다.
namespace rocks::detail {

namespace {

constexpr StringView JsonIdKey = "id";
constexpr StringView JsonRevisionKey = "revision";
constexpr StringView JsonSourceKey = "source";
constexpr StringView JsonCodeKey = "key";
constexpr StringView JsonFormatKey = "format";
constexpr StringView JsonArgumentsKey = "args";
constexpr StringView JsonIntegerKey = "integer";
constexpr StringView JsonSignedKey = "int64";
constexpr StringView JsonUnsignedKey = "uint64";
constexpr StringView JsonRealKey = "double";
constexpr StringView JsonUtcTimeKey = "utcTime";
constexpr StringView JsonWallTimeKey = "wallTime";
constexpr StringView JsonDurationKey = "duration";
constexpr StringView JsonCurrencyKey = "currency";
constexpr StringView JsonAmountKey = "amount";
constexpr StringView JsonMinorUnitsKey = "minorUnits";
constexpr StringView JsonDigitsKey = "digits";
constexpr StringView JsonUpperKey = "upper";
constexpr StringView JsonLowerKey = "lower";

// 비유한 실수의 표기다(실수 필드의 JSON과 같다 — ReflectionExtensions 10.4절).
constexpr StringView JsonNan = "nan";
constexpr StringView JsonInfinity = "inf";
constexpr StringView JsonNegativeInfinity = "-inf";

// 시각·기간·id 표기를 담는 자리다(가장 긴 id가 36자, 기간이 29자다).
constexpr usize JsonValueTextBytes = 64;

// 문구 id 표기의 길이다.
constexpr usize JsonTextIdBytes = 36;

// 멤버를 잇달아 쓴다. 첫 오류 뒤의 호출은 아무것도 하지 않는다.
class TextJsonObject {
public:
    explicit TextJsonObject(JsonWriter& writer) noexcept
        : writer_(writer), status_(writer.BeginObject()) {
    }

    TextJsonObject& String(StringView key, StringView value) noexcept {
        return Key(key) ? Then(writer_.String(value)) : *this;
    }

    TextJsonObject& Signed(StringView key, int64 value) noexcept {
        return Key(key) ? Then(writer_.Int64(value)) : *this;
    }

    TextJsonObject& Unsigned(StringView key, uint64 value) noexcept {
        return Key(key) ? Then(writer_.UInt64(value)) : *this;
    }

    TextJsonObject& Real(StringView key, double value) noexcept {
        if (value != value) {
            return String(key, JsonNan);
        }

        if (!platform::PlatformMath::IsFinite(value)) {
            return String(key, value > 0.0 ? JsonInfinity : JsonNegativeInfinity);
        }

        return Key(key) ? Then(writer_.Double(value)) : *this;
    }

    // 다음 값을 호출자가 쓴다.
    bool Key(StringView key) noexcept {
        if (status_) {
            status_ = writer_.Key(key);
        }

        return static_cast<bool>(status_);
    }

    TextJsonObject& Then(Result<void> written) noexcept {
        if (status_) {
            status_ = Move(written);
        }

        return *this;
    }

    Result<void> Finish() noexcept {
        return status_ ? writer_.EndObject() : Result<void>::Failure(status_.Error());
    }

private:
    JsonWriter& writer_;
    Result<void> status_;
};

Result<void> WriteLocalizedJson(JsonWriter& writer, TextId id, uint64 revision,
                                StringView source) noexcept {
    char buffer[JsonValueTextBytes];
    FixedStringBuilder shown{Span<char>(buffer)};
    if (auto formatted = shown.TryAppendFormat("{}", id); !formatted) {
        return formatted;
    }

    return TextJsonObject(writer)
        .String(JsonIdKey, shown.View())
        .Unsigned(JsonRevisionKey, revision)
        .String(JsonSourceKey, source)
        .Finish();
}

Result<void> WriteCodeTextJson(JsonWriter& writer, StringView key, StringView source) noexcept {
    return TextJsonObject(writer).String(JsonCodeKey, key).String(JsonSourceKey, source).Finish();
}

// WriteTextHistory가 방금 쓴 이력 byte를 JSON으로 옮긴다(자리·한도는 이미 맞다).
class TextHistoryToJson {
public:
    TextHistoryToJson(Span<const uint8> bytes, JsonWriter& writer) noexcept
        : reader_(bytes), writer_(writer) {
    }

    Result<void> Node() noexcept {
        const auto tag = static_cast<TextHistoryTag>(reader_.ReadU8());
        switch (tag) {
        case TextHistoryTag::Invariant:
            return writer_.String(Source());
        case TextHistoryTag::Localized: {
            TextId id;
            id.high = reader_.ReadU64LE();
            id.low = reader_.ReadU64LE();
            const uint64 revision = reader_.ReadU64LE();
            return WriteLocalizedJson(writer_, id, revision, Source());
        }
        case TextHistoryTag::CodeLiteral: {
            const StringView key = Name();
            return WriteCodeTextJson(writer_, key, Source());
        }
        case TextHistoryTag::Format:
            return Format();
        case TextHistoryTag::Integer:
            return TextJsonObject(writer_).Signed(JsonIntegerKey, Signed()).Finish();
        case TextHistoryTag::SignedNumber:
            return TextJsonObject(writer_).Signed(JsonSignedKey, Signed()).Finish();
        case TextHistoryTag::UnsignedNumber:
            return TextJsonObject(writer_).Unsigned(JsonUnsignedKey, reader_.ReadU64LE()).Finish();
        case TextHistoryTag::RealNumber:
            return TextJsonObject(writer_).Real(JsonRealKey, reader_.ReadF64LE()).Finish();
        case TextHistoryTag::UtcTime:
        case TextHistoryTag::WallTime:
            return Time(tag == TextHistoryTag::WallTime);
        case TextHistoryTag::Duration: {
            char buffer[JsonValueTextBytes];
            FixedStringBuilder shown{Span<char>(buffer)};
            if (auto formatted = shown.TryAppendFormat("{}", TimeSpan::FromTicks(Signed()));
                !formatted) {
                return formatted;
            }

            return TextJsonObject(writer_).String(JsonDurationKey, shown.View()).Finish();
        }
        case TextHistoryTag::CurrencyAmount: {
            const StringView code = TextHistoryView(reader_.Take(TextCurrency::CodeBytes));
            return TextJsonObject(writer_)
                .String(JsonCurrencyKey, code)
                .Real(JsonAmountKey, reader_.ReadF64LE())
                .Finish();
        }
        case TextHistoryTag::CurrencyUnits: {
            const StringView code = TextHistoryView(reader_.Take(TextCurrency::CodeBytes));
            const uint8 digits = reader_.ReadU8();
            return TextJsonObject(writer_)
                .String(JsonCurrencyKey, code)
                .Signed(JsonMinorUnitsKey, Signed())
                .Unsigned(JsonDigitsKey, digits)
                .Finish();
        }
        case TextHistoryTag::UpperCase:
        case TextHistoryTag::LowerCase: {
            TextJsonObject object(writer_);
            if (object.Key(tag == TextHistoryTag::UpperCase ? JsonUpperKey : JsonLowerKey)) {
                object.Then(Node());
            }

            return object.Finish();
        }
        }

        platform::Fatal("Text history bytes are not what WriteTextHistory wrote");
    }

private:
    int64 Signed() noexcept {
        return reader_.ReadLittleEndian<int64>();
    }

    StringView Source() noexcept {
        return TextHistoryView(reader_.Take(reader_.ReadU32LE()));
    }

    StringView Name() noexcept {
        return TextHistoryView(reader_.Take(reader_.ReadU8()));
    }

    Result<void> Format() noexcept {
        TextJsonObject object(writer_);
        if (object.Key(JsonFormatKey)) {
            object.Then(Node());
        }

        if (object.Key(JsonArgumentsKey)) {
            object.Then(Arguments());
        }

        return object.Finish();
    }

    Result<void> Arguments() noexcept {
        TextJsonObject object(writer_);
        const uint32 count = reader_.ReadU8();
        for (uint32 index = 0; index < count && object.Key(Name()); ++index) {
            object.Then(Node());
        }

        return object.Finish();
    }

    // 벽시계 시각은 시간대가 없으므로 끝의 'Z'를 뺀다.
    Result<void> Time(bool wallClock) noexcept {
        const auto time = DateTime::TryFromTicks(Signed());
        if (!time) {
            return Result<void>::Failure(time.Error());
        }

        char buffer[JsonValueTextBytes];
        FixedStringBuilder shown{Span<char>(buffer)};
        if (auto formatted = shown.TryAppendFormat("{}", time.Value()); !formatted) {
            return formatted;
        }

        const StringView text = shown.View();
        return TextJsonObject(writer_)
            .String(wallClock ? JsonWallTimeKey : JsonUtcTimeKey,
                    wallClock ? StringView(text.Data(), text.ByteCount() - 1) : text)
            .Finish();
    }

    ByteReader reader_;
    JsonWriter& writer_;
};

// 객체 꼴을 가리는 멤버와 그 꼴의 멤버 수다. 금액은 두 꼴이라 따로 본다(CurrencyAmount로 적는다).
struct TextJsonShape {
    StringView key;
    TextHistoryTag tag;
    usize memberCount;
};

constexpr TextJsonShape TextJsonShapes[] = {
    {JsonIdKey, TextHistoryTag::Localized, 3},
    {JsonCodeKey, TextHistoryTag::CodeLiteral, 2},
    {JsonFormatKey, TextHistoryTag::Format, 2},
    {JsonIntegerKey, TextHistoryTag::Integer, 1},
    {JsonSignedKey, TextHistoryTag::SignedNumber, 1},
    {JsonUnsignedKey, TextHistoryTag::UnsignedNumber, 1},
    {JsonRealKey, TextHistoryTag::RealNumber, 1},
    {JsonUtcTimeKey, TextHistoryTag::UtcTime, 1},
    {JsonWallTimeKey, TextHistoryTag::WallTime, 1},
    {JsonDurationKey, TextHistoryTag::Duration, 1},
    {JsonCurrencyKey, TextHistoryTag::CurrencyAmount, 2},
    {JsonUpperKey, TextHistoryTag::UpperCase, 1},
    {JsonLowerKey, TextHistoryTag::LowerCase, 1},
};

const TextJsonShape* FindTextJsonShape(JsonValue value) noexcept {
    for (const TextJsonShape& shape : TextJsonShapes) {
        if (value.Find(shape.key).IsValid()) {
            return &shape;
        }
    }

    return nullptr;
}

// 문구 id 표기는 36자 소문자 하나다(AssetId::TryParse와 같은 규칙).
bool ParseTextJsonId(StringView text, TextId& id) noexcept {
    auto parsed = TryParseGuid(text);
    if (!parsed) {
        return false;
    }

    char buffer[JsonValueTextBytes];
    FixedStringBuilder shown{Span<char>(buffer)};
    if (!shown.TryAppendFormat("{}", parsed.Value()) || shown.View() != text) {
        return false;
    }

    id = parsed.Value();
    return true;
}

// 날짜(10자) 뒤에 시간대 표기가 있는지다.
bool HasTimeZone(StringView text) noexcept {
    constexpr usize dateBytes = 10;
    for (usize index = dateBytes; index < text.ByteCount(); ++index) {
        const char letter = text.Data()[index];
        if (letter == 'Z' || letter == 'z' || letter == '+' || letter == '-') {
            return true;
        }
    }

    return false;
}

// JSON을 이력 byte로 옮긴다. 거부하면 report에 까닭과 자리를 적는다. 성공한 byte는
// ReadTextHistory가 받는다(할당 실패 말고는 실패하지 않는다).
class TextJsonToHistory {
public:
    TextJsonToHistory(Array<uint8>& out, TextJsonReport& report) noexcept
        : out_(out), writer_(out), report_(report) {
    }

    // value를 role 자리의 노드로 읽는다.
    Result<void> Node(JsonValue value, TextHistoryRole role, uint32 depth) noexcept {
        if (depth > MaxTextHistoryDepth) {
            return TooLarge(value, "the text is nested too deeply");
        }

        if (nodes_ == MaxTextHistoryNodes) {
            return TooLarge(value, "the text has too many parts");
        }

        ++nodes_;
        if (value.IsString()) {
            return InvariantNode(value, role);
        }

        if (!value.IsObject()) {
            return Reject(value, "expected a string or a text object");
        }

        const TextJsonShape* shape = FindTextJsonShape(value);
        if (!shape) {
            return Reject(value, "unknown text object");
        }

        if (!TagFitsRole(shape->tag, role)) {
            return Reject(value, "this kind of text cannot be used here");
        }

        if (shape->tag != TextHistoryTag::CurrencyAmount && value.Size() != shape->memberCount) {
            return Reject(value, "the text object has missing or unknown members");
        }

        if (auto written = Object(value, value.Find(shape->key), shape->tag, depth); !written) {
            return written;
        }

        return Status(value);
    }

    // Localized 객체의 멤버를 읽는다(필드 자리의 잎도 쓴다).
    Result<void> LocalizedMembers(JsonValue value, TextId& id, uint64& revision,
                                  StringView& source) noexcept {
        const JsonValue idValue = value.Find(JsonIdKey);
        const JsonValue revisionValue = value.Find(JsonRevisionKey);
        const JsonValue sourceValue = value.Find(JsonSourceKey);
        if (value.Size() != 3 || !idValue.IsString() || !revisionValue.IsNumber() ||
            !sourceValue.IsString()) {
            return Reject(value, "expected exactly \"id\", \"revision\" and \"source\"");
        }

        if (!ParseTextJsonId(idValue.GetString(), id) || id == TextId{}) {
            return Reject(idValue, "expected a non-zero lowercase text id");
        }

        const auto parsed = revisionValue.TryGetUInt64();
        if (!parsed || parsed.Value() == 0) {
            return Reject(revisionValue, "expected a revision of 1 or more");
        }

        revision = parsed.Value();
        source = sourceValue.GetString();
        return Result<void>::Success();
    }

    // 코드 문구 객체의 멤버를 읽는다(필드 자리의 잎도 쓴다).
    Result<void> CodeTextMembers(JsonValue value, StringView& key, StringView& source) noexcept {
        const JsonValue keyValue = value.Find(JsonCodeKey);
        const JsonValue sourceValue = value.Find(JsonSourceKey);
        if (value.Size() != 2 || !keyValue.IsString() || !sourceValue.IsString()) {
            return Reject(value, "expected exactly \"key\" and \"source\"");
        }

        key = keyValue.GetString();
        if (!IsValidTextKey(key)) {
            return Reject(keyValue, "invalid code text key");
        }

        source = sourceValue.GetString();
        return Result<void>::Success();
    }

    Result<void> Reject(JsonValue value, StringView problem) noexcept {
        return Stop(value, problem, ErrorCode::InvalidArgument);
    }

    Result<void> TooLarge(JsonValue value, StringView problem) noexcept {
        return Stop(value, problem, ErrorCode::CapacityExceeded);
    }

private:
    Result<void> Stop(JsonValue value, StringView problem, ErrorCode error) noexcept {
        report_.problem = problem;
        report_.position = value.Position();
        return Result<void>::Failure(error);
    }

    void Tag(TextHistoryTag tag) noexcept {
        writer_.WriteU8(static_cast<uint8>(tag));
    }

    // 지금까지 쓴 byte의 한도와 할당 실패를 본다.
    Result<void> Status(JsonValue value) noexcept {
        if (writer_.Failed()) {
            return writer_.Status();
        }

        return out_.Size() > MaxTextHistoryBytes ? TooLong(value) : Result<void>::Success();
    }

    Result<void> TooLong(JsonValue value) noexcept {
        return TooLarge(value, "the text is too long");
    }

    Result<void> Source(JsonValue value, StringView source) noexcept {
        if (source.ByteCount() > MaxTextHistoryBytes) {
            return TooLong(value);
        }

        writer_.WriteU32LE(static_cast<uint32>(source.ByteCount()));
        writer_.WriteBytes(TextHistoryBytes(source));
        return Status(value);
    }

    void ShortString(StringView text) noexcept {
        writer_.WriteU8(static_cast<uint8>(text.ByteCount()));
        writer_.WriteBytes(TextHistoryBytes(text));
    }

    // 문자열 하나로 적은 번역하지 않는 문구다. 문구 수집기가 문구 호출로 읽지 않게 이름을
    // Invariant로 두지 않는다.
    Result<void> InvariantNode(JsonValue value, TextHistoryRole role) noexcept {
        const StringView source = value.GetString();
        if (role == TextHistoryRole::CaseSource && source.IsEmpty()) {
            return Reject(value, "the text to change the case of is empty");
        }

        Tag(TextHistoryTag::Invariant);
        return Source(value, source);
    }

    // 꼴이 정해진 객체 value의 내용이다. first는 꼴을 가린 멤버다.
    Result<void> Object(JsonValue value, JsonValue first, TextHistoryTag tag,
                        uint32 depth) noexcept {
        switch (tag) {
        case TextHistoryTag::Localized: {
            TextId id;
            uint64 revision = 0;
            StringView source;
            if (auto read = LocalizedMembers(value, id, revision, source); !read) {
                return read;
            }

            Tag(tag);
            writer_.WriteU64LE(id.high);
            writer_.WriteU64LE(id.low);
            writer_.WriteU64LE(revision);
            return Source(value, source);
        }
        case TextHistoryTag::CodeLiteral: {
            StringView key;
            StringView source;
            if (auto read = CodeTextMembers(value, key, source); !read) {
                return read;
            }

            Tag(tag);
            ShortString(key);
            return Source(value, source);
        }
        case TextHistoryTag::Format:
            return Format(value, first, depth);
        case TextHistoryTag::Integer:
        case TextHistoryTag::SignedNumber: {
            const auto number = first.TryGetInt64();
            if (!number) {
                return Reject(first, "expected a signed 64-bit integer");
            }

            Signed(tag, number.Value());
            return Result<void>::Success();
        }
        case TextHistoryTag::UnsignedNumber: {
            const auto number = first.TryGetUInt64();
            if (!number) {
                return Reject(first, "expected an unsigned 64-bit integer");
            }

            Tag(tag);
            writer_.WriteU64LE(number.Value());
            return Result<void>::Success();
        }
        case TextHistoryTag::RealNumber: {
            double number = 0.0;
            if (auto read = Real(first, number); !read) {
                return read;
            }

            Tag(tag);
            writer_.WriteF64LE(number);
            return Result<void>::Success();
        }
        case TextHistoryTag::UtcTime:
        case TextHistoryTag::WallTime:
            return Time(first, tag);
        case TextHistoryTag::Duration: {
            if (first.IsString()) {
                if (const auto span = TryParseTimeSpan(first.GetString()); span) {
                    Signed(tag, span.Value().Ticks());
                    return Result<void>::Success();
                }
            }

            return Reject(first, "expected a duration such as \"01:30:00\"");
        }
        case TextHistoryTag::CurrencyAmount:
        case TextHistoryTag::CurrencyUnits:
            return Currency(value, first);
        case TextHistoryTag::UpperCase:
        case TextHistoryTag::LowerCase:
            Tag(tag);
            return Node(first, TextHistoryRole::CaseSource, depth + 1);
        case TextHistoryTag::Invariant:
            break;
        }

        platform::Fatal("Unhandled text JSON shape");
    }

    void Signed(TextHistoryTag tag, int64 value) noexcept {
        Tag(tag);
        writer_.WriteLittleEndian<int64>(value);
    }

    Result<void> Format(JsonValue value, JsonValue pattern, uint32 depth) noexcept {
        const JsonValue arguments = value.Find(JsonArgumentsKey);
        if (!arguments.IsObject()) {
            return Reject(value, "expected exactly \"format\" and \"args\"");
        }

        if (arguments.Size() > MaxTextArguments) {
            return TooLarge(arguments, "the text has too many arguments");
        }

        Tag(TextHistoryTag::Format);
        if (auto read = Node(pattern, TextHistoryRole::Pattern, depth + 1); !read) {
            return read;
        }

        // 같은 이름 둘은 JSON 문서가 이미 거부했다(중복 키).
        writer_.WriteU8(static_cast<uint8>(arguments.Size()));
        for (usize index = 0; index < arguments.Size(); ++index) {
            const StringView name = arguments.KeyAt(index);
            const JsonValue argument = arguments.ValueAt(index);
            if (!IsArgumentName(name)) {
                return Reject(argument, "invalid text argument name");
            }

            ShortString(name);
            if (auto read = Node(argument, TextHistoryRole::Argument, depth + 1); !read) {
                return read;
            }
        }

        return Result<void>::Success();
    }

    Result<void> Real(JsonValue value, double& out) noexcept {
        if (value.IsNumber()) {
            const auto number = value.TryGetDouble();
            if (!number) {
                return Result<void>::Failure(number.Error());
            }

            out = number.Value();
            return Result<void>::Success();
        }

        const StringView text = value.IsString() ? value.GetString() : StringView();
        if (text == JsonNan) {
            out = platform::PlatformMath::QuietNaN<double>();
        } else if (text == JsonInfinity) {
            out = platform::PlatformMath::Infinity<double>();
        } else if (text == JsonNegativeInfinity) {
            out = -platform::PlatformMath::Infinity<double>();
        } else {
            return Reject(value, "expected a number (or \"nan\", \"inf\", \"-inf\")");
        }

        return Result<void>::Success();
    }

    Result<void> Time(JsonValue value, TextHistoryTag tag) noexcept {
        const bool wallClock = tag == TextHistoryTag::WallTime;
        const StringView text = value.IsString() ? value.GetString() : StringView();
        if (wallClock && HasTimeZone(text)) {
            return Reject(value, "a wall clock time has no time zone");
        }

        const auto time = TryParseIso8601(text);
        if (!time) {
            return Reject(value, "expected an ISO 8601 date and time");
        }

        Signed(tag, time.Value().Ticks());
        return Result<void>::Success();
    }

    Result<void> Currency(JsonValue value, JsonValue code) noexcept {
        const JsonValue amount = value.Find(JsonAmountKey);
        const JsonValue units = value.Find(JsonMinorUnitsKey);
        const JsonValue digits = value.Find(JsonDigitsKey);
        const bool minorUnits = value.Size() == 3 && units.IsValid() && digits.IsValid();
        if (!code.IsString() || (!minorUnits && !(value.Size() == 2 && amount.IsValid()))) {
            return Reject(value, "expected \"currency\" with \"amount\", or with \"minorUnits\" "
                                 "and \"digits\"");
        }

        if (!TextCurrency::TryFromAmount(0.0, code.GetString())) {
            return Reject(code, "expected a three-letter uppercase currency code");
        }

        if (!minorUnits) {
            double number = 0.0;
            if (auto read = Real(amount, number); !read) {
                return read;
            }

            Tag(TextHistoryTag::CurrencyAmount);
            writer_.WriteBytes(TextHistoryBytes(code.GetString()));
            writer_.WriteF64LE(number);
            return Result<void>::Success();
        }

        const auto unitCount = units.TryGetInt64();
        if (!unitCount) {
            return Reject(units, "expected a signed 64-bit integer");
        }

        const auto digitCount = digits.TryGetUInt64();
        if (!digitCount || digitCount.Value() > MaxTextNumberFractionDigits) {
            return Reject(digits, "the number of minor unit digits is out of range");
        }

        Tag(TextHistoryTag::CurrencyUnits);
        writer_.WriteBytes(TextHistoryBytes(code.GetString()));
        writer_.WriteU8(static_cast<uint8>(digitCount.Value()));
        writer_.WriteLittleEndian<int64>(unitCount.Value());
        return Result<void>::Success();
    }

    Array<uint8>& out_;
    ByteWriter writer_;
    TextJsonReport& report_;
    uint32 nodes_ = 0;
};

// 필드 자리의 문자열이다(빈 문자열은 빈 Text — 명령행과 같다).
Result<Text> ReadInvariantJson(JsonValue value, TextJsonToHistory& reader) noexcept {
    const StringView source = value.GetString();
    if (source.IsEmpty()) {
        return Result<Text>::Success(Text());
    }

    if (source.ByteCount() > MaxTextSourceBytes) {
        return Result<Text>::Failure(reader.TooLarge(value, "the text is too long").Error());
    }

    Text made = Text::FromValue(source);
    // 비어 있는 결과는 문구 allocator 실패다(시험 override).
    if (!made.IsValid()) {
        return Result<Text>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<Text>::Success(Move(made));
}

} // namespace

} // namespace rocks::detail

namespace rocks {

Result<void> WriteTextJson(const Text& text, JsonWriter& writer) noexcept {
    if (IsComposedText(text)) {
        Array<uint8> bytes(TextAllocator());
        if (auto written = WriteTextHistory(text, bytes); !written) {
            return written;
        }

        return detail::TextHistoryToJson(bytes.View(), writer).Node();
    }

    TextPersistentView view;
    if (auto got = text.TryGetPersistentForm(view); !got) {
        return got;
    }

    switch (view.form) {
    case TextPersistentForm::Empty:
        return writer.Null();
    case TextPersistentForm::Invariant:
        return writer.String(view.source);
    case TextPersistentForm::Localized:
        return detail::WriteLocalizedJson(writer, view.id, view.sourceRevision, view.source);
    case TextPersistentForm::CodeLiteral:
        return detail::WriteCodeTextJson(writer, view.key, view.source);
    }

    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<Text> ReadTextJson(JsonValue value, TextJsonReport& report) noexcept {
    report = TextJsonReport{};
    Array<uint8> bytes(TextAllocator());
    detail::TextJsonToHistory reader(bytes, report);
    if (value.IsNull()) {
        return Result<Text>::Success(Text());
    }

    const auto finish = [&](Result<Text> made, usize inputBytes) noexcept {
        if (made) {
            report.inputBytes = inputBytes;
        }

        return made;
    };

    if (value.IsString()) {
        return finish(detail::ReadInvariantJson(value, reader), value.GetString().ByteCount());
    }

    // 잎 객체는 이력이 아니라 자기 형태로 만든다(원문 한도가 이력보다 크다).
    StringView source;
    if (value.Find(detail::JsonCodeKey).IsValid()) {
        StringView key;
        if (auto read = reader.CodeTextMembers(value, key, source); !read) {
            return Result<Text>::Failure(read.Error());
        }

        auto made = Text::CodeLiteral(key, source);
        if (!made && made.Error() != ErrorCode::OutOfMemory) {
            (void)reader.Reject(value, "invalid code text source");
        }

        return finish(Move(made), key.ByteCount() + source.ByteCount());
    }

    if (value.Find(detail::JsonIdKey).IsValid()) {
        TextId id;
        uint64 revision = 0;
        if (auto read = reader.LocalizedMembers(value, id, revision, source); !read) {
            return Result<Text>::Failure(read.Error());
        }

        auto made = Text::Localized(id, revision, source);
        if (!made && made.Error() != ErrorCode::OutOfMemory) {
            (void)reader.Reject(value, "invalid localized text source");
        }

        return finish(Move(made), detail::JsonTextIdBytes + source.ByteCount());
    }

    if (auto read = reader.Node(value, detail::TextHistoryRole::Root, 1); !read) {
        return Result<Text>::Failure(read.Error());
    }

    return finish(ReadTextHistory(bytes.View()), bytes.Size());
}

} // namespace rocks

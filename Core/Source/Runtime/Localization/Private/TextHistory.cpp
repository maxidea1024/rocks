#include "LocalizationInternal.h"
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Time/DateTime.h>
#include <Localization/ReceivedText.h>
#include <Localization/TextHistory.h>
#include <Localization/TextKey.h>

// 조합 이력의 byte 형식이다(TextHistory.h — Docs/Design/Localization 4.9절 "LZ7 구현 규칙").
namespace rocks::detail {

namespace {

// 노드 표지다. 파일·네트워크에 남는 값이라 바꾸지 않고 뒤에만 더한다.
enum class TextHistoryTag : uint8 {
    Invariant = 1,
    Localized = 2,
    CodeLiteral = 3,
    Format = 4,
    Integer = 5,
    SignedNumber = 6,
    UnsignedNumber = 7,
    RealNumber = 8,
    UtcTime = 9,
    WallTime = 10,
    Duration = 11,
    CurrencyAmount = 12,
    CurrencyUnits = 13,
    UpperCase = 14,
    LowerCase = 15
};

// 노드가 놓인 자리다(자리마다 올 수 있는 표지가 다르다).
enum class TextHistoryRole : uint8 {
    Root,
    Pattern,
    Argument,
    // 대소문자를 바꾼 문구의 원본이다.
    CaseSource
};

bool TagFitsRole(TextHistoryTag tag, TextHistoryRole role) noexcept {
    switch (tag) {
    case TextHistoryTag::Invariant:
    case TextHistoryTag::Localized:
    case TextHistoryTag::CodeLiteral:
        return role != TextHistoryRole::Root;
    case TextHistoryTag::Format:
    case TextHistoryTag::Integer:
    case TextHistoryTag::UpperCase:
    case TextHistoryTag::LowerCase:
        return role != TextHistoryRole::Pattern;
    case TextHistoryTag::SignedNumber:
    case TextHistoryTag::UnsignedNumber:
    case TextHistoryTag::RealNumber:
    case TextHistoryTag::UtcTime:
    case TextHistoryTag::WallTime:
    case TextHistoryTag::Duration:
    case TextHistoryTag::CurrencyAmount:
    case TextHistoryTag::CurrencyUnits:
        return role == TextHistoryRole::Argument;
    }

    return false;
}

Span<const uint8> TextHistoryBytes(StringView text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
}

StringView TextHistoryView(Span<const uint8> bytes) noexcept {
    return StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
}

static_assert(MaxTextKeyBytes <= NumericLimits<uint8>::Max(), "Text keys use a u8 length");
static_assert(MaxTextArgumentNameBytes <= NumericLimits<uint8>::Max(),
              "Argument names use a u8 length");
static_assert(MaxTextArguments <= NumericLimits<uint8>::Max(), "Argument counts use a u8");
static_assert(MaxTextHistoryBytes <= NumericLimits<uint32>::Max(), "Sources use a u32 length");
static_assert(MaxTextHistoryBytes <= TextCreateLimits{}.maxSourceBytes,
              "Every source in a history must fit the default Text limits");

class TextHistoryWriter {
public:
    explicit TextHistoryWriter(Array<uint8>& out) noexcept
        : out_(out), writer_(out), start_(out.Size()) {
    }

    Result<void> Write(const TextNode& node, uint32 depth) noexcept {
        if (depth > MaxTextHistoryDepth || nodes_ == MaxTextHistoryNodes) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        ++nodes_;
        switch (node.kind) {
        case TextKind::Invariant:
            Tag(TextHistoryTag::Invariant);
            return Source(node.source.View());
        case TextKind::Localized:
            return Localized(node);
        case TextKind::Format:
            return Format(node, depth);
        case TextKind::Integer:
            Tag(TextHistoryTag::Integer);
            writer_.WriteLittleEndian<int64>(node.signedValue);
            return Status();
        case TextKind::Number:
            Number(node);
            return Status();
        case TextKind::DateTime:
            Tag(node.wallClock ? TextHistoryTag::WallTime : TextHistoryTag::UtcTime);
            writer_.WriteLittleEndian<int64>(node.signedValue);
            return Status();
        case TextKind::Duration:
            Tag(TextHistoryTag::Duration);
            writer_.WriteLittleEndian<int64>(node.signedValue);
            return Status();
        case TextKind::Currency:
            Currency(node.currency);
            return Status();
        case TextKind::CaseMap:
            Tag(node.upperCase ? TextHistoryTag::UpperCase : TextHistoryTag::LowerCase);
            return Write(*node.pattern, depth + 1);
        }

        return Result<void>::Failure(ErrorCode::Unsupported);
    }

private:
    void Tag(TextHistoryTag tag) noexcept {
        writer_.WriteU8(static_cast<uint8>(tag));
    }

    // 쓴 byte의 한도와 할당 실패를 본다.
    Result<void> Status() noexcept {
        if (writer_.Failed()) {
            return writer_.Status();
        }

        return out_.Size() - start_ > MaxTextHistoryBytes
                   ? Result<void>::Failure(ErrorCode::CapacityExceeded)
                   : Result<void>::Success();
    }

    // 원문은 한도를 먼저 본다(FromValue는 이 한도보다 긴 원문도 받는다 — 복사하고 버리지 않게).
    Result<void> Source(StringView source) noexcept {
        if (source.ByteCount() > MaxTextHistoryBytes) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        writer_.WriteU32LE(static_cast<uint32>(source.ByteCount()));
        writer_.WriteBytes(TextHistoryBytes(source));
        return Status();
    }

    void ShortString(StringView text) noexcept {
        writer_.WriteU8(static_cast<uint8>(text.ByteCount()));
        writer_.WriteBytes(TextHistoryBytes(text));
    }

    Result<void> Localized(const TextNode& node) noexcept {
        // 메타데이터 문구(6.2절)는 단독으로도 저장하지 않는다.
        if (!node.patternSyntax) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        if (node.codeLiteral) {
            // id·revision은 키와 지금 원문에서 파생하므로 적지 않는다.
            Tag(TextHistoryTag::CodeLiteral);
            ShortString(node.key.View());
            return Source(node.source.View());
        }

        Tag(TextHistoryTag::Localized);
        writer_.WriteU64LE(node.id.high);
        writer_.WriteU64LE(node.id.low);
        writer_.WriteU64LE(node.sourceRevision);
        return Source(node.source.View());
    }

    Result<void> Format(const TextNode& node, uint32 depth) noexcept {
        Tag(TextHistoryTag::Format);
        if (auto written = Write(*node.pattern, depth + 1); !written) {
            return written;
        }

        writer_.WriteU8(static_cast<uint8>(node.arguments.Size()));
        for (usize index = 0; index < node.arguments.Size(); ++index) {
            const TextArgumentData& argument = node.arguments[index];
            ShortString(argument.name.View());
            if (auto written = Write(*argument.value, depth + 1); !written) {
                return written;
            }
        }

        return Status();
    }

    void Number(const TextNode& node) noexcept {
        switch (node.numberKind) {
        case TextNumberKind::Signed:
            Tag(TextHistoryTag::SignedNumber);
            writer_.WriteLittleEndian<int64>(node.signedValue);
            break;
        case TextNumberKind::Unsigned:
            Tag(TextHistoryTag::UnsignedNumber);
            writer_.WriteU64LE(node.unsignedValue);
            break;
        case TextNumberKind::Real:
            Tag(TextHistoryTag::RealNumber);
            writer_.WriteF64LE(node.realValue);
            break;
        }
    }

    void Currency(const TextCurrency& amount) noexcept {
        Tag(amount.IsMinorUnits() ? TextHistoryTag::CurrencyUnits : TextHistoryTag::CurrencyAmount);
        writer_.WriteBytes(TextHistoryBytes(amount.Code()));
        if (amount.IsMinorUnits()) {
            writer_.WriteU8(amount.UnitDigits());
            writer_.WriteLittleEndian<int64>(amount.MinorUnits());
        } else {
            writer_.WriteF64LE(amount.Amount());
        }
    }

    Array<uint8>& out_;
    ByteWriter writer_;
    usize start_;
    uint32 nodes_ = 0;
};

} // namespace

// 이력이 어디서 왔는지다. 이 프로세스에 없는 키를 알릴지를 정한다.
enum class TextHistoryOrigin : uint8 {
    // 저장한 데이터다. 없는 키는 코드에서 지운 문구라 한 번 알린다(Text::CodeLiteral).
    Stored,
    // 네트워크 상대가 보냈다. 키를 지어낼 수 있어 알리지도 기록하지도 않는다(ReceivedText.h).
    Received
};

// Text의 friend다(노드를 읽고, 만든 노드를 Text로 돌려준다).
class TextHistoryCodec {
public:
    static const TextNode* Node(const Text& text) noexcept {
        return text.node_;
    }

    TextHistoryCodec(Span<const uint8> bytes, TextHistoryOrigin origin) noexcept
        : reader_(bytes), origin_(origin) {
    }

    // 이력 하나를 Text로 만든다.
    static Result<Text> Make(Span<const uint8> bytes, TextHistoryOrigin origin) noexcept {
        TextHistoryCodec codec(bytes, origin);
        Text made;
        if (auto read = codec.Run(&made); !read) {
            return Result<Text>::Failure(read.Error());
        }

        return Result<Text>::Success(Move(made));
    }

    // 받은 코드 문구다. 검사와 읽기 순서(intern, 등록부, 함께 온 원문)는 Text::CodeLiteral과 같다.
    static Result<Text> ReceivedCodeText(StringView key, StringView source) noexcept {
        if (!IsValidTextKey(key)) {
            return Result<Text>::Failure(ErrorCode::InvalidArgument);
        }

        if (source.ByteCount() > TextCreateLimits{}.maxSourceBytes) {
            return Result<Text>::Failure(ErrorCode::CapacityExceeded);
        }

        if (auto valid = source.ValidateUtf8(); !valid) {
            return Result<Text>::Failure(valid.Error());
        }

        auto found = Text::FindCodeText(key);
        if (found || found.Error() != ErrorCode::NotFound) {
            return found;
        }

        return Text::NewCodeText(key, source);
    }

    // 이력 하나를 끝까지 읽는다. out이 null이면 검사만 한다.
    Result<void> Run(Text* out) noexcept {
        if (reader_.Size() > MaxTextHistoryBytes) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        if (auto read = Read(TextHistoryRole::Root, 1, out); !read) {
            return read;
        }

        return reader_.AtEnd() ? Result<void>::Success() : Corrupt();
    }

private:
    static Result<void> Corrupt() noexcept {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    static TextNode* Release(Text& text) noexcept {
        TextNode* node = text.node_;
        text.node_ = nullptr;
        return node;
    }

    static Result<void> Adopt(Result<TextNode*> made, Text& out) noexcept {
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        out = Text(made.Value());
        return Result<void>::Success();
    }

    static Result<void> Adopt(Result<Text> made, Text& out) noexcept {
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        out = Move(made.Value());
        return Result<void>::Success();
    }

    Result<void> Read(TextHistoryRole role, uint32 depth, Text* out) noexcept {
        if (depth > MaxTextHistoryDepth || nodes_ == MaxTextHistoryNodes) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        ++nodes_;
        const auto tag = static_cast<TextHistoryTag>(reader_.ReadU8());
        if (reader_.Failed() || !TagFitsRole(tag, role)) {
            return Corrupt();
        }

        switch (tag) {
        case TextHistoryTag::Invariant:
            return ReadInvariant(role, out);
        case TextHistoryTag::Localized:
            return ReadLocalized(out);
        case TextHistoryTag::CodeLiteral:
            return ReadCodeLiteral(out);
        case TextHistoryTag::Format:
            return ReadFormat(depth, out);
        case TextHistoryTag::Integer:
            return ReadSigned(TextKind::Integer, out);
        case TextHistoryTag::SignedNumber:
            return ReadSigned(TextKind::Number, out);
        case TextHistoryTag::UnsignedNumber: {
            const uint64 value = reader_.ReadU64LE();
            if (reader_.Failed()) {
                return Corrupt();
            }

            return out != nullptr ? Adopt(NewUnsignedTextNode(value), *out)
                                  : Result<void>::Success();
        }
        case TextHistoryTag::RealNumber: {
            const double value = reader_.ReadF64LE();
            if (reader_.Failed()) {
                return Corrupt();
            }

            return out != nullptr ? Adopt(NewRealTextNode(value), *out) : Result<void>::Success();
        }
        case TextHistoryTag::UtcTime:
        case TextHistoryTag::WallTime: {
            // DateTime 범위 밖 tick은 손상된 byte다.
            const int64 ticks = reader_.ReadLittleEndian<int64>();
            if (reader_.Failed() || !DateTime::TryFromTicks(ticks)) {
                return Corrupt();
            }

            return out != nullptr
                       ? Adopt(NewDateTimeTextNode(ticks, tag == TextHistoryTag::WallTime), *out)
                       : Result<void>::Success();
        }
        case TextHistoryTag::Duration: {
            const int64 ticks = reader_.ReadLittleEndian<int64>();
            if (reader_.Failed()) {
                return Corrupt();
            }

            return out != nullptr ? Adopt(NewDurationTextNode(ticks), *out)
                                  : Result<void>::Success();
        }
        case TextHistoryTag::CurrencyAmount:
        case TextHistoryTag::CurrencyUnits:
            return ReadCurrency(tag, out);
        case TextHistoryTag::UpperCase:
        case TextHistoryTag::LowerCase:
            return ReadCaseMap(tag == TextHistoryTag::UpperCase, depth, out);
        }

        return Corrupt();
    }

    // 금액이다. 코드 꼴이나 단위 자릿수가 틀리면 손상된 byte다(TextCurrency가 거부한다).
    Result<void> ReadCurrency(TextHistoryTag tag, Text* out) noexcept {
        const StringView code = TextHistoryView(reader_.Take(TextCurrency::CodeBytes));
        auto amount = Result<TextCurrency>::Failure(ErrorCode::CorruptData);
        if (tag == TextHistoryTag::CurrencyUnits) {
            const uint8 unitDigits = reader_.ReadU8();
            const int64 units = reader_.ReadLittleEndian<int64>();
            amount = TextCurrency::TryFromMinorUnits(units, unitDigits, code);
        } else {
            const double value = reader_.ReadF64LE();
            amount = TextCurrency::TryFromAmount(value, code);
        }

        if (reader_.Failed() || !amount) {
            return Corrupt();
        }

        return out != nullptr ? Adopt(NewCurrencyTextNode(amount.Value()), *out)
                              : Result<void>::Success();
    }

    // 대소문자를 바꾼 문구다.
    Result<void> ReadCaseMap(bool upperCase, uint32 depth, Text* out) noexcept {
        Text source;
        if (auto read = Read(TextHistoryRole::CaseSource, depth + 1, out ? &source : nullptr);
            !read || out == nullptr) {
            return read;
        }

        return Adopt(NewCaseMapTextNode(*source.node_, upperCase), *out);
    }

    // 원문(길이 u32 + UTF-8)을 읽는다.
    Result<void> ReadSource(StringView& source) noexcept {
        source = TextHistoryView(reader_.Take(reader_.ReadU32LE()));
        return reader_.Failed() || !source.ValidateUtf8() ? Corrupt() : Result<void>::Success();
    }

    // 빈 원문의 대소문자는 바꾸지 않으므로(Text::ToUpper가 사본을 준다) 그런 byte는 손상이다.
    Result<void> ReadInvariant(TextHistoryRole role, Text* out) noexcept {
        StringView source;
        if (auto read = ReadSource(source); !read) {
            return read;
        }

        if (role == TextHistoryRole::CaseSource && source.IsEmpty()) {
            return Corrupt();
        }

        if (out == nullptr) {
            return Result<void>::Success();
        }

        return Adopt(NewTextSourceNode(TextKind::Invariant, source), *out);
    }

    Result<void> ReadLocalized(Text* out) noexcept {
        TextId id;
        id.high = reader_.ReadU64LE();
        id.low = reader_.ReadU64LE();
        const uint64 revision = reader_.ReadU64LE();
        if (reader_.Failed() || id == TextId{} || revision == 0) {
            return Corrupt();
        }

        StringView source;
        if (auto read = ReadSource(source); !read || out == nullptr) {
            return read;
        }

        return Adopt(Text::Localized(id, revision, source), *out);
    }

    Result<void> ReadCodeLiteral(Text* out) noexcept {
        const StringView key = TextHistoryView(reader_.Take(reader_.ReadU8()));
        if (reader_.Failed() || !IsValidTextKey(key)) {
            return Corrupt();
        }

        StringView source;
        if (auto read = ReadSource(source); !read || out == nullptr) {
            return read;
        }

        return Adopt(origin_ == TextHistoryOrigin::Received ? ReceivedCodeText(key, source)
                                                            : Text::CodeLiteral(key, source),
                     *out);
    }

    Result<void> ReadSigned(TextKind kind, Text* out) noexcept {
        const int64 value = reader_.ReadLittleEndian<int64>();
        if (reader_.Failed()) {
            return Corrupt();
        }

        return out != nullptr ? Adopt(NewSignedTextNode(value, kind), *out)
                              : Result<void>::Success();
    }

    // names_에 적은 자리(이름 길이 byte의 offset)의 이름이다.
    StringView NameAt(uint32 offset) const noexcept {
        const Span<const uint8> bytes = reader_.Source();
        return TextHistoryView(bytes.Slice(usize{offset} + 1, bytes[offset]));
    }

    // 인자 이름을 읽어 규칙과 (firstName부터의) 중복을 보고 names_에 적는다.
    Result<void> ReadName(uint32 firstName, StringView& name) noexcept {
        if (nameCount_ == MaxTextHistoryNodes) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        const auto offset = static_cast<uint32>(reader_.Position());
        name = TextHistoryView(reader_.Take(reader_.ReadU8()));
        if (reader_.Failed() || !IsArgumentName(name)) {
            return Corrupt();
        }

        for (uint32 index = firstName; index < nameCount_; ++index) {
            if (NameAt(names_[index]) == name) {
                return Corrupt();
            }
        }

        names_[nameCount_++] = offset;
        return Result<void>::Success();
    }

    // pattern의 인자 집합과 대조하지 않는다(TextHistory.h ReadTextHistory — 데이터 때문에
    // Text::Format의 계약 Fatal이 나면 안 된다).
    Result<void> ReadFormat(uint32 depth, Text* out) noexcept {
        Text pattern;
        if (auto read = Read(TextHistoryRole::Pattern, depth + 1, out ? &pattern : nullptr);
            !read) {
            return read;
        }

        const uint32 count = reader_.ReadU8();
        if (reader_.Failed() || count > MaxTextArguments) {
            return Corrupt();
        }

        // 중간에 실패하면 owned의 소멸이 이어 붙인 자식까지 반환한다.
        Text owned;
        if (out != nullptr) {
            if (auto made = Adopt(NewTextNode(TextKind::Format), owned); !made) {
                return made;
            }

            owned.node_->pattern = Release(pattern);
            if (auto reserved = owned.node_->arguments.TryReserve(count); !reserved) {
                return reserved;
            }
        }

        const uint32 firstName = nameCount_;
        for (uint32 index = 0; index < count; ++index) {
            StringView name;
            if (auto read = ReadName(firstName, name); !read) {
                return read;
            }

            Text value;
            if (auto read = Read(TextHistoryRole::Argument, depth + 1, out ? &value : nullptr);
                !read) {
                return read;
            }

            if (out == nullptr) {
                continue;
            }

            auto added = owned.node_->arguments.TryEmplaceBack(*owned.node_->allocator);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            if (auto assigned = added.Value()->name.TryAssign(name); !assigned) {
                return assigned;
            }

            added.Value()->value = Release(value);
        }

        nameCount_ = firstName;
        if (out != nullptr) {
            *out = Move(owned);
        }

        return Result<void>::Success();
    }

    ByteReader reader_;
    TextHistoryOrigin origin_;
    uint32 nodes_ = 0;
    // 지금 읽는 Format들의 인자 이름 자리다(바깥 것부터 쌓는다). 이름마다 값 노드가 따르므로 노드
    // 한도만큼이면 된다. 재귀 칸마다 두지 않아 호출 스택이 작다.
    uint32 nameCount_ = 0;
    uint32 names_[MaxTextHistoryNodes];
};

} // namespace rocks::detail

namespace rocks {

bool IsComposedText(const Text& text) noexcept {
    // 게시된 노드는 불변이므로 잠그지 않고 읽는다.
    const detail::TextNode* node = detail::TextHistoryCodec::Node(text);
    return node != nullptr &&
           (node->kind == detail::TextKind::Format || node->kind == detail::TextKind::Integer ||
            node->kind == detail::TextKind::CaseMap);
}

Result<void> WriteTextHistory(const Text& text, Array<uint8>& out) noexcept {
    if (!IsComposedText(text)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const usize start = out.Size();
    detail::TextHistoryWriter writer(out);
    auto written = writer.Write(*detail::TextHistoryCodec::Node(text), 1);
    if (!written) {
        (void)out.TryRemoveAt(start, out.Size() - start);
    }

    return written;
}

Result<void> CheckTextHistory(Span<const uint8> bytes) noexcept {
    // 검사는 키를 찾지 않으므로 출처와 무관하다.
    detail::TextHistoryCodec codec(bytes, detail::TextHistoryOrigin::Stored);
    return codec.Run(nullptr);
}

Result<Text> ReadTextHistory(Span<const uint8> bytes) noexcept {
    return detail::TextHistoryCodec::Make(bytes, detail::TextHistoryOrigin::Stored);
}

Result<Text> ReadReceivedCodeText(StringView key, StringView receivedSource) noexcept {
    return detail::TextHistoryCodec::ReceivedCodeText(key, receivedSource);
}

Result<Text> ReadReceivedTextHistory(Span<const uint8> bytes) noexcept {
    return detail::TextHistoryCodec::Make(bytes, detail::TextHistoryOrigin::Received);
}

} // namespace rocks

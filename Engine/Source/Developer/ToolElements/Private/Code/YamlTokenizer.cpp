#include <ToolElements/Code/YamlTokenizer.h>

#include "CodeTokenScan.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <ToolElements/Code/CodeTokenizer.h>

namespace rocks::ui {

namespace {

enum class YamlMode : uint32 {
    Plain,
    // |나 > 다음의 여러 줄 글이다.
    Block,
    DoubleQuoted,
    SingleQuoted
};

// 줄 사이로 잇는 것이다. uint32 하나에 담는다: 아래 2 bit는 mode, 다음 6 bit는 []와 {}의 깊이,
// 나머지는 여러 줄 글의 부모가 들여 쓴 칸이다.
struct YamlLineState {
    static constexpr uint32 ModeBits = 2;
    static constexpr uint32 DepthBits = 6;
    static constexpr uint32 MaxDepth = (1u << DepthBits) - 1;
    static constexpr uint32 MaxIndent = (1u << (32 - ModeBits - DepthBits)) - 1;

    YamlMode mode = YamlMode::Plain;
    uint32 depth = 0;
    uint32 indent = 0;

    static YamlLineState Unpack(uint32 value) noexcept {
        return {.mode = static_cast<YamlMode>(value & ((1u << ModeBits) - 1)),
                .depth = (value >> ModeBits) & MaxDepth,
                .indent = value >> (ModeBits + DepthBits)};
    }

    uint32 Pack() const noexcept {
        return static_cast<uint32>(mode) | (depth << ModeBits) | (indent << (ModeBits + DepthBits));
    }
};

bool IsYamlBreak(StringView line, usize at) noexcept {
    return at >= line.ByteCount() || IsCodeSpace(line.Data()[at]);
}

bool IsYamlFlowByte(char value) noexcept {
    return value == ',' || value == '[' || value == ']' || value == '{' || value == '}';
}

// at의 콜론이 키를 끝내는지다.
bool EndsYamlKey(StringView line, usize at, bool flow) noexcept {
    return at < line.ByteCount() && line.Data()[at] == ':' &&
           (IsYamlBreak(line, at + 1) || (flow && IsYamlFlowByte(line.Data()[at + 1])));
}

// 따옴표 없는 글의 끝이다. 뒤의 공백은 넣지 않는다.
usize FindYamlPlainEnd(StringView line, usize at, bool flow) noexcept {
    usize end = at;
    for (usize next = at; next < line.ByteCount(); ++next) {
        const char value = line.Data()[next];
        if ((value == '#' && next > at && IsCodeSpace(line.Data()[next - 1])) ||
            EndsYamlKey(line, next, flow) || (flow && IsYamlFlowByte(value))) {
            break;
        }

        if (!IsCodeSpace(value)) {
            end = next + 1;
        }
    }

    // 첫 글자는 늘 먹어 앞으로 나아간다.
    return end > at ? end : at + 1;
}

bool IsYamlNumber(StringView word) noexcept {
    const char* data = word.Data();
    usize at = data[0] == '+' || data[0] == '-' ? 1 : 0;
    const StringView rest = word.SliceBytes(at, word.ByteCount() - at);
    if (rest == ".inf" || rest == ".Inf" || rest == ".INF" || word == ".nan" || word == ".NaN" ||
        word == ".NAN") {
        return true;
    }

    const bool starts = at < word.ByteCount() &&
                        (IsCodeDigit(data[at]) || (data[at] == '.' && at + 1 < word.ByteCount() &&
                                                   IsCodeDigit(data[at + 1])));
    if (!starts || FindNumberEnd(word, at) != word.ByteCount()) {
        return false;
    }

    // 1.2.3이나 3abc는 글이다.
    const bool prefixed = IsCodePair(word, at, '0', 'x') || IsCodePair(word, at, '0', 'o');
    usize dots = 0;
    for (at += prefixed ? 2 : 0; at < word.ByteCount(); ++at) {
        const char value = data[at];
        const char lower = static_cast<char>(value | 0x20);
        const bool isHex = prefixed && lower >= 'a' && lower <= 'f';
        dots += value == '.' ? 1 : 0;
        if (!IsCodeDigit(value) && value != '.' && value != '_' && lower != 'e' && value != '+' &&
            value != '-' && !isHex) {
            return false;
        }
    }

    return dots <= 1;
}

bool IsYamlKeyword(StringView word) noexcept {
    return word == "~" || word == "true" || word == "True" || word == "TRUE" || word == "false" ||
           word == "False" || word == "FALSE" || word == "null" || word == "Null" || word == "NULL";
}

// 작은따옴표 글은 '' 말고 이스케이프가 없다.
QuotedEnd FindYamlQuotedEnd(StringView line, usize at, bool isDouble) noexcept {
    QuotedEnd found = FindQuotedEndFrom(line, at, isDouble ? '"' : '\'', isDouble);
    while (!isDouble && found.closed && found.end < line.ByteCount() &&
           line.Data()[found.end] == '\'') {
        found = FindQuotedEndFrom(line, found.end + 1, '\'', false);
    }

    return found;
}

// 여러 줄 글의 머리(|, >와 뒤의 +, -, 숫자)의 끝이다. 머리가 아니면 at이다.
usize FindYamlBlockHeaderEnd(StringView line, usize at) noexcept {
    usize end = at + 1;
    while (end < line.ByteCount() &&
           (IsCodeDigit(line.Data()[end]) || line.Data()[end] == '+' || line.Data()[end] == '-')) {
        ++end;
    }

    const usize next = SkipCodeSpaces(line, end);
    const bool ends = next == line.ByteCount() || (next > end && line.Data()[next] == '#');
    return ends ? end : at;
}

class YamlTokenizer final : public CodeTokenizer {
public:
    Result<uint32> TokenizeLine(StringView line, uint32 state,
                                Array<CodeToken>& out) const noexcept override;

    StringView LineComment() const noexcept override {
        return "#";
    }

private:
    // at에서 시작하는 조각 하나의 끝과 종류다. indent는 이 줄에서 가장 안쪽 부모의 칸이다.
    static usize ReadToken(StringView line, usize at, YamlLineState& state, uint32& indent,
                           CodeTokenKind& kind) noexcept;
};

usize YamlTokenizer::ReadToken(StringView line, usize at, YamlLineState& state, uint32& indent,
                               CodeTokenKind& kind) noexcept {
    const char value = line.Data()[at];
    const uint32 column = static_cast<uint32>(math::Min<usize>(at, YamlLineState::MaxIndent));
    const bool flow = state.depth > 0;
    if (IsCodeSpace(value)) {
        kind = CodeTokenKind::Text;
        return SkipCodeSpaces(line, at);
    }

    if (value == '#' && (at == 0 || IsCodeSpace(line.Data()[at - 1]))) {
        kind = CodeTokenKind::Comment;
        return line.ByteCount();
    }

    const bool marker =
        at == 0 && (line.StartsWith("---") || line.StartsWith("...")) && IsYamlBreak(line, 3);
    if (marker || (at == 0 && value == '%')) {
        kind = CodeTokenKind::Preprocessor;
        return marker ? 3 : line.ByteCount();
    }

    if (value == '"' || value == '\'') {
        const QuotedEnd found = FindYamlQuotedEnd(line, at + 1, value == '"');
        const usize after = SkipCodeSpaces(line, found.end);
        const bool isKey = found.closed && after < line.ByteCount() && line.Data()[after] == ':';
        kind = isKey ? CodeTokenKind::Property : CodeTokenKind::String;
        indent = isKey ? column : indent;
        if (!found.closed) {
            state.mode = value == '"' ? YamlMode::DoubleQuoted : YamlMode::SingleQuoted;
        }

        return found.end;
    }

    kind = CodeTokenKind::Operator;
    if (value == '[' || value == '{') {
        state.depth = math::Min(state.depth + 1, YamlLineState::MaxDepth);
        return at + 1;
    }

    if (flow && (value == ']' || value == '}' || value == ',')) {
        state.depth -= value == ',' ? 0 : 1;
        return at + 1;
    }

    if ((value == '-' || value == '?' || value == ':') &&
        (IsYamlBreak(line, at + 1) || (flow && value == ':'))) {
        indent = value == '-' ? column : indent;
        return at + 1;
    }

    if (!flow && (value == '|' || value == '>')) {
        if (const usize end = FindYamlBlockHeaderEnd(line, at); end != at) {
            state.mode = YamlMode::Block;
            state.indent = indent;
            return end;
        }
    }

    if ((value == '&' || value == '*' || value == '!') && !IsYamlBreak(line, at + 1)) {
        kind = CodeTokenKind::Type;
        usize end = at + 1;
        while (!IsYamlBreak(line, end) && !(flow && IsYamlFlowByte(line.Data()[end]))) {
            ++end;
        }

        return end;
    }

    const usize end = FindYamlPlainEnd(line, at, flow);
    const StringView word = line.SliceBytes(at, end - at);
    if (EndsYamlKey(line, SkipCodeSpaces(line, end), flow)) {
        kind = CodeTokenKind::Property;
        indent = column;
    } else if (IsYamlKeyword(word)) {
        kind = CodeTokenKind::Keyword;
    } else {
        kind = IsYamlNumber(word) ? CodeTokenKind::Number : CodeTokenKind::String;
    }

    return end;
}

Result<uint32> YamlTokenizer::TokenizeLine(StringView line, uint32 packed,
                                           Array<CodeToken>& out) const noexcept {
    const usize first = out.Size();
    YamlLineState state = YamlLineState::Unpack(packed);
    const usize margin = SkipCodeSpaces(line, 0);
    if (state.mode == YamlMode::Block) {
        // 빈 줄은 글의 일부다. 부모보다 더 들여 쓰지 않은 줄에서 끝난다.
        if (margin == line.ByteCount() || margin > state.indent) {
            Result<void> added = Result<void>::Success();
            if (margin > 0) {
                added = AddCodeToken(out, first, margin, CodeTokenKind::Text);
            }

            if (added && margin < line.ByteCount()) {
                added = AddCodeToken(out, first, line.ByteCount(), CodeTokenKind::String);
            }

            return added ? Result<uint32>::Success(packed) : Result<uint32>::Failure(added.Error());
        }

        state = {};
    }

    uint32 indent = static_cast<uint32>(math::Min<usize>(margin, YamlLineState::MaxIndent));
    usize at = 0;
    while (at < line.ByteCount()) {
        CodeTokenKind kind = CodeTokenKind::String;
        usize end = 0;
        if (state.mode == YamlMode::DoubleQuoted || state.mode == YamlMode::SingleQuoted) {
            const QuotedEnd found =
                FindYamlQuotedEnd(line, at, state.mode == YamlMode::DoubleQuoted);
            end = found.end;
            state.mode = found.closed ? YamlMode::Plain : state.mode;
        } else {
            end = ReadToken(line, at, state, indent, kind);
        }

        if (auto added = AddCodeToken(out, first, end, kind); !added) {
            return Result<uint32>::Failure(added.Error());
        }

        at = end;
    }

    return Result<uint32>::Success(state.Pack());
}

} // namespace

Result<SharedPtr<const CodeTokenizer>> MakeYamlTokenizer(Allocator& allocator) noexcept {
    using Out = Result<SharedPtr<const CodeTokenizer>>;
    auto made = SharedPtr<YamlTokenizer>::TryMake(allocator);
    return made ? Out::Success(SharedPtr<const CodeTokenizer>(Move(made.Value())))
                : Out::Failure(made.Error());
}

} // namespace rocks::ui

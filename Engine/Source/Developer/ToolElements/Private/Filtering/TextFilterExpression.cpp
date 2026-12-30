#include <ToolElements/Filtering/TextFilterExpression.h>

#include "FilterText.h"

#include <Core/Optional.h>

namespace rocks::ui {

namespace {

enum class FilterTokenKind : uint8 {
    Text,
    Open,
    Close,
    Compare,
    Or,
    And,
    Not,
    Call
};

struct FilterToken {
    FilterTokenKind kind = FilterTokenKind::Text;
    TextFilterComparison comparison = TextFilterComparison::Equal;
    // 원문 byte 범위다(오류 자리·함수 인자).
    usize position = 0;
    usize end = 0;
    // Text: 글자 번호. Call: 함수 번호.
    uint32 index = 0;
    // Call: 인자 글자 번호.
    uint32 argument = 0;
};

// 기호 연산자 표다(UE TextFilterExpressionEvaluator.cpp 22–34행 — 긴 것부터, UE 정의 순서).
struct FilterSymbol {
    StringView text;
    FilterTokenKind kind;
    TextFilterComparison comparison;
};

constexpr FilterSymbol FilterComparisonSymbols[] = {
    {"<=", FilterTokenKind::Compare, TextFilterComparison::LessOrEqual},
    {"<:", FilterTokenKind::Compare, TextFilterComparison::LessOrEqual},
    {"<", FilterTokenKind::Compare, TextFilterComparison::Less},
    {">=", FilterTokenKind::Compare, TextFilterComparison::GreaterOrEqual},
    {">:", FilterTokenKind::Compare, TextFilterComparison::GreaterOrEqual},
    {">", FilterTokenKind::Compare, TextFilterComparison::Greater},
    {"!=", FilterTokenKind::Compare, TextFilterComparison::NotEqual},
    {"!:", FilterTokenKind::Compare, TextFilterComparison::NotEqual},
    {"==", FilterTokenKind::Compare, TextFilterComparison::Equal},
    {"=", FilterTokenKind::Compare, TextFilterComparison::Equal},
    {":", FilterTokenKind::Compare, TextFilterComparison::Equal},
};

constexpr FilterSymbol FilterLogicSymbols[] = {
    {"||", FilterTokenKind::Or, TextFilterComparison::Equal},
    {"|", FilterTokenKind::Or, TextFilterComparison::Equal},
    {"&&", FilterTokenKind::And, TextFilterComparison::Equal},
    {"&", FilterTokenKind::And, TextFilterComparison::Equal},
    {"!", FilterTokenKind::Not, TextFilterComparison::Equal},
};

// 낱말 연산자다(대문자 — 뒤가 공백이나 '('일 때만, UE "OR "·"OR(").
struct FilterWord {
    StringView text;
    FilterTokenKind kind;
};

constexpr FilterWord FilterWordOperators[] = {
    {"OR", FilterTokenKind::Or},
    {"AND", FilterTokenKind::And},
    {"NOT", FilterTokenKind::Not},
};

// 글자 변형 표지다(UE CreateTextTokenFromUnquotedString).
constexpr char FilterExactMark = '+';
constexpr char FilterInvertMark = '-';
constexpr StringView FilterAnchorMark = "...";

// 글자 낱말을 끊는 byte다(UE Basic·ComplexTextBreakingCharacters — 공백은 따로).
bool IsFilterBreak(char c, TextFilterMode mode) noexcept {
    if (c == '(' || c == ')' || c == '!' || c == '&' || c == '|') {
        return true;
    }

    return mode == TextFilterMode::Complex && (c == '=' || c == ':' || c == '<' || c == '>');
}

bool IsFilterBoundary(StringView text, usize at, TextFilterMode mode) noexcept {
    return at >= text.ByteCount() || detail::FilterSpaceLength(text, at) > 0 ||
           IsFilterBreak(text.Data()[at], mode);
}

bool IsFilterDigit(char c) noexcept {
    return c >= '0' && c <= '9';
}

// 낱말 글자 byte다(ASCII 영숫자·비ASCII UTF-8 byte — 홑따옴표가 아포스트로피인지 본다).
bool IsFilterWordByte(char c) noexcept {
    const auto byte = static_cast<unsigned char>(c);
    return IsFilterDigit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || byte >= 0x80;
}

// Complex 방식의 수 낱말 길이다([+-]숫자[.숫자] 뒤가 경계일 때 — 아니면 0, UE ConsumeNumber).
usize FilterNumberLength(StringView text, usize at, TextFilterMode mode) noexcept {
    usize end = at;
    if (end < text.ByteCount() && (text.Data()[end] == '+' || text.Data()[end] == '-')) {
        ++end;
    }

    const usize digits = end;
    while (end < text.ByteCount() && IsFilterDigit(text.Data()[end])) {
        ++end;
    }

    if (end == digits) {
        return 0;
    }

    if (end < text.ByteCount() && text.Data()[end] == '.') {
        ++end;
        while (end < text.ByteCount() && IsFilterDigit(text.Data()[end])) {
            ++end;
        }
    }

    return IsFilterBoundary(text, end, mode) ? end - at : 0;
}

// 낱말 연산자 길이다(대소문자 그대로 — 뒤가 공백·'('가 아니면 0).
usize FilterWordLength(StringView text, usize at, StringView word) noexcept {
    const usize end = at + word.ByteCount();
    if (end >= text.ByteCount() || StringView(text.Data() + at, word.ByteCount()) != word) {
        return 0;
    }

    return text.Data()[end] == '(' || detail::FilterSpaceLength(text, end) > 0 ? word.ByteCount()
                                                                               : 0;
}

// 따옴표 구 안의 `\따옴표`·`\\`를 푼다(UE UnescapeQuotedString).
Result<void> AppendUnescaped(String& out, StringView piece, char quote) noexcept {
    usize run = 0;
    for (usize at = 0; at < piece.ByteCount(); ++at) {
        const char c = piece.Data()[at];
        if (c == '\\' && at + 1 < piece.ByteCount() &&
            (piece.Data()[at + 1] == quote || piece.Data()[at + 1] == '\\')) {
            if (auto appended = out.TryAppend(StringView(piece.Data() + run, at - run));
                !appended) {
                return appended;
            }

            run = at + 1;
            ++at;
        }
    }

    return out.TryAppend(StringView(piece.Data() + run, piece.ByteCount() - run));
}

// 원문 자리의 연산자를 찾는다(UE 정의 순서: 괄호 → 비교 → OR → AND → NOT).
bool MatchFilterOperator(StringView text, usize at, TextFilterMode mode,
                         FilterToken& token) noexcept {
    const char c = text.Data()[at];
    if (c == '(' || c == ')') {
        token.kind = c == '(' ? FilterTokenKind::Open : FilterTokenKind::Close;
        token.end = at + 1;
        return true;
    }

    const auto symbol = [&](const FilterSymbol& entry) noexcept {
        const usize length = entry.text.ByteCount();
        if (at + length > text.ByteCount() || StringView(text.Data() + at, length) != entry.text) {
            return false;
        }

        token.kind = entry.kind;
        token.comparison = entry.comparison;
        token.end = at + length;
        return true;
    };
    if (mode == TextFilterMode::Complex) {
        for (const FilterSymbol& entry : FilterComparisonSymbols) {
            if (symbol(entry)) {
                return true;
            }
        }
    }

    for (const FilterWord& word : FilterWordOperators) {
        if (const usize length = FilterWordLength(text, at, word.text); length > 0) {
            token.kind = word.kind;
            token.end = at + length;
            return true;
        }
    }

    for (const FilterSymbol& entry : FilterLogicSymbols) {
        if (symbol(entry)) {
            return true;
        }
    }

    return false;
}

} // namespace

// 토큰 줄을 식 노드로 만든다(NOT > AND > OR, 비교는 낱말 둘 사이 — 41.1절).
struct TextFilterExpression::Parser {
    Allocator& allocator;
    const Array<FilterToken>& tokens;
    Array<Node>& nodes;
    Array<uint32>& links;
    usize at = 0;
    usize errorPosition = 0;
    bool complex = false;

    Result<uint32> Fail(usize position) noexcept {
        errorPosition = position;
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    Result<uint32> Add(const Node& node) noexcept {
        const auto index = static_cast<uint32>(nodes.Size());
        if (auto added = nodes.TryPushBack(node); !added) {
            return Result<uint32>::Failure(added.Error());
        }

        return Result<uint32>::Success(index);
    }

    Result<uint32> ParseList(uint32 depth, bool any) noexcept {
        const FilterTokenKind joiner = any ? FilterTokenKind::Or : FilterTokenKind::And;
        Array<uint32> items(allocator);
        auto first = any ? ParseList(depth, false) : ParseUnary(depth);
        if (!first) {
            return first;
        }

        if (auto kept = items.TryPushBack(first.Value()); !kept) {
            return Result<uint32>::Failure(kept.Error());
        }

        while (at < tokens.Size() && tokens[at].kind == joiner) {
            const usize joinAt = tokens[at].position;
            ++at;
            if (at >= tokens.Size()) {
                return Fail(joinAt);
            }

            auto next = any ? ParseList(depth, false) : ParseUnary(depth);
            if (!next) {
                return next;
            }

            if (auto kept = items.TryPushBack(next.Value()); !kept) {
                return Result<uint32>::Failure(kept.Error());
            }
        }

        if (items.Size() == 1) {
            return Result<uint32>::Success(items[0]);
        }

        const Node node{.kind = any ? NodeKind::Or : NodeKind::And,
                        .a = static_cast<uint32>(links.Size()),
                        .b = static_cast<uint32>(items.Size())};
        for (const uint32 item : items) {
            if (auto linked = links.TryPushBack(item); !linked) {
                return Result<uint32>::Failure(linked.Error());
            }
        }

        return Add(node);
    }

    Result<uint32> ParseUnary(uint32 depth) noexcept {
        const FilterToken& token = tokens[at];
        if (depth > TextFilterMaxDepth) {
            return Fail(token.position);
        }

        if (token.kind != FilterTokenKind::Not) {
            return ParsePrimary(depth);
        }

        ++at;
        if (at >= tokens.Size()) {
            return Fail(token.position);
        }

        auto child = ParseUnary(depth + 1);
        if (!child) {
            return child;
        }

        return Add({.kind = NodeKind::Not, .a = child.Value()});
    }

    Result<uint32> ParsePrimary(uint32 depth) noexcept {
        const FilterToken& token = tokens[at];
        switch (token.kind) {
        case FilterTokenKind::Open: {
            ++at;
            if (at >= tokens.Size() || tokens[at].kind == FilterTokenKind::Close) {
                return Fail(token.position);
            }

            auto inner = ParseList(depth + 1, true);
            if (!inner) {
                return inner;
            }

            if (at >= tokens.Size() || tokens[at].kind != FilterTokenKind::Close) {
                return Fail(token.position);
            }

            ++at;
            return inner;
        }
        case FilterTokenKind::Call:
            ++at;
            return Add({.kind = NodeKind::Call, .a = token.index, .b = token.argument});
        case FilterTokenKind::Text: {
            ++at;
            if (at >= tokens.Size() || tokens[at].kind != FilterTokenKind::Compare) {
                return Add({.kind = NodeKind::Text, .a = token.index});
            }

            const FilterToken& comparison = tokens[at];
            ++at;
            if (at >= tokens.Size() || tokens[at].kind != FilterTokenKind::Text) {
                return Fail(comparison.position);
            }

            const uint32 value = tokens[at].index;
            ++at;
            complex = true;
            return Add({.kind = NodeKind::Compare,
                        .comparison = comparison.comparison,
                        .a = token.index,
                        .b = value});
        }
        case FilterTokenKind::Close:
        case FilterTokenKind::Compare:
        case FilterTokenKind::Or:
        case FilterTokenKind::And:
        case FilterTokenKind::Not:
            break;
        }

        return Fail(token.position);
    }
};

TextFilterExpression::TextFilterExpression(Allocator& allocator, TextFilterMode mode) noexcept
    : allocator_(allocator), mode_(mode), texts_(allocator), nodes_(allocator), links_(allocator),
      functions_(allocator) {
}

Result<void> TextFilterExpression::AddFunction(StringView name, Function&& function) noexcept {
    if (name.IsEmpty() || !function.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const NamedFunction& existing : functions_) {
        if (EqualsIgnoringAsciiCase(existing.name.View(), name)) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    NamedFunction entry(allocator_);
    if (auto copied = entry.name.TryAssign(name); !copied) {
        return copied;
    }

    entry.function = Move(function);
    return functions_.TryPushBack(Move(entry));
}

Result<void> TextFilterExpression::Parse(StringView text) noexcept {
    Array<Text> texts(allocator_);
    Array<FilterToken> tokens(allocator_);
    usize errorAt = 0;
    // 실패하면 실패 상태(모두 거짓)다 — 반쯤 해석한 식을 남기지 않는다.
    const auto fail = [&](ErrorCode error) noexcept {
        texts_.Clear();
        nodes_.Clear();
        links_.Clear();
        root_ = 0;
        errorPosition_ = errorAt;
        empty_ = false;
        valid_ = false;
        complex_ = false;
        return Result<void>::Failure(error);
    };
    // 글자 하나를 만든다(UE CreateTextTokenFromUnquotedString).
    const auto addText = [&](StringView raw, bool literal) noexcept -> Result<uint32> {
        Text entry(allocator_);
        StringView value = raw;
        if (!literal) {
            if (!value.IsEmpty() && value.Data()[0] == FilterExactMark) {
                entry.mode = TextFilterTextMode::Exact;
                value = StringView(value.Data() + 1, value.ByteCount() - 1);
            } else if (value.ByteCount() > FilterAnchorMark.ByteCount() &&
                       value.StartsWith(FilterAnchorMark)) {
                entry.mode = TextFilterTextMode::EndsWith;
                value = StringView(value.Data() + FilterAnchorMark.ByteCount(),
                                   value.ByteCount() - FilterAnchorMark.ByteCount());
            } else if (value.ByteCount() > FilterAnchorMark.ByteCount() &&
                       value.EndsWith(FilterAnchorMark)) {
                entry.mode = TextFilterTextMode::StartsWith;
                value = StringView(value.Data(), value.ByteCount() - FilterAnchorMark.ByteCount());
            }

            if (!value.IsEmpty() && value.Data()[0] == FilterInvertMark) {
                entry.invert = true;
                value = StringView(value.Data() + 1, value.ByteCount() - 1);
            }

            const char first = value.IsEmpty() ? '\0' : value.Data()[0];
            if (value.ByteCount() > 1 && (first == '"' || first == '\'') &&
                value.Data()[value.ByteCount() - 1] == first) {
                value = StringView(value.Data() + 1, value.ByteCount() - 2);
            }
        }

        if (auto copied = entry.value.TryAssign(value); !copied) {
            return Result<uint32>::Failure(copied.Error());
        }

        const auto index = static_cast<uint32>(texts.Size());
        if (auto added = texts.TryPushBack(Move(entry)); !added) {
            return Result<uint32>::Failure(added.Error());
        }

        return Result<uint32>::Success(index);
    };

    // 1. 낱말로 나눈다(UE Lex).
    bool hasText = false;
    String word(allocator_);
    for (usize at = 0; at < text.ByteCount();) {
        if (const usize space = detail::FilterSpaceLength(text, at); space > 0) {
            at += space;
            continue;
        }

        FilterToken token{.position = at};
        if (!MatchFilterOperator(text, at, mode_, token)) {
            hasText = true;
            token.kind = FilterTokenKind::Text;
            const usize number =
                mode_ == TextFilterMode::Complex ? FilterNumberLength(text, at, mode_) : 0;
            Result<uint32> added = Result<uint32>::Success(0);
            if (number > 0) {
                token.end = at + number;
                added = addText(StringView(text.Data() + at, number), true);
            } else {
                // 따옴표 구는 낱말 안에 이어 붙는다(UE ConsumeTextImpl — 구는 따옴표째 남고, 낱말
                // 전체가 한 구일 때만 따옴표를 뗀다).
                word.Clear();
                usize end = at;
                usize run = at;
                Result<void> built = Result<void>::Success();
                while (built && end < text.ByteCount() && !IsFilterBoundary(text, end, mode_)) {
                    // 큰따옴표는 어디서나, 홑따옴표는 글자(영숫자·비ASCII) 뒤가 아닐 때만 구를
                    // 연다(Player's 같은 아포스트로피는 글자, -'a b'는 구 — UE는 어디서나 열고 짝
                    // 없는 구를 조용히 버린다).
                    const char quote = text.Data()[end];
                    const bool apostrophe =
                        quote == '\'' && end > at && IsFilterWordByte(text.Data()[end - 1]);
                    if ((quote != '"' && quote != '\'') || apostrophe) {
                        ++end;
                        continue;
                    }

                    built = word.TryAppend(StringView(text.Data() + run, end - run));
                    const usize open = end;
                    usize close = open + 1;
                    usize slashes = 0;
                    while (close < text.ByteCount() &&
                           (text.Data()[close] != quote || slashes % 2 != 0)) {
                        slashes = text.Data()[close] == '\\' ? slashes + 1 : 0;
                        ++close;
                    }

                    if (close >= text.ByteCount()) {
                        errorAt = open;
                        return fail(ErrorCode::InvalidArgument);
                    }

                    if (built) {
                        built = AppendUnescaped(
                            word, StringView(text.Data() + open, close + 1 - open), quote);
                    }

                    end = close + 1;
                    run = end;
                }

                if (built) {
                    built = word.TryAppend(StringView(text.Data() + run, end - run));
                }

                if (!built) {
                    return fail(built.Error());
                }

                token.end = end;
                added = addText(word.View(), false);
            }

            if (!added) {
                return fail(added.Error());
            }

            token.index = added.Value();
        }

        if (auto kept = tokens.TryPushBack(token); !kept) {
            return fail(kept.Error());
        }

        at = token.end;
    }

    // 2. 글자 낱말이 없으면 식 전체가 글자 하나다(UE SetFilterText — "OR"만 친 경우).
    if (!tokens.IsEmpty() && !hasText) {
        // 앞뒤 공백을 뗀다(다바이트 공백도 — 앞에서부터 훑어 마지막 글자 byte의 끝을 기억한다).
        usize first = 0;
        while (first < text.ByteCount() && detail::FilterSpaceLength(text, first) > 0) {
            first += detail::FilterSpaceLength(text, first);
        }

        usize last = first;
        for (usize at = first; at < text.ByteCount();) {
            if (const usize space = detail::FilterSpaceLength(text, at); space > 0) {
                at += space;
            } else {
                last = ++at;
            }
        }

        tokens.Clear();
        texts.Clear();
        auto added = addText(StringView(text.Data() + first, last - first), false);
        FilterToken whole{.position = first, .end = last};
        if (added) {
            whole.index = added.Value();
        }

        auto kept = added ? tokens.TryPushBack(whole) : Result<void>::Failure(added.Error());
        if (!kept) {
            return fail(kept.Error());
        }
    }

    // 3. 등록한 함수 이름 바로 뒤 괄호는 호출이다(이름과 '(' 사이 공백 없음 — UE는 공백도 허용해
    //    "rock (a)"를 함수로 읽는다).
    Array<FilterToken> joined(allocator_);
    for (usize i = 0; i < tokens.Size(); ++i) {
        const FilterToken& token = tokens[i];
        Optional<uint32> called;
        if (token.kind == FilterTokenKind::Text && i + 1 < tokens.Size() &&
            tokens[i + 1].kind == FilterTokenKind::Open && tokens[i + 1].position == token.end) {
            for (usize f = 0; f < functions_.Size(); ++f) {
                if (EqualsIgnoringAsciiCase(
                        functions_[f].name.View(),
                        StringView(text.Data() + token.position, token.end - token.position))) {
                    called = static_cast<uint32>(f);
                }
            }
        }

        if (!called) {
            if (auto kept = joined.TryPushBack(token); !kept) {
                return fail(kept.Error());
            }

            continue;
        }

        usize close = i + 1;
        uint32 nesting = 0;
        for (; close < tokens.Size(); ++close) {
            nesting += tokens[close].kind == FilterTokenKind::Open ? 1 : 0;
            if (tokens[close].kind == FilterTokenKind::Close && --nesting == 0) {
                break;
            }
        }

        if (close >= tokens.Size()) {
            errorAt = tokens[i + 1].position;
            return fail(ErrorCode::InvalidArgument);
        }

        const usize inside = tokens[i + 1].end;
        auto argument = addText(
            StringView(text.Data() + inside, tokens[close].position - inside).TrimAscii(), true);
        if (!argument) {
            return fail(argument.Error());
        }

        FilterToken call{.kind = FilterTokenKind::Call,
                         .position = token.position,
                         .end = tokens[close].end,
                         .index = called.Value(),
                         .argument = argument.Value()};
        if (auto kept = joined.TryPushBack(call); !kept) {
            return fail(kept.Error());
        }

        i = close;
    }

    // 4. 나란한 피연산자 사이에 AND를 넣는다(UE: 글자·')' 뒤, 글자·'('·NOT 앞).
    tokens.Clear();
    bool after = false;
    for (const FilterToken& token : joined) {
        const bool operand =
            token.kind == FilterTokenKind::Text || token.kind == FilterTokenKind::Call;
        if (after && (operand || token.kind == FilterTokenKind::Open ||
                      token.kind == FilterTokenKind::Not)) {
            const FilterToken implicit{
                .kind = FilterTokenKind::And, .position = token.position, .end = token.position};
            if (auto kept = tokens.TryPushBack(implicit); !kept) {
                return fail(kept.Error());
            }
        }

        if (auto kept = tokens.TryPushBack(token); !kept) {
            return fail(kept.Error());
        }

        after = operand || token.kind == FilterTokenKind::Close;
    }

    // 5. 노드를 만든다.
    Array<Node> nodes(allocator_);
    Array<uint32> links(allocator_);
    uint32 root = 0;
    bool complex = false;
    if (!tokens.IsEmpty()) {
        Parser parser{.allocator = allocator_, .tokens = tokens, .nodes = nodes, .links = links};
        auto parsed = parser.ParseList(0, true);
        if (parsed && parser.at < tokens.Size()) {
            parsed = parser.Fail(tokens[parser.at].position);
        }

        if (!parsed) {
            errorAt = parser.errorPosition;
            return fail(parsed.Error());
        }

        root = parsed.Value();
        complex = parser.complex;
    }

    texts_ = Move(texts);
    nodes_ = Move(nodes);
    links_ = Move(links);
    root_ = root;
    errorPosition_ = 0;
    empty_ = tokens.IsEmpty();
    valid_ = true;
    complex_ = complex;
    return Result<void>::Success();
}

bool TextFilterExpression::IsEmpty() const noexcept {
    return valid_ && empty_;
}

bool TextFilterExpression::IsValid() const noexcept {
    return valid_;
}

bool TextFilterExpression::IsComplex() const noexcept {
    return complex_;
}

usize TextFilterExpression::ErrorPosition() const noexcept {
    return errorPosition_;
}

bool TextFilterExpression::Evaluate(uint32 index, const TextFilterTarget& target) const noexcept {
    const Node& node = nodes_[index];
    switch (node.kind) {
    case NodeKind::Text: {
        const Text& value = texts_[node.a];
        return target.TestText(value.value.View(), value.mode) != value.invert;
    }
    case NodeKind::Compare: {
        // 키·값 앞 -는 각각 결과를 뒤집는다(UE는 키의 -를 조용히 버린다 — 41.5절).
        const Text& key = texts_[node.a];
        const Text& value = texts_[node.b];
        return (target.TestKey(key.value.View(), value.value.View(), node.comparison, value.mode) !=
                value.invert) != key.invert;
    }
    case NodeKind::Call:
        return functions_[node.a].function.Execute(texts_[node.b].value.View());
    case NodeKind::Not:
        return !Evaluate(node.a, target);
    case NodeKind::And:
        for (uint32 i = 0; i < node.b; ++i) {
            if (!Evaluate(links_[node.a + i], target)) {
                return false;
            }
        }

        return true;
    case NodeKind::Or:
        for (uint32 i = 0; i < node.b; ++i) {
            if (Evaluate(links_[node.a + i], target)) {
                return true;
            }
        }

        return false;
    }

    return false;
}

bool TextFilterExpression::Matches(const TextFilterTarget& target) const noexcept {
    if (!valid_) {
        return false;
    }

    return empty_ || Evaluate(root_, target);
}

} // namespace rocks::ui

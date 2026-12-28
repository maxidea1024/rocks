#include "CodeFormatScan.h"
#include "CodeTextLexer.h"

#include <Localization/TextMemory.h>

namespace rocks {

namespace {

// 이름을 따라가는 깊이 상한이다(`A = B`, `B = C` …와 겹친 조건식). 서로를 가리키는 잘못된 코드에서
// 끝나게 한다.
constexpr uint32 FormatMaxDepth = 32;

// 식별자가 타입 이름이 될 수 없는 낱말이다(`return pattern`은 선언이 아니다).
constexpr StringView FormatKeywords[] = {
    "return",   "co_return", "co_yield", "throw",     "case",   "else",    "do",        "goto",
    "new",      "delete",    "using",    "namespace", "struct", "class",   "enum",      "union",
    "typename", "template",  "operator", "sizeof",    "public", "private", "protected", "friend",
    "const",    "constexpr", "static",   "inline",    "extern", "mutable", "if",        "for",
    "while",    "switch",    "and",      "or",        "not",    "requires"};

// 선언 앞에 오는 지정자다.
constexpr StringView FormatSpecifiers[] = {"const",  "constexpr", "constinit", "static",
                                           "inline", "extern",    "mutable"};

// 괄호 안의 선언이 그 문장에서만 보이는 문이다(나머지는 매개변수 목록이다).
constexpr StringView FormatStatements[] = {"for", "if", "while", "switch"};

bool FormatIsOneOf(StringView word, Span<const StringView> words) noexcept {
    for (const StringView candidate : words) {
        if (word == candidate) {
            return true;
        }
    }

    return false;
}

// 토큰 구간이다(end는 다음 자리).
struct FormatRange {
    usize begin = 0;
    usize end = 0;

    bool IsEmpty() const noexcept {
        return begin >= end;
    }
};

// 이름의 선언이다. position은 이름 토큰이다.
struct FormatDeclaration {
    usize position = IndexNone;
    StringView type;
    bool isConstant = false;
    bool isPointer = false;
};

// 따라간 결과를 담는 곳이다.
struct FormatTarget {
    Array<CodeFormatPattern>& patterns;
    CodeFormatGap& gap;

    void AddGap(CodeFormatGap reason) noexcept {
        gap = gap == CodeFormatGap::None ? reason : gap;
    }
};

class CodeFormatScanner {
public:
    CodeFormatScanner(StringView text, Span<const ScannedCodeText> texts,
                      CodeFormatScanResult& out) noexcept
        : lexer_(text), texts_(texts), out_(out), tokens_(TextAllocator()), match_(TextAllocator()),
          parent_(TextAllocator()) {
    }

    Result<void> Run(bool collectConstants) noexcept {
        if (auto read = ReadTokens(); !read) {
            return read;
        }

        for (usize index = 0; index < tokens_.Size() && status_; ++index) {
            if (tokens_[index].kind != CodeTokenKind::Identifier) {
                continue;
            }

            if (IsWord(index, "Format") && IsPunct(index + 1, "(")) {
                ReadCall(index);
            } else if (collectConstants) {
                ReadConstant(index);
            }
        }

        return Move(status_);
    }

private:
    // ---- 토큰 ----

    // 전처리 줄을 뺀 토큰과 괄호의 짝(match_)·둘러싼 여는 괄호(parent_)를 만든다.
    Result<void> ReadTokens() noexcept {
        Array<usize> open(TextAllocator());
        CodeToken token;
        for (lexer_.Next(token); token.kind != CodeTokenKind::End; lexer_.Next(token)) {
            if (token.kind == CodeTokenKind::Punct && token.firstOnLine &&
                lexer_.TextOf(token) == "#") {
                SkipDirective();
                continue;
            }

            const usize index = tokens_.Size();
            usize parent = open.IsEmpty() ? IndexNone : open[open.Size() - 1];
            usize match = IndexNone;
            const bool closes = IsClosing(token);
            if (closes && parent != IndexNone && Closes(tokens_[parent], token)) {
                match = parent;
                match_[parent] = index;
                parent = parent_[parent];
                (void)open.TryPopBack();
            }

            if (auto pushed = tokens_.TryPushBack(token); !pushed) {
                return pushed;
            }

            if (auto pushed = match_.TryPushBack(match); !pushed) {
                return pushed;
            }

            if (auto pushed = parent_.TryPushBack(parent); !pushed) {
                return pushed;
            }

            if (IsOpening(token)) {
                if (auto pushed = open.TryPushBack(index); !pushed) {
                    return pushed;
                }
            }
        }

        return Result<void>::Success();
    }

    void SkipDirective() noexcept {
        lexer_.StopAtLineEnd(true);
        CodeToken token;
        do {
            lexer_.Next(token);
        } while (token.kind != CodeTokenKind::DirectiveEnd && token.kind != CodeTokenKind::End);

        lexer_.StopAtLineEnd(false);
    }

    char PunctOf(const CodeToken& token) const noexcept {
        return token.kind == CodeTokenKind::Punct && token.end == token.begin + 1
                   ? lexer_.At(token.begin)
                   : '\0';
    }

    bool IsOpening(const CodeToken& token) const noexcept {
        const char c = PunctOf(token);
        return c == '(' || c == '[' || c == '{';
    }

    bool IsClosing(const CodeToken& token) const noexcept {
        const char c = PunctOf(token);
        return c == ')' || c == ']' || c == '}';
    }

    bool Closes(const CodeToken& open, const CodeToken& close) const noexcept {
        const char c = PunctOf(open);
        const char wanted = c == '(' ? ')' : c == '[' ? ']' : '}';
        return PunctOf(close) == wanted;
    }

    StringView TokenAt(usize index) const noexcept {
        return index < tokens_.Size() ? lexer_.TextOf(tokens_[index]) : StringView();
    }

    bool IsPunct(usize index, StringView punct) const noexcept {
        return index < tokens_.Size() && tokens_[index].kind == CodeTokenKind::Punct &&
               TokenAt(index) == punct;
    }

    bool IsIdentifier(usize index) const noexcept {
        return index < tokens_.Size() && tokens_[index].kind == CodeTokenKind::Identifier;
    }

    bool IsWord(usize index, StringView word) const noexcept {
        return IsIdentifier(index) && TokenAt(index) == word;
    }

    // 키워드가 아닌 식별자다.
    bool IsName(usize index) const noexcept {
        return IsIdentifier(index) && !FormatIsOneOf(TokenAt(index), FormatKeywords);
    }

    bool IsMemberAccess(usize index) const noexcept {
        return IsPunct(index, ".") || IsPunct(index, "->");
    }

    // 앞 자리다. 처음이면 IndexNone이다(IndexNone을 넣어도 IndexNone — 모든 확인이 거짓이 된다).
    static usize Before(usize index) noexcept {
        return index == 0 || index == IndexNone ? IndexNone : index - 1;
    }

    // 괄호 묶음을 통째로 지난 다음 자리다.
    usize After(usize index) const noexcept {
        const usize match = match_[index];
        return match != IndexNone && match > index ? match + 1 : index + 1;
    }

    // `NAME =`인지다(`NAME ==`는 아니다).
    bool IsAssigned(usize name) const noexcept {
        return IsPunct(name + 1, "=") && !IsPunct(name + 2, "=");
    }

    // ---- 구간 ----

    // 바깥 괄호를 벗긴다.
    FormatRange Unwrapped(FormatRange range) const noexcept {
        while (!range.IsEmpty() && IsPunct(range.begin, "(") &&
               match_[range.begin] == range.end - 1) {
            ++range.begin;
            --range.end;
        }

        return range;
    }

    // begin부터 맨 바깥 쉼표까지다(없으면 end까지).
    FormatRange NextPart(usize begin, usize end) const noexcept {
        usize index = begin;
        while (index < end && !IsPunct(index, ",")) {
            index = After(index);
        }

        return FormatRange{begin, index < end ? index : end};
    }

    // begin에서 시작한 식의 끝이다(맨 바깥 `,`·`;`·닫는 괄호 앞).
    usize ExpressionEnd(usize begin) const noexcept {
        usize index = begin;
        while (index < tokens_.Size() && !IsPunct(index, ",") && !IsPunct(index, ";") &&
               !IsClosing(tokens_[index])) {
            index = After(index);
        }

        return index < tokens_.Size() ? index : tokens_.Size();
    }

    // `A::B::C`(맨 앞 `::`는 있어도 된다)가 구간 전체인지다. 맞으면 last는 마지막 이름의 자리다.
    bool IsQualifiedName(FormatRange range, usize& last) const noexcept {
        usize index = range.begin;
        if (!range.IsEmpty() && IsPunct(index, "::")) {
            ++index;
        }

        while (index < range.end && IsName(index)) {
            last = index;
            ++index;
            if (index == range.end) {
                return true;
            }

            if (!IsPunct(index, "::")) {
                return false;
            }

            ++index;
        }

        return false;
    }

    // ---- 범위와 선언 ----

    // brace가 namespace의 여는 중괄호인지다.
    bool IsNamespaceBrace(usize brace) const noexcept {
        usize index = Before(brace);
        while (IsPunct(index, "::") || (IsIdentifier(index) && !IsWord(index, "namespace"))) {
            index = Before(index);
        }

        return IsWord(index, "namespace");
    }

    // brace가 클래스 본문의 여는 중괄호면 클래스 이름의 자리다(아니면 IndexNone).
    usize ClassName(usize brace) const noexcept {
        usize keyword = IndexNone;
        usize index = Before(brace);
        while (index != IndexNone && !IsPunct(index, ";") && !IsPunct(index, "{") &&
               !IsPunct(index, "}")) {
            if (IsPunct(index, ")") || IsPunct(index, "=") || IsWord(index, "enum")) {
                return IndexNone;
            }

            // `template <class T> struct X`의 앞 class가 아니라 이름을 가진 뒤의 것이다.
            if (keyword == IndexNone && (IsWord(index, "class") || IsWord(index, "struct"))) {
                keyword = index;
            }

            index = Before(index);
        }

        if (keyword == IndexNone) {
            return IndexNone;
        }

        // 내보내기 매크로(`class ROCKS_X_API Name`)를 지나 기반 목록·`final` 앞의 마지막 이름이다.
        usize name = IndexNone;
        for (usize at = keyword + 1; at < brace && IsIdentifier(at) && !IsWord(at, "final"); ++at) {
            name = at;
        }

        return name;
    }

    // 여는 괄호 open의 선언이 보이는 몸통 [begin, end]다(함수·람다 본문이나 문장 하나). 없으면
    // 거짓이다.
    bool BodyOf(usize open, FormatRange& body) const noexcept {
        const usize close = match_[open];
        if (close == IndexNone) {
            return false;
        }

        bool initializers = false;
        usize index = close + 1;
        while (index < tokens_.Size()) {
            if (IsPunct(index, "{")) {
                // 생성자 초기화 목록의 `b_{x}`는 본문이 아니다.
                if (initializers && (IsIdentifier(index - 1) || IsPunct(index - 1, ">"))) {
                    index = After(index);
                    continue;
                }

                body = FormatRange{index, match_[index]};
                return match_[index] != IndexNone;
            }

            if (IsPunct(index, ";")) {
                body = FormatRange{close, index};
                return true;
            }

            if (IsPunct(index, ",") && !initializers) {
                return false;
            }

            if (IsClosing(tokens_[index])) {
                return false;
            }

            initializers = initializers || IsPunct(index, ":");
            index = After(index);
        }

        return false;
    }

    bool IsStatementParen(usize open) const noexcept {
        const usize before = Before(open);
        return IsIdentifier(before) && FormatIsOneOf(TokenAt(before), FormatStatements);
    }

    // name 자리의 선언이 use에서 보이는지다. namespace 중괄호는 이름을 가리지 않는다.
    bool IsVisible(usize name, usize use) const noexcept {
        usize scope = parent_[name];
        while (scope != IndexNone && IsPunct(scope, "{") && IsNamespaceBrace(scope)) {
            scope = parent_[scope];
        }

        if (scope == IndexNone) {
            return true;
        }

        const usize close = match_[scope];
        if (IsPunct(scope, "{")) {
            return close != IndexNone && close > use;
        }

        if (!IsPunct(scope, "(") || close == IndexNone) {
            return false;
        }

        if (close > use) {
            return IsStatementParen(scope);
        }

        FormatRange body;
        return BodyOf(scope, body) && body.begin < use && use < body.end;
    }

    // name 자리의 식별자가 선언하는 이름이면 그 선언이다(`<타입> [&*const] NAME`).
    bool ReadDeclaration(usize name, FormatDeclaration& declaration) const noexcept {
        declaration = FormatDeclaration{};
        usize index = Before(name);
        while (IsPunct(index, "&") || IsPunct(index, "*") || IsWord(index, "const")) {
            declaration.isPointer = declaration.isPointer || IsPunct(index, "*");
            declaration.isConstant = declaration.isConstant || IsWord(index, "const");
            index = Before(index);
        }

        declaration.position = name;
        if (IsPunct(index, ">")) {
            // `Optional<TextLiteral> x`다(문구로 따라가지 않는다).
            return true;
        }

        if (!IsName(index)) {
            return false;
        }

        declaration.type = TokenAt(index);
        index = Before(index);
        while (IsPunct(index, "::")) {
            index = Before(index);
            index = IsIdentifier(index) ? Before(index) : index;
        }

        while (IsIdentifier(index) && FormatIsOneOf(TokenAt(index), FormatSpecifiers)) {
            declaration.isConstant =
                declaration.isConstant || IsWord(index, "const") || IsWord(index, "constexpr");
            index = Before(index);
        }

        // 선언이 시작할 수 있는 자리다(식의 가운데가 아니다).
        return index == IndexNone || IsPunct(index, "(") || IsPunct(index, ",") ||
               IsPunct(index, ";") || IsPunct(index, "{") || IsPunct(index, "}") ||
               IsPunct(index, ":") || IsPunct(index, ")") || IsPunct(index, "]") ||
               IsPunct(index, ">");
    }

    // 선언한 이름 다음에 올 수 있는 토큰인지다.
    bool EndsDeclaredName(usize name) const noexcept {
        return IsAssigned(name) || IsPunct(name + 1, "{") || IsPunct(name + 1, "[") ||
               IsPunct(name + 1, ",") || IsPunct(name + 1, ")") || IsPunct(name + 1, ";") ||
               IsPunct(name + 1, ":");
    }

    // 한정자 없는 이름 word의, use에서 보이는 가장 가까운 앞 선언이다.
    bool FindNearest(StringView word, usize use, FormatDeclaration& declaration) const noexcept {
        for (usize index = use; index > 0; --index) {
            const usize name = index - 1;
            if (IsWord(name, word) && EndsDeclaredName(name) && IsVisible(name, use) &&
                ReadDeclaration(name, declaration)) {
                return true;
            }
        }

        return false;
    }

    // 범위까지 적은 이름을 out에 둔다. 함수 안의 이름이면 거짓이다.
    bool QualifiedNameOf(usize name, String& out) noexcept {
        Array<usize> scopes(TextAllocator());
        for (usize scope = parent_[name]; scope != IndexNone; scope = parent_[scope]) {
            if (!IsPunct(scope, "{") ||
                (!IsNamespaceBrace(scope) && ClassName(scope) == IndexNone)) {
                return false;
            }

            if (!Keep(scopes.TryPushBack(scope))) {
                return false;
            }
        }

        out.Clear();
        for (usize index = scopes.Size(); index > 0; --index) {
            const usize brace = scopes[index - 1];
            const usize className = ClassName(brace);
            if (className != IndexNone) {
                if (!Keep(out.TryAppend(TokenAt(className))) || !Keep(out.TryAppend("::"))) {
                    return false;
                }

                continue;
            }

            // `namespace a::b {`다(무명이면 더할 것이 없다).
            usize begin = brace;
            while (!IsWord(begin - 1, "namespace")) {
                --begin;
            }

            for (usize at = begin; at < brace; ++at) {
                if (IsIdentifier(at) && !IsWord(at, "inline") &&
                    (!Keep(out.TryAppend(TokenAt(at))) || !Keep(out.TryAppend("::")))) {
                    return false;
                }
            }
        }

        return Keep(out.TryAppend(TokenAt(name)));
    }

    // name이 written(적은 그대로의 한정자 있는 이름)을 가리키는지다: 범위까지 적은 이름의 끝이
    // 같다.
    bool Names(usize name, StringView written) noexcept {
        String qualified(TextAllocator());
        if (!QualifiedNameOf(name, qualified)) {
            return false;
        }

        return CodeFormatNameEndsWith(qualified.View(), written);
    }

    // 구간의 이름이 가리키는 이 파일 안의 선언이다.
    bool FindDeclaration(FormatRange range, usize last, usize use,
                         FormatDeclaration& declaration) noexcept {
        if (range.begin == last) {
            return FindNearest(TokenAt(last), use, declaration);
        }

        String written(TextAllocator());
        if (!AppendName(range, written)) {
            return false;
        }

        for (usize index = use; index > 0; --index) {
            const usize name = index - 1;
            if (IsWord(name, TokenAt(last)) && !IsPunct(Before(name), "::") &&
                (IsAssigned(name) || IsPunct(name + 1, "{") || IsPunct(name + 1, "[")) &&
                ReadDeclaration(name, declaration) && Names(name, written.View())) {
                return true;
            }
        }

        return false;
    }

    // 구간의 이름을 적은 그대로 out에 붙인다(맨 앞 `::`는 뺀다).
    bool AppendName(FormatRange range, String& out) noexcept {
        const usize begin = IsPunct(range.begin, "::") ? range.begin + 1 : range.begin;
        for (usize index = begin; index < range.end; ++index) {
            if (!Keep(out.TryAppend(TokenAt(index)))) {
                return false;
            }
        }

        return true;
    }

    // ---- 패턴 ----

    // use 자리에서 쓴 패턴 식 range가 될 수 있는 문구를 모두 target에 더한다.
    void ResolvePattern(FormatRange range, usize use, uint32 depth, FormatTarget& target) noexcept {
        range = Unwrapped(range);
        if (range.IsEmpty() || depth > FormatMaxDepth) {
            target.AddGap(CodeFormatGap::Expression);
            return;
        }

        if (ResolveConditional(range, use, depth, target)) {
            return;
        }

        // `<식>.Clone()`은 같은 문구다.
        constexpr usize CloneTokens = 4;
        if (range.end - range.begin > CloneTokens && IsPunct(range.end - 1, ")") &&
            IsPunct(range.end - 2, "(") && IsWord(range.end - 3, "Clone") &&
            IsPunct(range.end - CloneTokens, ".")) {
            ResolvePattern(FormatRange{range.begin, range.end - CloneTokens}, use, depth + 1,
                           target);
            return;
        }

        const usize closer = range.end - 1;
        const usize open = match_[closer];
        usize last = IndexNone;
        const bool enclosed = IsClosing(tokens_[closer]) && open != IndexNone &&
                              open > range.begin &&
                              IsQualifiedName(FormatRange{range.begin, open}, last);
        if (enclosed && IsPunct(closer, "]")) {
            ResolveName(FormatRange{range.begin, open}, last, use, true, depth, target);
        } else if (enclosed) {
            ResolveCall(FormatRange{open + 1, closer}, last, use, depth, target);
        } else if (IsQualifiedName(range, last)) {
            ResolveName(range, last, use, false, depth, target);
        } else {
            target.AddGap(HasMemberAccess(range) ? CodeFormatGap::Member
                                                 : CodeFormatGap::Expression);
        }
    }

    // `a ? x : y`면 두 쪽을 모두 따라가고 참이다.
    bool ResolveConditional(FormatRange range, usize use, uint32 depth,
                            FormatTarget& target) noexcept {
        usize question = range.begin;
        while (question < range.end && !IsPunct(question, "?")) {
            question = After(question);
        }

        if (question >= range.end) {
            return false;
        }

        // 안쪽 조건식의 `:`는 그 `?`의 짝이다.
        usize nested = 0;
        usize colon = question + 1;
        while (colon < range.end) {
            if (IsPunct(colon, "?")) {
                ++nested;
            } else if (IsPunct(colon, ":")) {
                if (nested == 0) {
                    break;
                }

                --nested;
            }

            colon = After(colon);
        }

        ResolvePattern(FormatRange{question + 1, colon}, use, depth + 1, target);
        ResolvePattern(FormatRange{colon + 1, range.end}, use, depth + 1, target);
        return true;
    }

    // `NAME(<inside>)`·`NAME{<inside>}`다. last는 NAME의 마지막 이름이다.
    void ResolveCall(FormatRange inside, usize last, usize use, uint32 depth,
                     FormatTarget& target) noexcept {
        if (IsWord(last, "Loc") || IsWord(last, "Invariant")) {
            AddText(last, target);
        } else if (IsWord(last, "Text") || IsWord(last, "TextLiteral") || IsWord(last, "Move")) {
            ResolvePattern(inside, use, depth + 1, target);
        } else {
            target.AddGap(CodeFormatGap::CallResult);
        }
    }

    // name(`Loc`·`Invariant`) 자리에서 읽은 문구를 더한다. 오류가 난 호출은 목록에 없다.
    void AddText(usize name, FormatTarget& target) noexcept {
        const CodeToken& token = tokens_[name];
        for (const ScannedCodeText& text : texts_) {
            if (text.line != token.line || text.column != token.column) {
                continue;
            }

            CodeFormatPattern pattern;
            if (Keep(pattern.key.TryAssign(text.key.View())) &&
                Keep(pattern.source.TryAssign(text.source.View()))) {
                (void)Keep(target.patterns.TryPushBack(Move(pattern)));
            }

            return;
        }

        target.AddGap(CodeFormatGap::Expression);
    }

    // 이름(isElement면 그 배열의 원소)을 따라간다. 이 파일에 없으면 다른 파일의 상수로 남긴다.
    void ResolveName(FormatRange range, usize last, usize use, bool isElement, uint32 depth,
                     FormatTarget& target) noexcept {
        FormatDeclaration declaration;
        if (!FindDeclaration(range, last, use, declaration)) {
            CodeFormatPattern pattern;
            pattern.isElement = isElement;
            if (AppendName(range, pattern.name)) {
                (void)Keep(target.patterns.TryPushBack(Move(pattern)));
            }

            return;
        }

        const usize name = declaration.position;
        const usize scope = parent_[name];
        const bool inParens = scope != IndexNone && IsPunct(scope, "(");
        if (inParens && !IsStatementParen(scope)) {
            target.AddGap(CodeFormatGap::Parameter);
            return;
        }

        if (declaration.isPointer) {
            target.AddGap(CodeFormatGap::Pointer);
            return;
        }

        if (declaration.type != "TextLiteral" && declaration.type != "Text" &&
            declaration.type != "auto") {
            target.AddGap(CodeFormatGap::Expression);
            return;
        }

        if (!declaration.isConstant) {
            if (scope != IndexNone && IsPunct(scope, "{") && ClassName(scope) != IndexNone) {
                target.AddGap(CodeFormatGap::Member);
                return;
            }

            if (IsReassigned(name)) {
                target.AddGap(CodeFormatGap::Reassigned);
                return;
            }
        }

        if (inParens && IsPunct(name + 1, ":")) {
            // `for (const TextLiteral& text : Texts)`다.
            const FormatRange elements{name + 2, match_[scope]};
            usize elementsLast = IndexNone;
            if (isElement || !IsQualifiedName(elements, elementsLast)) {
                target.AddGap(CodeFormatGap::Expression);
                return;
            }

            ResolveName(elements, elementsLast, name, true, depth + 1, target);
            return;
        }

        ResolveInitializer(name, isElement, depth, target);
    }

    // 선언한 뒤(그 선언이 보이는 끝까지) 값을 넣는 변수인지다.
    bool IsReassigned(usize name) const noexcept {
        const usize scope = parent_[name];
        usize end = scope == IndexNone ? tokens_.Size() : match_[scope];
        FormatRange body;
        if (scope != IndexNone && IsPunct(scope, "(") && BodyOf(scope, body)) {
            end = body.end;
        }

        for (usize index = name + 1; index < end && index < tokens_.Size(); ++index) {
            const usize before = Before(index);
            if (!IsWord(index, TokenAt(name)) || !IsAssigned(index) || IsMemberAccess(before) ||
                IsPunct(before, "::")) {
                continue;
            }

            // 안쪽에서 새로 선언한 같은 이름은 다른 변수다.
            FormatDeclaration other;
            if (!ReadDeclaration(index, other)) {
                return true;
            }
        }

        return false;
    }

    // name의 초깃값을 따라간다(isElement면 배열의 원소 모두).
    void ResolveInitializer(usize name, bool isElement, uint32 depth,
                            FormatTarget& target) noexcept {
        usize value = name + 1;
        const bool isArray = IsPunct(value, "[");
        value = isArray ? After(value) : value;
        if (IsPunct(value, "=")) {
            ++value;
        } else if (!IsPunct(value, "{")) {
            target.AddGap(CodeFormatGap::Reassigned);
            return;
        }

        if (isArray != isElement || (isArray && !IsPunct(value, "{"))) {
            target.AddGap(CodeFormatGap::Expression);
            return;
        }

        if (!IsPunct(value, "{")) {
            ResolvePattern(FormatRange{value, ExpressionEnd(value)}, name, depth + 1, target);
            return;
        }

        const usize close = match_[value];
        if (close == IndexNone) {
            target.AddGap(CodeFormatGap::Unbalanced);
            return;
        }

        if (!isArray) {
            ResolvePattern(FormatRange{value + 1, close}, name, depth + 1, target);
            return;
        }

        usize begin = value + 1;
        while (begin < close && status_) {
            const FormatRange element = NextPart(begin, close);
            ResolvePattern(element, name, depth + 1, target);
            begin = element.end + 1;
        }
    }

    bool HasMemberAccess(FormatRange range) const noexcept {
        for (usize index = range.begin; index < range.end; index = After(index)) {
            if (IsMemberAccess(index)) {
                return true;
            }
        }

        return false;
    }

    // ---- 인자 ----

    // use 자리에서 넘긴 인자 식의 이름을 모두 out에 더한다. 따라가지 못하면 거짓이다.
    bool ReadArguments(FormatRange range, usize use, Array<CodeFormatArgument>& out) noexcept {
        range = Unwrapped(range);
        if (range.IsEmpty()) {
            // `Span<const TextArgument>()`다.
            return true;
        }

        const usize closer = range.end - 1;
        if (IsPunct(range.begin, "{") && match_[range.begin] == closer) {
            return ReadArgumentList(FormatRange{range.begin + 1, closer}, use, out);
        }

        if (IsPunct(closer, ")") && match_[closer] != IndexNone && match_[closer] > range.begin &&
            IsPunct(match_[closer] - 1, ">") && IsSpanType(range.begin)) {
            return ReadArguments(FormatRange{match_[closer] + 1, closer}, use, out);
        }

        // `const TextArgument arguments[] = {…};`다.
        FormatDeclaration declaration;
        if (range.end - range.begin != 1 || !IsName(range.begin) ||
            !FindNearest(TokenAt(range.begin), use, declaration) ||
            declaration.type != "TextArgument" || !IsPunct(declaration.position + 1, "[")) {
            return false;
        }

        usize list = After(declaration.position + 1);
        list = IsPunct(list, "=") ? list + 1 : list;
        return IsPunct(list, "{") && match_[list] != IndexNone &&
               ReadArgumentList(FormatRange{list + 1, match_[list]}, declaration.position, out);
    }

    bool IsSpanType(usize begin) const noexcept {
        return IsWord(begin, "Span") || (IsPunct(begin + 1, "::") && IsWord(begin + 2, "Span"));
    }

    // `{이름, 값}, TextArgument{이름, 값}, …`다.
    bool ReadArgumentList(FormatRange list, usize use, Array<CodeFormatArgument>& out) noexcept {
        usize begin = list.begin;
        while (begin < list.end) {
            FormatRange element = NextPart(begin, list.end);
            begin = element.end + 1;
            if (IsWord(element.begin, "TextArgument")) {
                ++element.begin;
            }

            if (element.IsEmpty() || !IsPunct(element.begin, "{") ||
                match_[element.begin] != element.end - 1) {
                return false;
            }

            const usize close = element.end - 1;
            const FormatRange name = NextPart(element.begin + 1, close);
            if (name.end == close || !ReadArgumentName(name, use, out)) {
                return false;
            }
        }

        return true;
    }

    bool ReadArgumentName(FormatRange range, usize use, Array<CodeFormatArgument>& out) noexcept {
        CodeFormatArgument argument;
        StringView value;
        if (range.end - range.begin == 1 && ReadPlainString(range.begin, value)) {
            return Keep(argument.text.TryAssign(value)) && Keep(out.TryPushBack(Move(argument)));
        }

        usize last = IndexNone;
        if (!IsQualifiedName(range, last)) {
            return false;
        }

        FormatDeclaration declaration;
        if (FindDeclaration(range, last, use, declaration)) {
            return ReadStringConstant(declaration.position, value) &&
                   Keep(argument.text.TryAssign(value)) && Keep(out.TryPushBack(Move(argument)));
        }

        argument.isConstant = true;
        return AppendName(range, argument.text) && Keep(out.TryPushBack(Move(argument)));
    }

    // 접두·접미·이스케이프가 없는 문자열 하나의 내용이다.
    bool ReadPlainString(usize index, StringView& value) const noexcept {
        if (index >= tokens_.Size() || tokens_[index].kind != CodeTokenKind::String) {
            return false;
        }

        const CodeToken& token = tokens_[index];
        if (token.raw || token.prefixed || token.suffixed || !token.terminated) {
            return false;
        }

        value = lexer_.TextOf(token).SliceBytes(token.contentBegin - token.begin,
                                                token.contentEnd - token.contentBegin);
        return !value.Contains("\\", StringComparison::CaseSensitive);
    }

    // `NAME = "x"`·`NAME{"x"}`·`NAME[] = "x"`의 x다.
    bool ReadStringConstant(usize name, StringView& value) const noexcept {
        usize index = name + 1;
        index = IsPunct(index, "[") ? After(index) : index;
        if (!IsPunct(index, "=") && !IsPunct(index, "{")) {
            return false;
        }

        ++index;
        return ReadPlainString(index, value) &&
               (IsPunct(index + 1, ";") || IsPunct(index + 1, ",") || IsPunct(index + 1, "}"));
    }

    // ---- 호출과 상수 ----

    // format은 `(`가 뒤따르는 `Format`이다. 문구의 Format이 아니면 아무것도 하지 않는다.
    void ReadCall(usize format) noexcept {
        const usize before = Before(format);
        const bool isStatic = IsPunct(before, "::") && IsWord(Before(before), "Text");
        if (!isStatic && !IsMemberAccess(before)) {
            return;
        }

        if (isStatic && IsDefinition(Before(before))) {
            return;
        }

        CodeFormatCall call;
        call.line = tokens_[format].line;
        call.column = tokens_[format].column;
        const usize open = format + 1;
        const usize close = match_[open];
        if (close == IndexNone) {
            if (isStatic) {
                call.gap = CodeFormatGap::Unbalanced;
                (void)Keep(out_.calls.TryPushBack(Move(call)));
            }

            return;
        }

        FormatRange pattern;
        FormatRange arguments{open + 1, close};
        if (isStatic) {
            // 패턴 식의 템플릿 인자에도 쉼표가 있을 수 있으므로 마지막 쉼표에서 나눈다.
            FormatRange part = NextPart(open + 1, close);
            while (part.end < close) {
                pattern = FormatRange{open + 1, part.end};
                arguments = FormatRange{part.end + 1, close};
                part = NextPart(part.end + 1, close);
            }
        } else if (arguments.IsEmpty()) {
            // `settings.Format()`은 다른 타입의 함수다.
            return;
        } else {
            pattern = FormatRange{PostfixBegin(before), before};
        }

        FormatTarget target{call.patterns, call.gap};
        const bool argumentsRead = ReadArguments(arguments, format, call.arguments);
        if (IsPunct(Before(pattern.begin), ">")) {
            // `Pick<T>(x).Format(…)`의 `(x)`는 패턴이 아니다.
            target.AddGap(CodeFormatGap::CallResult);
        } else {
            ResolvePattern(pattern, format, 0, target);
        }

        const bool hasArguments = argumentsRead && !call.arguments.IsEmpty();
        if (!isStatic && !hasArguments && !HasText(call.patterns)) {
            // 인자도 패턴도 문구의 꼴이 아니다. 다른 타입의 Format이다.
            return;
        }

        if (!argumentsRead) {
            call.gap = CodeFormatGap::Arguments;
            call.arguments.Clear();
        }

        (void)Keep(out_.calls.TryPushBack(Move(call)));
    }

    static bool HasText(const Array<CodeFormatPattern>& patterns) noexcept {
        for (const CodeFormatPattern& pattern : patterns) {
            if (pattern.name.IsEmpty()) {
                return true;
            }
        }

        return false;
    }

    // `Text Text::Format(const Text& pattern, …)`의 정의인지다. text는 `Text::`의 Text다.
    bool IsDefinition(usize text) const noexcept {
        usize index = text;
        while (IsPunct(Before(index), "::")) {
            index = Before(index);
            index = IsIdentifier(Before(index)) ? Before(index) : index;
        }

        return IsName(Before(index));
    }

    // dot 앞의 후위 식이 시작하는 자리다(`rocks::A[i].b(c)` 전체, `(식)`은 여는 괄호).
    usize PostfixBegin(usize dot) const noexcept {
        usize begin = dot;
        while (begin > 0) {
            usize last = begin - 1;
            while (IsClosing(tokens_[last]) && match_[last] != IndexNone) {
                if (match_[last] == 0) {
                    return 0;
                }

                last = match_[last] - 1;
            }

            if (!IsName(last)) {
                return last + 1;
            }

            begin = last;
            const usize before = Before(begin);
            if (!IsPunct(before, "::") && !IsMemberAccess(before)) {
                return begin;
            }

            begin = before;
        }

        return begin;
    }

    // name이 다른 파일도 쓸 수 있는 문구나 글자 상수의 선언이면 더한다.
    void ReadConstant(usize name) noexcept {
        FormatDeclaration declaration;
        const bool isArray = IsPunct(name + 1, "[");
        if ((!IsAssigned(name) && !IsPunct(name + 1, "{") && !isArray) ||
            !ReadDeclaration(name, declaration) || declaration.isPointer ||
            !declaration.isConstant) {
            return;
        }

        const bool isText = declaration.type == "TextLiteral" || declaration.type == "Text";
        StringView value;
        if (!isText && ((declaration.type != "StringView" && declaration.type != "char") ||
                        !ReadStringConstant(name, value))) {
            return;
        }

        CodeFormatConstant constant;
        if (!QualifiedNameOf(name, constant.name)) {
            return;
        }

        constant.isArray = isText && isArray;
        if (isText) {
            FormatTarget target{constant.patterns, constant.gap};
            ResolveInitializer(name, isArray, 0, target);
        } else if (!Keep(constant.value.TryAssign(value))) {
            return;
        }

        (void)Keep(out_.constants.TryPushBack(Move(constant)));
    }

    // 할당 실패를 기억한다(Run이 돌려준다). 성공이면 참이다.
    bool Keep(Result<void> result) noexcept {
        const bool succeeded = static_cast<bool>(result);
        if (!succeeded && status_) {
            status_ = Move(result);
        }

        return succeeded;
    }

    CodeTextLexer lexer_;
    Span<const ScannedCodeText> texts_;
    CodeFormatScanResult& out_;
    Array<CodeToken> tokens_;
    // 괄호면 짝의 자리, 아니면(짝이 없어도) IndexNone이다.
    Array<usize> match_;
    // 둘러싼 여는 괄호의 자리다(없으면 IndexNone).
    Array<usize> parent_;
    Result<void> status_ = Result<void>::Success();
};

} // namespace

CodeFormatPattern::CodeFormatPattern() noexcept
    : name(TextAllocator()), key(TextAllocator()), source(TextAllocator()) {
}

CodeFormatArgument::CodeFormatArgument() noexcept : text(TextAllocator()) {
}

CodeFormatCall::CodeFormatCall() noexcept : patterns(TextAllocator()), arguments(TextAllocator()) {
}

CodeFormatConstant::CodeFormatConstant() noexcept
    : name(TextAllocator()), patterns(TextAllocator()), value(TextAllocator()) {
}

CodeFormatScanResult::CodeFormatScanResult() noexcept
    : calls(TextAllocator()), constants(TextAllocator()) {
}

StringView CodeFormatGapText(CodeFormatGap gap) noexcept {
    switch (gap) {
    case CodeFormatGap::None:
        break;
    case CodeFormatGap::Unbalanced:
        return "the brackets do not match";
    case CodeFormatGap::Arguments:
        return "the arguments are not a braced list";
    case CodeFormatGap::Parameter:
        return "the pattern is a function parameter";
    case CodeFormatGap::Member:
        return "the pattern is a member";
    case CodeFormatGap::CallResult:
        return "the pattern is returned by a function";
    case CodeFormatGap::Pointer:
        return "the pattern is behind a pointer";
    case CodeFormatGap::Reassigned:
        return "the pattern variable is assigned after its declaration";
    case CodeFormatGap::UnknownName:
        return "a constant was not found or is ambiguous";
    case CodeFormatGap::Expression:
        return "the pattern is not a text constant";
    }

    return StringView();
}

bool CodeFormatNameEndsWith(StringView qualified, StringView written) noexcept {
    constexpr StringView Separator = "::";
    if (!qualified.EndsWith(written, StringComparison::CaseSensitive)) {
        return false;
    }

    const usize rest = qualified.ByteCount() - written.ByteCount();
    return rest == 0 ||
           qualified.SliceBytes(0, rest).EndsWith(Separator, StringComparison::CaseSensitive);
}

Result<void> ScanCodeFormats(StringView text, Span<const ScannedCodeText> texts,
                             bool collectConstants, CodeFormatScanResult& out) noexcept {
    out.calls.Clear();
    out.constants.Clear();
    CodeFormatScanner scanner(text, texts, out);
    return scanner.Run(collectConstants);
}

} // namespace rocks

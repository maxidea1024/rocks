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

// 변수를 그대로 넘겨도 값을 바꾸지 않는 호출이다(나머지는 참조로 받아 바꿀 수 있다고 본다).
constexpr StringView FormatReadingCalls[] = {"Format", "Move", "Text", "TextLiteral"};

// 조건부 컴파일의 갈래를 나누는 전처리 낱말이다.
constexpr StringView FormatBranchBegins[] = {"if", "ifdef", "ifndef"};
constexpr StringView FormatBranchNexts[] = {"elif", "elifdef", "elifndef", "else"};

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
    // 값이 바뀌지 않는다(포인터면 포인터 자신이).
    bool isConstant = false;
    // `static`이나 `constexpr`다(클래스 안이면 객체의 멤버가 아니다).
    bool isStatic = false;
    bool isPointer = false;

    bool IsText() const noexcept {
        return type == "TextLiteral" || type == "Text";
    }
};

// 이름을 이 파일에서 찾은 결과다.
enum class FormatLookup : uint8 {
    Missing,
    Found,
    // 선언일 수 있지만 읽지 못하는 자리가 더 가깝거나, 어느 선언인지 가를 수 없다.
    Unclear,
    // 선언이 쓰는 자리를 감싸지 않는 전처리 갈래에 있다.
    Split
};

// 이름 뒤의 첨자다. index가 IndexNone이면 어느 원소인지 모른다(모두 본다).
struct FormatElement {
    bool isUsed = false;
    usize index = IndexNone;
};

// 따라간 결과를 담는 곳이다.
struct FormatTarget {
    Array<CodeFormatPattern>& patterns;
    CodeFormatGap& gap;
    // 배열 상수를 모으는 중이면 지금 원소의 자리다.
    usize position = IndexNone;
    // 따라가지 못했어도 문구 타입으로 선언한 이름을 만났다.
    bool isText = false;

    void AddGap(CodeFormatGap reason) noexcept {
        gap = gap == CodeFormatGap::None ? reason : gap;
    }
};

class CodeFormatScanner {
public:
    CodeFormatScanner(StringView text, Span<const ScannedCodeText> texts,
                      CodeFormatScanResult& out) noexcept
        : lexer_(text), texts_(texts), out_(out), tokens_(TextAllocator()), match_(TextAllocator()),
          parent_(TextAllocator()), branch_(TextAllocator()), branchParent_(TextAllocator()) {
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

    // 전처리 줄을 뺀 토큰과 괄호의 짝(match_)·둘러싼 여는 괄호(parent_)·전처리 갈래(branch_)를
    // 만든다.
    Result<void> ReadTokens() noexcept {
        Array<usize> open(TextAllocator());
        // 갈래 0은 조건 밖이다.
        usize branch = 0;
        if (auto pushed = branchParent_.TryPushBack(IndexNone); !pushed) {
            return pushed;
        }

        CodeToken token;
        for (lexer_.Next(token); token.kind != CodeTokenKind::End; lexer_.Next(token)) {
            if (token.kind == CodeTokenKind::Punct && token.firstOnLine &&
                lexer_.TextOf(token) == "#") {
                if (auto read = ReadDirective(branch); !read) {
                    return read;
                }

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

            if (auto pushed = branch_.TryPushBack(branch); !pushed) {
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

    // 전처리 줄 하나를 지나고, 조건이면 지금 갈래 branch를 바꾼다.
    Result<void> ReadDirective(usize& branch) noexcept {
        lexer_.StopAtLineEnd(true);
        CodeToken token;
        lexer_.Next(token);
        const StringView word =
            token.kind == CodeTokenKind::Identifier ? lexer_.TextOf(token) : StringView();
        while (token.kind != CodeTokenKind::DirectiveEnd && token.kind != CodeTokenKind::End) {
            lexer_.Next(token);
        }

        lexer_.StopAtLineEnd(false);
        const bool begins = FormatIsOneOf(word, FormatBranchBegins);
        if (begins || (branch != 0 && FormatIsOneOf(word, FormatBranchNexts))) {
            const usize parent = begins ? branch : branchParent_[branch];
            branch = branchParent_.Size();
            return branchParent_.TryPushBack(parent);
        }

        if (word == "endif" && branch != 0) {
            branch = branchParent_[branch];
        }

        return Result<void>::Success();
    }

    // [begin, end)의 토큰이 모두 같은 전처리 갈래에 있는지다.
    bool IsInOneBranch(usize begin, usize end) const noexcept {
        for (usize index = begin; index < end && index < tokens_.Size(); ++index) {
            if (branch_[index] != branch_[begin]) {
                return false;
            }
        }

        return true;
    }

    // name의 갈래가 use를 감싸는지다(name을 컴파일하면 use도 그 선언을 본다).
    bool BranchEncloses(usize name, usize use) const noexcept {
        usize branch = branch_[use];
        while (branch != IndexNone && branch != branch_[name]) {
            branch = branchParent_[branch];
        }

        return branch != IndexNone;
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

    // 클래스 키워드와 이름 사이의 `ROCKS_X_API`·`alignas(16)`·`[[nodiscard]]`를 지난 이름이다. 뒤가
    // 클래스 머리가 아니면(`template <class T>`의 T) IndexNone이다.
    usize ClassNameAfter(usize keyword) const noexcept {
        usize name = IndexNone;
        usize index = keyword + 1;
        while (index < tokens_.Size()) {
            if (IsPunct(index, "[") || (IsPunct(index, "(") && name != IndexNone)) {
                index = After(index);
                continue;
            }

            if (!IsIdentifier(index) || IsWord(index, "final")) {
                break;
            }

            name = index;
            ++index;
        }

        const bool isHead = IsPunct(index, "{") || IsPunct(index, ":") || IsPunct(index, "<") ||
                            IsWord(index, "final");
        return isHead ? name : IndexNone;
    }

    // brace가 클래스 본문의 여는 중괄호면 클래스 이름의 자리다(아니면 IndexNone).
    usize ClassName(usize brace) const noexcept {
        usize index = Before(brace);
        while (index != IndexNone && !IsPunct(index, ";") && !IsPunct(index, "{") &&
               !IsPunct(index, "}") && !IsPunct(index, "(") && !IsPunct(index, "=")) {
            if (IsWord(index, "class") || IsWord(index, "struct")) {
                if (IsWord(Before(index), "enum")) {
                    return IndexNone;
                }

                const usize name = ClassNameAfter(index);
                if (name != IndexNone) {
                    return name;
                }
            }

            if (IsPunct(index, ")")) {
                // `struct alignas(16) Row`와 `class ROCKS_X("…") Row`만 지난다. 나머지는 함수다.
                const usize callee = match_[index] == IndexNone ? IndexNone : Before(match_[index]);
                if (!IsWord(callee, "alignas") && !IsWord(Before(callee), "class") &&
                    !IsWord(Before(callee), "struct")) {
                    return IndexNone;
                }

                index = callee;
                continue;
            }

            index = IsPunct(index, "]") && match_[index] != IndexNone ? Before(match_[index])
                                                                      : Before(index);
        }

        return IndexNone;
    }

    // index에서 시작한 문장의 마지막 토큰이다(`if`의 `else`까지). 끝을 찾지 못하면 IndexNone이다.
    usize StatementEnd(usize index) const noexcept {
        while (index < tokens_.Size()) {
            if (IsIdentifier(index) && FormatIsOneOf(TokenAt(index), FormatStatements)) {
                ++index;
                index = IsWord(index, "constexpr") ? index + 1 : index;
                if (!IsPunct(index, "(")) {
                    return IndexNone;
                }

                index = After(index);
                continue;
            }

            if (IsPunct(index, "{")) {
                index = match_[index];
            } else {
                while (index < tokens_.Size() && !IsPunct(index, ";")) {
                    if (IsClosing(tokens_[index])) {
                        return IndexNone;
                    }

                    index = After(index);
                }
            }

            if (index == IndexNone || index >= tokens_.Size()) {
                return IndexNone;
            }

            if (!IsWord(index + 1, "else")) {
                return index;
            }

            constexpr usize ElseTokens = 2;
            index += ElseTokens;
        }

        return IndexNone;
    }

    // `requires requires (T t) { … }`의 다음 자리다(requires 식의 중괄호는 본문이 아니다). index가
    // 그 꼴이 아니면 index다.
    usize AfterRequires(usize index) const noexcept {
        if (!IsWord(index, "requires") || !IsWord(index + 1, "requires")) {
            return index;
        }

        constexpr usize RequiresTokens = 2;
        index += RequiresTokens;
        index = IsPunct(index, "(") ? After(index) : index;
        return IsPunct(index, "{") ? After(index) : index;
    }

    // 여는 괄호 open의 선언이 보이는 구간 (닫는 괄호, 끝)이다(함수·람다의 초기화 목록과 본문이나
    // 문장 하나). 없으면 거짓이다.
    bool BodyOf(usize open, FormatRange& body) const noexcept {
        const usize close = match_[open];
        if (close == IndexNone) {
            return false;
        }

        if (IsStatementParen(open)) {
            body = FormatRange{close, StatementEnd(close + 1)};
            return body.end != IndexNone;
        }

        bool initializers = false;
        usize index = close + 1;
        while (index < tokens_.Size()) {
            const usize required = AfterRequires(index);
            if (required != index) {
                index = required;
                continue;
            }

            if (IsPunct(index, "{")) {
                // 생성자 초기화 목록의 `b_{x}`는 본문이 아니다.
                if (initializers && (IsIdentifier(index - 1) || IsPunct(index - 1, ">"))) {
                    index = After(index);
                    continue;
                }

                body = FormatRange{close, match_[index]};
                return match_[index] != IndexNone;
            }

            if (IsPunct(index, ";")) {
                body = FormatRange{close, index};
                return true;
            }

            if ((IsPunct(index, ",") && !initializers) || IsClosing(tokens_[index])) {
                return false;
            }

            initializers = initializers || IsPunct(index, ":");
            index = After(index);
        }

        return false;
    }

    // `for (`·`if (`·`if constexpr (`의 여는 괄호인지다.
    bool IsStatementParen(usize open) const noexcept {
        usize before = Before(open);
        before = IsWord(before, "constexpr") ? Before(before) : before;
        return IsPunct(open, "(") && IsIdentifier(before) &&
               FormatIsOneOf(TokenAt(before), FormatStatements);
    }

    bool IsInBody(usize open, usize use) const noexcept {
        FormatRange body;
        return BodyOf(open, body) && body.begin < use && use < body.end;
    }

    // 여는 괄호 scope(IndexNone이면 파일) 바로 안의 선언이 use에서 보이는지다. namespace 중괄호는
    // 이름을 가리지 않는다.
    bool IsVisibleIn(usize scope, usize use) const noexcept {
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

        return close > use ? IsStatementParen(scope) : IsInBody(scope, use);
    }

    // name 자리의 식별자가 선언하는 이름이면 그 선언이다(`<타입> [&*const] NAME`).
    bool ReadDeclaration(usize name, FormatDeclaration& declaration) const noexcept {
        declaration = FormatDeclaration{};
        usize index = Before(name);
        while (IsPunct(index, "&") || IsPunct(index, "*") || IsWord(index, "const")) {
            declaration.isPointer = declaration.isPointer || IsPunct(index, "*");
            // `const char* NAME`의 const는 가리키는 값의 것이다.
            declaration.isConstant =
                declaration.isConstant || (!declaration.isPointer && IsWord(index, "const"));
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
            const bool isConstexpr = IsWord(index, "constexpr");
            declaration.isConstant = declaration.isConstant || isConstexpr ||
                                     (!declaration.isPointer && IsWord(index, "const"));
            declaration.isStatic = declaration.isStatic || isConstexpr || IsWord(index, "static");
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

    // name이 use에서 보이는 선언일 수 있지만 읽지 못하는 꼴인지다. 그러면 바깥의 같은 이름으로
    // 가지 않는다: `Text x(…)`, `auto& [a, x]`, `[x = …]`, `T a = …, x = …`, `decltype(…) x`,
    // `T (&x)[N]`.
    bool IsUnreadDeclaration(usize name, usize use) const noexcept {
        const usize scope = parent_[name];
        const usize before = Before(name);
        const bool hasInitializer =
            IsAssigned(name) || IsPunct(name + 1, "{") || IsPunct(name + 1, "(");
        FormatDeclaration declaration;
        if (IsPunct(name + 1, "(") && ReadDeclaration(name, declaration)) {
            return IsVisibleIn(scope, use);
        }

        if (scope != IndexNone && IsPunct(scope, "[")) {
            usize head = Before(scope);
            while (IsPunct(head, "&")) {
                head = Before(head);
            }

            if (IsWord(head, "auto")) {
                return IsVisibleIn(parent_[scope], use);
            }

            const bool isCapture = before == scope || IsPunct(before, ",") || IsPunct(before, "&");
            return isCapture && hasInitializer && IsInBody(scope, use);
        }

        if (IsPunct(before, ",") && (hasInitializer || IsPunct(name + 1, ";")) &&
            (scope == IndexNone || IsPunct(scope, "{") || IsStatementParen(scope))) {
            return IsVisibleIn(scope, use);
        }

        if (IsPunct(before, ")") && match_[before] != IndexNone &&
            IsWord(Before(match_[before]), "decltype") && EndsDeclaredName(name)) {
            return IsVisibleIn(scope, use);
        }

        constexpr usize ArrayOffset = 2;
        return (IsPunct(before, "&") || IsPunct(before, "*")) && Before(before) == scope &&
               scope != IndexNone && IsPunct(name + 1, ")") && IsPunct(name + ArrayOffset, "[") &&
               IsVisibleIn(parent_[scope], use);
    }

    // 한정자 없는 이름 word의, use에서 보이는 가장 가까운 앞 선언이다.
    FormatLookup FindNearest(StringView word, usize use, FormatDeclaration& declaration) noexcept {
        String context(TextAllocator());
        if (!ClassContextOf(use, context)) {
            return FormatLookup::Unclear;
        }

        // 다른 클래스에도 같은 이름이 있으면 상속한 것일 수 있다.
        bool isHidden = false;
        for (usize index = use; index > 0; --index) {
            const usize name = index - 1;
            if (!IsWord(name, word)) {
                continue;
            }

            if (IsUnreadDeclaration(name, use)) {
                return FormatLookup::Unclear;
            }

            if (!EndsDeclaredName(name) || !ReadDeclaration(name, declaration)) {
                continue;
            }

            const usize scope = parent_[name];
            const bool inClass =
                scope != IndexNone && IsPunct(scope, "{") && ClassName(scope) != IndexNone;
            if (!IsVisibleIn(scope, use)) {
                if (!inClass || context.IsEmpty()) {
                    continue;
                }

                // `Text Row::Make()`의 본문은 앞에서 닫힌 Row의 이름을 본다.
                if (!IsMemberOf(name, context.View())) {
                    isHidden = true;
                    continue;
                }
            }

            const bool inFile = !inClass && IsVisibleIn(scope, tokens_.Size());
            if ((inFile && isHidden) || IsDeclaredLater(word, use, name)) {
                return FormatLookup::Unclear;
            }

            return BranchEncloses(name, use) ? FormatLookup::Found : FormatLookup::Split;
        }

        return IsDeclaredLater(word, use, IndexNone) ? FormatLookup::Unclear
                                                     : FormatLookup::Missing;
    }

    // use를 둘러싼 클래스가 use 뒤에서 word를 선언하는지다(메서드 본문은 뒤의 멤버도 본다). found가
    // 그 클래스 안의 선언이면 거짓이다.
    bool IsDeclaredLater(StringView word, usize use, usize found) const noexcept {
        for (usize scope = parent_[use]; scope != IndexNone; scope = parent_[scope]) {
            if (!IsPunct(scope, "{") || ClassName(scope) == IndexNone) {
                continue;
            }

            if (found != IndexNone && found > scope) {
                return false;
            }

            const usize close = match_[scope] == IndexNone ? tokens_.Size() : match_[scope];
            FormatDeclaration later;
            for (usize index = use; index < close; ++index) {
                if (parent_[index] == scope && IsWord(index, word) && EndsDeclaredName(index) &&
                    ReadDeclaration(index, later)) {
                    return true;
                }
            }
        }

        return false;
    }

    // name(클래스 범위의 선언)의 클래스가 context의 코드에서 한정자 없이 보이는지다.
    bool IsMemberOf(usize name, StringView context) noexcept {
        String qualified(TextAllocator());
        bool inClass = false;
        return QualifiedNameOf(name, qualified, inClass) &&
               CodeFormatIsMemberVisible(qualified.View(), context);
    }

    // ---- 클래스 문맥 ----

    // use의 코드가 속한 클래스 이름을 out에 둔다(`Outer::Inner` — 클래스 본문이거나
    // `Outer::Inner::F` 의 정의. 아니면 비운다). 할당 실패면 거짓이다.
    bool ClassContextOf(usize use, String& out) noexcept {
        out.Clear();
        Array<usize> scopes(TextAllocator());
        usize top = use;
        for (usize scope = parent_[use];
             scope != IndexNone && !(IsPunct(scope, "{") && IsNamespaceBrace(scope));
             scope = parent_[scope]) {
            top = scope;
            if (!Keep(scopes.TryPushBack(scope))) {
                return false;
            }
        }

        const bool topIsClass = IsPunct(top, "{") && ClassName(top) != IndexNone;
        if (!topIsClass && !AppendDefinitionClass(top, out)) {
            return false;
        }

        for (usize index = scopes.Size(); index > 0; --index) {
            const usize scope = scopes[index - 1];
            const usize name = IsPunct(scope, "{") ? ClassName(scope) : IndexNone;
            if (name != IndexNone && !AppendScope(TokenAt(name), out)) {
                return false;
            }
        }

        return true;
    }

    bool AppendScope(StringView name, String& out) noexcept {
        return (out.IsEmpty() || Keep(out.TryAppend("::"))) && Keep(out.TryAppend(name));
    }

    // top을 가진 namespace 범위의 문장이 `Outer::Inner::F(…)`의 정의면 `Outer::Inner`를 더한다.
    bool AppendDefinitionClass(usize top, String& out) noexcept {
        usize begin = top;
        for (usize before = Before(begin); before != IndexNone; before = Before(begin)) {
            const bool isInitializer =
                IsPunct(before, "}") && (IsPunct(begin, ",") || IsPunct(begin, "{"));
            if (IsPunct(before, ";") || IsPunct(before, "{") ||
                (IsPunct(before, "}") && !isInitializer)) {
                break;
            }

            begin =
                IsClosing(tokens_[before]) && match_[before] != IndexNone ? match_[before] : before;
        }

        for (usize index = begin; index <= top; index = After(index)) {
            if (!IsPunct(index, "(")) {
                continue;
            }

            const usize separator = DefinitionSeparator(index);
            if (separator != IndexNone) {
                return AppendClassPath(separator, out);
            }
        }

        return true;
    }

    // `…::F(`·`…::~F(`·`…::operator==(`·`…::operator Text(`의 여는 괄호 open에서 마지막 `::`다.
    usize DefinitionSeparator(usize open) const noexcept {
        usize index = Before(open);
        if (IsIdentifier(index)) {
            index = Before(index);
        } else {
            // 연산자의 구두점이다(`operator()`는 괄호 한 쌍이 먼저 온다).
            constexpr usize MaxOperatorTokens = 3;
            for (usize count = 0; count < MaxOperatorTokens && !IsIdentifier(index); ++count) {
                index = Before(index);
            }
        }

        index = IsWord(index, "operator") || IsPunct(index, "~") ? Before(index) : index;
        return IsPunct(index, "::") ? index : IndexNone;
    }

    // separator(`::`) 앞의 `Outer::Inner`(템플릿 인자는 뺀다)를 더한다.
    bool AppendClassPath(usize separator, String& out) noexcept {
        Array<usize> names(TextAllocator());
        while (IsPunct(separator, "::")) {
            usize name = Before(separator);
            usize depth = 0;
            while (IsPunct(name, ">") || depth != 0) {
                if (name == IndexNone) {
                    return true;
                }

                depth += IsPunct(name, ">") ? 1 : 0;
                depth -= IsPunct(name, "<") ? 1 : 0;
                name = Before(name);
            }

            if (!IsIdentifier(name)) {
                break;
            }

            if (!Keep(names.TryPushBack(name))) {
                return false;
            }

            separator = Before(name);
        }

        for (usize index = names.Size(); index > 0; --index) {
            if (!AppendScope(TokenAt(names[index - 1]), out)) {
                return false;
            }
        }

        return true;
    }

    // 범위까지 적은 이름을 out에 둔다. inClass는 클래스 바로 안인지다. 함수 안의 이름이면 거짓이다.
    bool QualifiedNameOf(usize name, String& out, bool& inClass) noexcept {
        const usize owner = parent_[name];
        inClass = owner != IndexNone && ClassName(owner) != IndexNone;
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
        bool inClass = false;
        return QualifiedNameOf(name, qualified, inClass) &&
               CodeFormatNameEndsWith(qualified.View(), written);
    }

    // 구간의 이름이 가리키는 이 파일 안의 선언이다.
    FormatLookup FindDeclaration(FormatRange range, usize last, usize use,
                                 FormatDeclaration& declaration) noexcept {
        if (range.begin == last) {
            return FindNearest(TokenAt(last), use, declaration);
        }

        String written(TextAllocator());
        if (!AppendName(range, written)) {
            return FormatLookup::Unclear;
        }

        FormatLookup found = FormatLookup::Missing;
        for (usize index = use; index > 0; --index) {
            const usize name = index - 1;
            FormatDeclaration candidate;
            if (!IsWord(name, TokenAt(last)) || IsPunct(Before(name), "::") ||
                (!IsAssigned(name) && !IsPunct(name + 1, "{") && !IsPunct(name + 1, "[")) ||
                !ReadDeclaration(name, candidate) || !Names(name, written.View())) {
                continue;
            }

            if (found != FormatLookup::Missing) {
                // `a::Row::T`와 `b::Row::T`를 `Row::T`로 가를 수 없다.
                return FormatLookup::Unclear;
            }

            declaration = candidate;
            found = BranchEncloses(name, use) ? FormatLookup::Found : FormatLookup::Split;
        }

        return found;
    }

    static CodeFormatGap GapOf(FormatLookup lookup) noexcept {
        return lookup == FormatLookup::Split ? CodeFormatGap::Preprocessor
                                             : CodeFormatGap::Declaration;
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
            const FormatElement element{true, ReadIndex(FormatRange{open + 1, closer})};
            ResolveName(FormatRange{range.begin, open}, last, use, element, depth, target);
        } else if (enclosed) {
            ResolveCall(FormatRange{open + 1, closer}, last, use, depth, target);
        } else if (IsQualifiedName(range, last)) {
            ResolveName(range, last, use, FormatElement{}, depth, target);
        } else {
            target.AddGap(HasMemberAccess(range) ? CodeFormatGap::Member
                                                 : CodeFormatGap::Expression);
        }
    }

    // 첨자가 십진 정수 리터럴 하나면 그 값이다(`Rows[0]`, `Rows[1u]`). 아니면 IndexNone이다.
    usize ReadIndex(FormatRange range) const noexcept {
        if (range.end != range.begin + 1 || tokens_[range.begin].kind != CodeTokenKind::Number) {
            return IndexNone;
        }

        constexpr usize Decimal = 10;
        // 원소가 이보다 많은 문구 표는 없다(넘침도 막는다).
        constexpr usize MaxIndex = 1'000'000;
        const StringView text = TokenAt(range.begin);
        usize value = 0;
        usize digits = 0;
        while (digits < text.ByteCount() && text.Data()[digits] >= '0' &&
               text.Data()[digits] <= '9') {
            value = value * Decimal + static_cast<usize>(text.Data()[digits] - '0');
            ++digits;
            if (value > MaxIndex) {
                return IndexNone;
            }
        }

        const bool isOctal = digits > 1 && text.Data()[0] == '0';
        for (usize index = digits; index < text.ByteCount(); ++index) {
            const char c = text.Data()[index];
            if (c != 'u' && c != 'U' && c != 'z' && c != 'Z' && c != 'l' && c != 'L') {
                return IndexNone;
            }
        }

        return digits == 0 || isOctal ? IndexNone : value;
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
            pattern.position = target.position;
            if (Keep(pattern.key.TryAssign(text.key.View())) &&
                Keep(pattern.source.TryAssign(text.source.View()))) {
                (void)Keep(target.patterns.TryPushBack(Move(pattern)));
            }

            return;
        }

        target.AddGap(CodeFormatGap::Expression);
    }

    // 이름(element가 쓰이면 그 배열의 원소)을 따라간다. 이 파일에 없으면 다른 파일의 상수로 남긴다.
    void ResolveName(FormatRange range, usize last, usize use, FormatElement element, uint32 depth,
                     FormatTarget& target) noexcept {
        FormatDeclaration declaration;
        const FormatLookup lookup = FindDeclaration(range, last, use, declaration);
        if (lookup == FormatLookup::Missing) {
            CodeFormatPattern pattern;
            pattern.isElement = element.isUsed;
            pattern.element = element.index;
            pattern.position = target.position;
            if (AppendName(range, pattern.name)) {
                (void)Keep(target.patterns.TryPushBack(Move(pattern)));
            }

            return;
        }

        if (lookup != FormatLookup::Found) {
            target.AddGap(GapOf(lookup));
            return;
        }

        target.isText = target.isText || declaration.IsText();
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

        if (!declaration.IsText() && declaration.type != "auto") {
            target.AddGap(CodeFormatGap::Expression);
            return;
        }

        if (!declaration.isStatic && scope != IndexNone && IsPunct(scope, "{") &&
            ClassName(scope) != IndexNone) {
            target.AddGap(CodeFormatGap::Member);
            return;
        }

        if (!declaration.isConstant && MayChange(name, use)) {
            target.AddGap(CodeFormatGap::Reassigned);
            return;
        }

        if (inParens && IsPunct(name + 1, ":")) {
            // `for (const TextLiteral& text : Texts)`다.
            const FormatRange elements{name + 2, match_[scope]};
            usize elementsLast = IndexNone;
            if (element.isUsed || !IsQualifiedName(elements, elementsLast)) {
                target.AddGap(CodeFormatGap::Expression);
                return;
            }

            ResolveName(elements, elementsLast, name, FormatElement{true, IndexNone}, depth + 1,
                        target);
            return;
        }

        ResolveInitializer(name, element, depth, target);
    }

    // 상수가 아닌 변수 name의 값이 use에서 초깃값이 아닐 수 있는지다: 보이는 끝까지의
    // 대입(되풀이하는 문장은 뒤의 대입도 본다), use 앞에서 원소에 대입하거나 주소·참조로 넘기는 것.
    bool MayChange(usize name, usize use) const noexcept {
        const usize scope = parent_[name];
        usize end = scope == IndexNone ? tokens_.Size() : match_[scope];
        FormatRange body;
        if (scope != IndexNone && IsPunct(scope, "(") && BodyOf(scope, body)) {
            end = body.end;
        }

        for (usize index = name + 1; index < end && index < tokens_.Size(); ++index) {
            const usize before = Before(index);
            if (!IsWord(index, TokenAt(name)) || IsMemberAccess(before) || IsPunct(before, "::")) {
                continue;
            }

            if (index < use && (IsElementAssigned(index) || IsPassedOn(index))) {
                return true;
            }

            // 안쪽에서 새로 선언한 같은 이름은 다른 변수다.
            FormatDeclaration other;
            if (IsAssigned(index) && !ReadDeclaration(index, other)) {
                return true;
            }
        }

        return false;
    }

    // `NAME[i] = …`·`NAME[i].value = …`인지다.
    bool IsElementAssigned(usize name) const noexcept {
        if (!IsPunct(name + 1, "[")) {
            return false;
        }

        usize last = After(name + 1) - 1;
        while (IsMemberAccess(last + 1) && IsIdentifier(last + 2)) {
            last += 2;
        }

        return IsAssigned(last);
    }

    // `&NAME`이나 `F(…, NAME, …)`처럼 바꿀 수 있는 곳에 넘기는지다.
    bool IsPassedOn(usize name) const noexcept {
        const usize before = Before(name);
        if (IsPunct(before, "&")) {
            const usize head = Before(before);
            return IsPunct(head, "(") || IsPunct(head, ",") || IsPunct(head, "=") ||
                   IsPunct(head, "{") || IsWord(head, "return");
        }

        const usize scope = parent_[name];
        const bool isArgument = scope != IndexNone && IsPunct(scope, "(") &&
                                (before == scope || IsPunct(before, ",")) &&
                                (IsPunct(name + 1, ",") || IsPunct(name + 1, ")"));
        const usize callee = isArgument ? Before(scope) : IndexNone;
        return IsName(callee) && !FormatIsOneOf(TokenAt(callee), FormatReadingCalls);
    }

    // name의 초깃값을 따라간다(element가 쓰이면 배열의 원소 — 자리를 모르면 모두).
    void ResolveInitializer(usize name, FormatElement element, uint32 depth,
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

        if (isArray != element.isUsed || (isArray && !IsPunct(value, "{"))) {
            target.AddGap(CodeFormatGap::Expression);
            return;
        }

        const bool isBraced = IsPunct(value, "{");
        const usize end = isBraced ? match_[value] : ExpressionEnd(value);
        if (end == IndexNone) {
            target.AddGap(CodeFormatGap::Unbalanced);
            return;
        }

        if (!IsInOneBranch(name, end + 1)) {
            target.AddGap(CodeFormatGap::Preprocessor);
            return;
        }

        const usize begin = isBraced ? value + 1 : value;
        if (isArray) {
            ResolveElements(FormatRange{begin, end}, name, element.index, depth, target);
        } else {
            ResolvePattern(FormatRange{begin, end}, name, depth + 1, target);
        }
    }

    // name의 초깃값 목록에서 index번째(IndexNone이면 모든) 원소를 따라간다.
    void ResolveElements(FormatRange list, usize name, usize index, uint32 depth,
                         FormatTarget& target) noexcept {
        // 배열 상수를 모을 때는 바깥 배열의 자리만 적는다.
        const bool isOutermost = target.position == IndexNone;
        bool isFound = false;
        usize position = 0;
        usize begin = list.begin;
        while (begin < list.end && status_) {
            const FormatRange element = NextPart(begin, list.end);
            if (index == IndexNone || index == position) {
                target.position = isOutermost ? position : target.position;
                ResolvePattern(element, name, depth + 1, target);
                isFound = true;
            }

            ++position;
            begin = element.end + 1;
        }

        target.position = isOutermost ? IndexNone : target.position;
        if (!isFound) {
            target.AddGap(CodeFormatGap::Expression);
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

    // use 자리에서 넘긴 인자 식의 이름을 모두 out에 더한다. 따라가지 못하면 그 까닭이다.
    CodeFormatGap ReadArguments(FormatRange range, usize use,
                                Array<CodeFormatArgument>& out) noexcept {
        range = Unwrapped(range);
        if (range.IsEmpty()) {
            // `Span<const TextArgument>()`다.
            return CodeFormatGap::None;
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
        if (range.end - range.begin != 1 || !IsName(range.begin)) {
            return CodeFormatGap::Arguments;
        }

        FormatDeclaration declaration;
        const FormatLookup lookup = FindNearest(TokenAt(range.begin), use, declaration);
        if (lookup == FormatLookup::Unclear || lookup == FormatLookup::Split) {
            return GapOf(lookup);
        }

        const usize name = declaration.position;
        if (lookup == FormatLookup::Missing || declaration.type != "TextArgument" ||
            !IsPunct(name + 1, "[")) {
            return CodeFormatGap::Arguments;
        }

        usize list = After(name + 1);
        list = IsPunct(list, "=") ? list + 1 : list;
        if (!IsPunct(list, "{") || match_[list] == IndexNone) {
            return CodeFormatGap::Arguments;
        }

        if (!IsInOneBranch(name, match_[list] + 1)) {
            return CodeFormatGap::Preprocessor;
        }

        if (!declaration.isConstant && MayChange(name, use)) {
            return CodeFormatGap::Reassigned;
        }

        return ReadArgumentList(FormatRange{list + 1, match_[list]}, name, out);
    }

    // `{{…`·`{TextArgument{…`면 읽지 못해도 문구에 넘기는 인자다.
    bool IsArgumentList(FormatRange range) const noexcept {
        range = Unwrapped(range);
        return IsPunct(range.begin, "{") &&
               (IsPunct(range.begin + 1, "{") || IsWord(range.begin + 1, "TextArgument"));
    }

    bool IsSpanType(usize begin) const noexcept {
        return IsWord(begin, "Span") || (IsPunct(begin + 1, "::") && IsWord(begin + 2, "Span"));
    }

    // `{이름, 값}, TextArgument{이름, 값}, …`다.
    CodeFormatGap ReadArgumentList(FormatRange list, usize use,
                                   Array<CodeFormatArgument>& out) noexcept {
        usize begin = list.begin;
        while (begin < list.end) {
            FormatRange element = NextPart(begin, list.end);
            begin = element.end + 1;
            if (IsWord(element.begin, "TextArgument")) {
                ++element.begin;
            }

            if (element.IsEmpty() || !IsPunct(element.begin, "{") ||
                match_[element.begin] != element.end - 1) {
                return CodeFormatGap::Arguments;
            }

            const usize close = element.end - 1;
            const FormatRange name = NextPart(element.begin + 1, close);
            if (name.end == close) {
                return CodeFormatGap::Arguments;
            }

            const CodeFormatGap gap = ReadArgumentName(name, use, out);
            if (gap != CodeFormatGap::None) {
                return gap;
            }
        }

        return CodeFormatGap::None;
    }

    CodeFormatGap ReadArgumentName(FormatRange range, usize use,
                                   Array<CodeFormatArgument>& out) noexcept {
        CodeFormatArgument argument;
        StringView value;
        usize last = IndexNone;
        const bool isLiteral = range.end - range.begin == 1 && ReadPlainString(range.begin, value);
        if (!isLiteral && !IsQualifiedName(range, last)) {
            return CodeFormatGap::ArgumentName;
        }

        if (!isLiteral) {
            FormatDeclaration declaration;
            const FormatLookup lookup = FindDeclaration(range, last, use, declaration);
            if (lookup == FormatLookup::Unclear || lookup == FormatLookup::Split) {
                return GapOf(lookup);
            }

            argument.isConstant = lookup == FormatLookup::Missing;
            if (!argument.isConstant && !ReadStringConstant(declaration, value)) {
                return CodeFormatGap::ArgumentName;
            }
        }

        if (argument.isConstant ? AppendName(range, argument.text)
                                : Keep(argument.text.TryAssign(value))) {
            (void)Keep(out.TryPushBack(Move(argument)));
        }

        return CodeFormatGap::None;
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

    // 바뀌지 않는 `NAME = "x"`·`NAME{"x"}`·`NAME[] = "x"`의 x다(매개변수의 기본값과 객체의 멤버는
    // 아니다).
    bool ReadStringConstant(const FormatDeclaration& declaration,
                            StringView& value) const noexcept {
        const usize name = declaration.position;
        const usize scope = parent_[name];
        if (!declaration.isConstant ||
            (scope != IndexNone &&
             (!IsPunct(scope, "{") || (ClassName(scope) != IndexNone && !declaration.isStatic)))) {
            return false;
        }

        usize index = name + 1;
        index = IsPunct(index, "[") ? After(index) : index;
        if (!IsPunct(index, "=") && !IsPunct(index, "{")) {
            return false;
        }

        ++index;
        return ReadPlainString(index, value) && IsInOneBranch(name, index + 2) &&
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
        const bool isBalanced = close != IndexNone;
        FormatRange pattern;
        FormatRange arguments{open + 1, isBalanced ? close : open + 1};
        if (!isStatic) {
            if (isBalanced && arguments.IsEmpty()) {
                // `settings.Format()`은 다른 타입의 함수다.
                return;
            }

            pattern = FormatRange{PostfixBegin(before), before};
        } else if (isBalanced) {
            // 패턴 식의 템플릿 인자에도 쉼표가 있을 수 있으므로 마지막 쉼표에서 나눈다.
            FormatRange part = NextPart(open + 1, close);
            while (part.end < close) {
                pattern = FormatRange{open + 1, part.end};
                arguments = FormatRange{part.end + 1, close};
                part = NextPart(part.end + 1, close);
            }
        }

        FormatTarget target{call.patterns, call.gap};
        if (IsPunct(Before(pattern.begin), ">")) {
            // `Pick<T>(x).Format(…)`의 `(x)`는 패턴이 아니다.
            target.AddGap(CodeFormatGap::CallResult);
        } else {
            ResolvePattern(pattern, format, 0, target);
        }

        CodeFormatGap argumentGap = isBalanced ? ReadArguments(arguments, format, call.arguments)
                                               : CodeFormatGap::Unbalanced;
        const bool isTextCall = isStatic || target.isText || HasText(call.patterns) ||
                                !call.arguments.IsEmpty() ||
                                (isBalanced && IsArgumentList(arguments));
        if (!isTextCall && call.patterns.IsEmpty()) {
            // 인자도 패턴도 문구의 꼴이 아니다. 다른 타입의 Format이다.
            return;
        }

        const usize begin = isStatic ? format : pattern.begin;
        if (isBalanced && !IsInOneBranch(begin, close + 1)) {
            argumentGap = CodeFormatGap::Preprocessor;
        }

        call.isUncertain = !isTextCall;
        call.argumentsRead = argumentGap == CodeFormatGap::None;
        if (!call.argumentsRead) {
            call.gap = argumentGap;
            call.arguments.Clear();
        }

        if (ClassContextOf(format, call.classContext)) {
            (void)Keep(out_.calls.TryPushBack(Move(call)));
        }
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

        const bool isText = declaration.IsText();
        StringView value;
        if (!isText && ((declaration.type != "StringView" && declaration.type != "char") ||
                        !ReadStringConstant(declaration, value))) {
            return;
        }

        CodeFormatConstant constant;
        if (!QualifiedNameOf(name, constant.name, constant.inClass) ||
            (constant.inClass && !declaration.isStatic)) {
            return;
        }

        constant.isText = isText;
        constant.isArray = isText && isArray;
        if (isText) {
            FormatTarget target{constant.patterns, constant.gap};
            ResolveInitializer(name, FormatElement{isArray, IndexNone}, 0, target);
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
    // 토큰이 든 전처리 갈래와 갈래의 바깥 갈래다(0은 조건 밖).
    Array<usize> branch_;
    Array<usize> branchParent_;
    Result<void> status_ = Result<void>::Success();
};

} // namespace

CodeFormatPattern::CodeFormatPattern() noexcept
    : name(TextAllocator()), key(TextAllocator()), source(TextAllocator()) {
}

CodeFormatArgument::CodeFormatArgument() noexcept : text(TextAllocator()) {
}

CodeFormatCall::CodeFormatCall() noexcept
    : classContext(TextAllocator()), patterns(TextAllocator()), arguments(TextAllocator()) {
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
        return "a variable may change after its declaration";
    case CodeFormatGap::UnknownName:
        return "a constant was not found or is ambiguous";
    case CodeFormatGap::ArgumentName:
        return "an argument name is not a string constant";
    case CodeFormatGap::Declaration:
        return "a declaration could not be read";
    case CodeFormatGap::Preprocessor:
        return "a preprocessor condition splits the call or a declaration";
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

bool CodeFormatIsMemberVisible(StringView qualified, StringView context) noexcept {
    const auto parentOf = [](StringView name) noexcept {
        constexpr StringView Separator = "::";
        const usize at =
            name.Find(Separator, StringComparison::CaseSensitive, StringSearchDirection::FromEnd);
        return at == IndexNone ? StringView() : name.SliceBytes(0, at);
    };
    const StringView owner = parentOf(qualified);
    while (!context.IsEmpty()) {
        if (CodeFormatNameEndsWith(owner, context)) {
            return true;
        }

        context = parentOf(context);
    }

    return false;
}

Result<void> ScanCodeFormats(StringView text, Span<const ScannedCodeText> texts,
                             bool collectConstants, CodeFormatScanResult& out) noexcept {
    out.calls.Clear();
    out.constants.Clear();
    CodeFormatScanner scanner(text, texts, out);
    return scanner.Run(collectConstants);
}

} // namespace rocks

#include "CodeFormatSyntax.h"
#include "CodeFormatScan.h"

#include <Localization/TextMemory.h>

namespace rocks {

namespace {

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

// 조건부 컴파일의 갈래를 나누는 전처리 낱말이다.
constexpr StringView FormatBranchBegins[] = {"if", "ifdef", "ifndef"};
constexpr StringView FormatBranchNexts[] = {"elif", "elifdef", "elifndef", "else"};

} // namespace

bool CodeFormatIsOneOf(StringView word, Span<const StringView> words) noexcept {
    for (const StringView candidate : words) {
        if (word == candidate) {
            return true;
        }
    }

    return false;
}

CodeFormatSyntax::CodeFormatSyntax(StringView text) noexcept
    : lexer_(text), tokens_(TextAllocator()), match_(TextAllocator()), parent_(TextAllocator()),
      branch_(TextAllocator()), branchParent_(TextAllocator()) {
}

Result<void> CodeFormatSyntax::ReadTokens() noexcept {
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

Result<void> CodeFormatSyntax::ReadDirective(usize& branch) noexcept {
    lexer_.StopAtLineEnd(true);
    CodeToken token;
    lexer_.Next(token);
    const StringView word =
        token.kind == CodeTokenKind::Identifier ? lexer_.TextOf(token) : StringView();
    while (token.kind != CodeTokenKind::DirectiveEnd && token.kind != CodeTokenKind::End) {
        lexer_.Next(token);
    }

    lexer_.StopAtLineEnd(false);
    const bool begins = CodeFormatIsOneOf(word, FormatBranchBegins);
    if (begins || (branch != 0 && CodeFormatIsOneOf(word, FormatBranchNexts))) {
        const usize parent = begins ? branch : branchParent_[branch];
        branch = branchParent_.Size();
        return branchParent_.TryPushBack(parent);
    }

    if (word == "endif" && branch != 0) {
        branch = branchParent_[branch];
    }

    return Result<void>::Success();
}

bool CodeFormatSyntax::IsInOneBranch(usize begin, usize end) const noexcept {
    for (usize index = begin; index < end && index < tokens_.Size(); ++index) {
        if (branch_[index] != branch_[begin]) {
            return false;
        }
    }

    return true;
}

bool CodeFormatSyntax::BranchEncloses(usize name, usize use) const noexcept {
    usize branch = branch_[use];
    while (branch != IndexNone && branch != branch_[name]) {
        branch = branchParent_[branch];
    }

    return branch != IndexNone;
}

char CodeFormatSyntax::PunctOf(const CodeToken& token) const noexcept {
    return token.kind == CodeTokenKind::Punct && token.end == token.begin + 1
               ? lexer_.At(token.begin)
               : '\0';
}

bool CodeFormatSyntax::IsOpening(const CodeToken& token) const noexcept {
    const char c = PunctOf(token);
    return c == '(' || c == '[' || c == '{';
}

bool CodeFormatSyntax::IsClosing(const CodeToken& token) const noexcept {
    const char c = PunctOf(token);
    return c == ')' || c == ']' || c == '}';
}

bool CodeFormatSyntax::Closes(const CodeToken& open, const CodeToken& close) const noexcept {
    const char c = PunctOf(open);
    const char wanted = c == '(' ? ')' : c == '[' ? ']' : '}';
    return PunctOf(close) == wanted;
}

StringView CodeFormatSyntax::TokenAt(usize index) const noexcept {
    return index < tokens_.Size() ? lexer_.TextOf(tokens_[index]) : StringView();
}

bool CodeFormatSyntax::IsPunct(usize index, StringView punct) const noexcept {
    return index < tokens_.Size() && tokens_[index].kind == CodeTokenKind::Punct &&
           TokenAt(index) == punct;
}

bool CodeFormatSyntax::IsIdentifier(usize index) const noexcept {
    return index < tokens_.Size() && tokens_[index].kind == CodeTokenKind::Identifier;
}

bool CodeFormatSyntax::IsWord(usize index, StringView word) const noexcept {
    return IsIdentifier(index) && TokenAt(index) == word;
}

bool CodeFormatSyntax::IsName(usize index) const noexcept {
    return IsIdentifier(index) && !CodeFormatIsOneOf(TokenAt(index), FormatKeywords);
}

bool CodeFormatSyntax::IsMemberAccess(usize index) const noexcept {
    return IsPunct(index, ".") || IsPunct(index, "->");
}

usize CodeFormatSyntax::Before(usize index) noexcept {
    return index == 0 || index == IndexNone ? IndexNone : index - 1;
}

usize CodeFormatSyntax::After(usize index) const noexcept {
    const usize match = match_[index];
    return match != IndexNone && match > index ? match + 1 : index + 1;
}

bool CodeFormatSyntax::IsAssigned(usize name) const noexcept {
    return IsPunct(name + 1, "=") && !IsPunct(name + 2, "=");
}

CodeFormatRange CodeFormatSyntax::Unwrapped(CodeFormatRange range) const noexcept {
    while (!range.IsEmpty() && IsPunct(range.begin, "(") && match_[range.begin] == range.end - 1) {
        ++range.begin;
        --range.end;
    }

    return range;
}

CodeFormatRange CodeFormatSyntax::NextPart(usize begin, usize end) const noexcept {
    usize index = begin;
    while (index < end && !IsPunct(index, ",")) {
        index = After(index);
    }

    return CodeFormatRange{begin, index < end ? index : end};
}

usize CodeFormatSyntax::ExpressionEnd(usize begin) const noexcept {
    usize index = begin;
    while (index < tokens_.Size() && !IsPunct(index, ",") && !IsPunct(index, ";") &&
           !IsClosing(tokens_[index])) {
        index = After(index);
    }

    return index < tokens_.Size() ? index : tokens_.Size();
}

bool CodeFormatSyntax::IsQualifiedName(CodeFormatRange range, usize& last) const noexcept {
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

bool CodeFormatSyntax::IsNamespaceBrace(usize brace) const noexcept {
    usize index = Before(brace);
    while (IsPunct(index, "::") || (IsIdentifier(index) && !IsWord(index, "namespace"))) {
        index = Before(index);
    }

    return IsWord(index, "namespace");
}

usize CodeFormatSyntax::ClassNameAfter(usize keyword) const noexcept {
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

    const bool isHead =
        IsPunct(index, "{") || IsPunct(index, ":") || IsPunct(index, "<") || IsWord(index, "final");
    return isHead ? name : IndexNone;
}

usize CodeFormatSyntax::ClassName(usize brace) const noexcept {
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

usize CodeFormatSyntax::StatementEnd(usize index) const noexcept {
    while (index < tokens_.Size()) {
        if (IsIdentifier(index) && CodeFormatIsOneOf(TokenAt(index), FormatStatements)) {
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

usize CodeFormatSyntax::AfterRequires(usize index) const noexcept {
    if (!IsWord(index, "requires") || !IsWord(index + 1, "requires")) {
        return index;
    }

    constexpr usize RequiresTokens = 2;
    index += RequiresTokens;
    index = IsPunct(index, "(") ? After(index) : index;
    return IsPunct(index, "{") ? After(index) : index;
}

bool CodeFormatSyntax::BodyOf(usize open, CodeFormatRange& body) const noexcept {
    const usize close = match_[open];
    if (close == IndexNone) {
        return false;
    }

    if (IsStatementParen(open)) {
        body = CodeFormatRange{close, StatementEnd(close + 1)};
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

            body = CodeFormatRange{close, match_[index]};
            return match_[index] != IndexNone;
        }

        if (IsPunct(index, ";")) {
            body = CodeFormatRange{close, index};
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

bool CodeFormatSyntax::IsStatementParen(usize open) const noexcept {
    usize before = Before(open);
    before = IsWord(before, "constexpr") ? Before(before) : before;
    return IsPunct(open, "(") && IsIdentifier(before) &&
           CodeFormatIsOneOf(TokenAt(before), FormatStatements);
}

bool CodeFormatSyntax::IsInBody(usize open, usize use) const noexcept {
    CodeFormatRange body;
    return BodyOf(open, body) && body.begin < use && use < body.end;
}

bool CodeFormatSyntax::IsVisibleIn(usize scope, usize use) const noexcept {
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

bool CodeFormatSyntax::ReadDeclaration(usize name,
                                       CodeFormatDeclaration& declaration) const noexcept {
    declaration = CodeFormatDeclaration{};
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

    while (IsIdentifier(index) && CodeFormatIsOneOf(TokenAt(index), FormatSpecifiers)) {
        const bool isConstexpr = IsWord(index, "constexpr");
        declaration.isConstant = declaration.isConstant || isConstexpr ||
                                 (!declaration.isPointer && IsWord(index, "const"));
        declaration.isStatic = declaration.isStatic || isConstexpr || IsWord(index, "static");
        index = Before(index);
    }

    // 선언이 시작할 수 있는 자리다(식의 가운데가 아니다).
    return index == IndexNone || IsPunct(index, "(") || IsPunct(index, ",") ||
           IsPunct(index, ";") || IsPunct(index, "{") || IsPunct(index, "}") ||
           IsPunct(index, ":") || IsPunct(index, ")") || IsPunct(index, "]") || IsPunct(index, ">");
}

bool CodeFormatSyntax::EndsDeclaredName(usize name) const noexcept {
    return IsAssigned(name) || IsPunct(name + 1, "{") || IsPunct(name + 1, "[") ||
           IsPunct(name + 1, ",") || IsPunct(name + 1, ")") || IsPunct(name + 1, ";") ||
           IsPunct(name + 1, ":");
}

bool CodeFormatSyntax::IsUnreadDeclaration(usize name, usize use) const noexcept {
    const usize scope = parent_[name];
    const usize before = Before(name);
    const bool hasInitializer =
        IsAssigned(name) || IsPunct(name + 1, "{") || IsPunct(name + 1, "(");
    CodeFormatDeclaration declaration;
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

CodeFormatLookup CodeFormatSyntax::FindNearest(StringView word, usize use,
                                               CodeFormatDeclaration& declaration) noexcept {
    String context(TextAllocator());
    if (!ClassContextOf(use, context)) {
        return CodeFormatLookup::Unclear;
    }

    // 다른 클래스에도 같은 이름이 있으면 상속한 것일 수 있다.
    bool isHidden = false;
    for (usize index = use; index > 0; --index) {
        const usize name = index - 1;
        if (!IsWord(name, word)) {
            continue;
        }

        if (IsUnreadDeclaration(name, use)) {
            return CodeFormatLookup::Unclear;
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
            return CodeFormatLookup::Unclear;
        }

        return BranchEncloses(name, use) ? CodeFormatLookup::Found : CodeFormatLookup::Split;
    }

    return IsDeclaredLater(word, use, IndexNone) ? CodeFormatLookup::Unclear
                                                 : CodeFormatLookup::Missing;
}

bool CodeFormatSyntax::IsDeclaredLater(StringView word, usize use, usize found) const noexcept {
    for (usize scope = parent_[use]; scope != IndexNone; scope = parent_[scope]) {
        if (!IsPunct(scope, "{") || ClassName(scope) == IndexNone) {
            continue;
        }

        if (found != IndexNone && found > scope) {
            return false;
        }

        const usize close = match_[scope] == IndexNone ? tokens_.Size() : match_[scope];
        CodeFormatDeclaration later;
        for (usize index = use; index < close; ++index) {
            if (parent_[index] == scope && IsWord(index, word) && EndsDeclaredName(index) &&
                ReadDeclaration(index, later)) {
                return true;
            }
        }
    }

    return false;
}

bool CodeFormatSyntax::IsMemberOf(usize name, StringView context) noexcept {
    String qualified(TextAllocator());
    bool inClass = false;
    return QualifiedNameOf(name, qualified, inClass) &&
           CodeFormatIsMemberVisible(qualified.View(), context);
}

bool CodeFormatSyntax::ClassContextOf(usize use, String& out) noexcept {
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

bool CodeFormatSyntax::AppendScope(StringView name, String& out) noexcept {
    return (out.IsEmpty() || Keep(out.TryAppend("::"))) && Keep(out.TryAppend(name));
}

bool CodeFormatSyntax::AppendDefinitionClass(usize top, String& out) noexcept {
    usize begin = top;
    for (usize before = Before(begin); before != IndexNone; before = Before(begin)) {
        const bool isInitializer =
            IsPunct(before, "}") && (IsPunct(begin, ",") || IsPunct(begin, "{"));
        if (IsPunct(before, ";") || IsPunct(before, "{") ||
            (IsPunct(before, "}") && !isInitializer)) {
            break;
        }

        begin = IsClosing(tokens_[before]) && match_[before] != IndexNone ? match_[before] : before;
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

usize CodeFormatSyntax::DefinitionSeparator(usize open) const noexcept {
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

bool CodeFormatSyntax::AppendClassPath(usize separator, String& out) noexcept {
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

bool CodeFormatSyntax::QualifiedNameOf(usize name, String& out, bool& inClass) noexcept {
    const usize owner = parent_[name];
    inClass = owner != IndexNone && ClassName(owner) != IndexNone;
    Array<usize> scopes(TextAllocator());
    for (usize scope = parent_[name]; scope != IndexNone; scope = parent_[scope]) {
        if (!IsPunct(scope, "{") || (!IsNamespaceBrace(scope) && ClassName(scope) == IndexNone)) {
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

bool CodeFormatSyntax::Names(usize name, StringView written) noexcept {
    String qualified(TextAllocator());
    bool inClass = false;
    return QualifiedNameOf(name, qualified, inClass) &&
           CodeFormatNameEndsWith(qualified.View(), written);
}

CodeFormatLookup CodeFormatSyntax::FindDeclaration(CodeFormatRange range, usize last, usize use,
                                                   CodeFormatDeclaration& declaration) noexcept {
    if (range.begin == last) {
        return FindNearest(TokenAt(last), use, declaration);
    }

    String written(TextAllocator());
    if (!AppendName(range, written)) {
        return CodeFormatLookup::Unclear;
    }

    CodeFormatLookup found = CodeFormatLookup::Missing;
    for (usize index = use; index > 0; --index) {
        const usize name = index - 1;
        CodeFormatDeclaration candidate;
        if (!IsWord(name, TokenAt(last)) || IsPunct(Before(name), "::") ||
            (!IsAssigned(name) && !IsPunct(name + 1, "{") && !IsPunct(name + 1, "[")) ||
            !ReadDeclaration(name, candidate) || !Names(name, written.View())) {
            continue;
        }

        if (found != CodeFormatLookup::Missing) {
            // `a::Row::T`와 `b::Row::T`를 `Row::T`로 가를 수 없다.
            return CodeFormatLookup::Unclear;
        }

        declaration = candidate;
        found = BranchEncloses(name, use) ? CodeFormatLookup::Found : CodeFormatLookup::Split;
    }

    return found;
}

bool CodeFormatSyntax::AppendName(CodeFormatRange range, String& out) noexcept {
    const usize begin = IsPunct(range.begin, "::") ? range.begin + 1 : range.begin;
    for (usize index = begin; index < range.end; ++index) {
        if (!Keep(out.TryAppend(TokenAt(index)))) {
            return false;
        }
    }

    return true;
}

bool CodeFormatSyntax::Keep(Result<void> result) noexcept {
    const bool succeeded = static_cast<bool>(result);
    if (!succeeded && status_) {
        status_ = Move(result);
    }

    return succeeded;
}

} // namespace rocks

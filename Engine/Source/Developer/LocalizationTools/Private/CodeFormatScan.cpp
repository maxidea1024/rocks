#include "CodeFormatScan.h"
#include "CodeFormatSyntax.h"

#include <Localization/TextMemory.h>

namespace rocks {

namespace {

// 이름을 따라가는 깊이 상한이다(`A = B`, `B = C` …와 겹친 조건식). 서로를 가리키는 잘못된 코드에서
// 끝나게 한다.
constexpr uint32 FormatMaxDepth = 32;

// 변수를 그대로 넘겨도 값을 바꾸지 않는 호출이다(나머지는 참조로 받아 바꿀 수 있다고 본다).
constexpr StringView FormatReadingCalls[] = {"Format", "Move", "Text", "TextLiteral"};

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

class CodeFormatScanner : private CodeFormatSyntax {
public:
    CodeFormatScanner(StringView text, Span<const ScannedCodeText> texts,
                      CodeFormatScanResult& out) noexcept
        : CodeFormatSyntax(text), texts_(texts), out_(out) {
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
    static CodeFormatGap GapOf(CodeFormatLookup lookup) noexcept {
        return lookup == CodeFormatLookup::Split ? CodeFormatGap::Preprocessor
                                                 : CodeFormatGap::Declaration;
    }

    // ---- 패턴 ----

    // use 자리에서 쓴 패턴 식 range가 될 수 있는 문구를 모두 target에 더한다.
    void ResolvePattern(CodeFormatRange range, usize use, uint32 depth,
                        FormatTarget& target) noexcept {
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
            ResolvePattern(CodeFormatRange{range.begin, range.end - CloneTokens}, use, depth + 1,
                           target);
            return;
        }

        const usize closer = range.end - 1;
        const usize open = match_[closer];
        usize last = IndexNone;
        const bool enclosed = IsClosing(tokens_[closer]) && open != IndexNone &&
                              open > range.begin &&
                              IsQualifiedName(CodeFormatRange{range.begin, open}, last);
        if (enclosed && IsPunct(closer, "]")) {
            const FormatElement element{true, ReadIndex(CodeFormatRange{open + 1, closer})};
            ResolveName(CodeFormatRange{range.begin, open}, last, use, element, depth, target);
        } else if (enclosed) {
            ResolveCall(CodeFormatRange{open + 1, closer}, last, use, depth, target);
        } else if (IsQualifiedName(range, last)) {
            ResolveName(range, last, use, FormatElement{}, depth, target);
        } else {
            target.AddGap(HasMemberAccess(range) ? CodeFormatGap::Member
                                                 : CodeFormatGap::Expression);
        }
    }

    // 첨자가 십진 정수 리터럴 하나면 그 값이다(`Rows[0]`, `Rows[1u]`). 아니면 IndexNone이다.
    usize ReadIndex(CodeFormatRange range) const noexcept {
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
    bool ResolveConditional(CodeFormatRange range, usize use, uint32 depth,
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

        ResolvePattern(CodeFormatRange{question + 1, colon}, use, depth + 1, target);
        ResolvePattern(CodeFormatRange{colon + 1, range.end}, use, depth + 1, target);
        return true;
    }

    // `NAME(<inside>)`·`NAME{<inside>}`다. last는 NAME의 마지막 이름이다.
    void ResolveCall(CodeFormatRange inside, usize last, usize use, uint32 depth,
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
    void ResolveName(CodeFormatRange range, usize last, usize use, FormatElement element,
                     uint32 depth, FormatTarget& target) noexcept {
        CodeFormatDeclaration declaration;
        const CodeFormatLookup lookup = FindDeclaration(range, last, use, declaration);
        if (lookup == CodeFormatLookup::Missing) {
            CodeFormatPattern pattern;
            pattern.isElement = element.isUsed;
            pattern.element = element.index;
            pattern.position = target.position;
            if (AppendName(range, pattern.name)) {
                (void)Keep(target.patterns.TryPushBack(Move(pattern)));
            }

            return;
        }

        if (lookup != CodeFormatLookup::Found) {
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
            const CodeFormatRange elements{name + 2, match_[scope]};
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
        CodeFormatRange body;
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
            CodeFormatDeclaration other;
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
        return IsName(callee) && !CodeFormatIsOneOf(TokenAt(callee), FormatReadingCalls);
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
            ResolveElements(CodeFormatRange{begin, end}, name, element.index, depth, target);
        } else {
            ResolvePattern(CodeFormatRange{begin, end}, name, depth + 1, target);
        }
    }

    // name의 초깃값 목록에서 index번째(IndexNone이면 모든) 원소를 따라간다.
    void ResolveElements(CodeFormatRange list, usize name, usize index, uint32 depth,
                         FormatTarget& target) noexcept {
        // 배열 상수를 모을 때는 바깥 배열의 자리만 적는다.
        const bool isOutermost = target.position == IndexNone;
        bool isFound = false;
        usize position = 0;
        usize begin = list.begin;
        while (begin < list.end && status_) {
            const CodeFormatRange element = NextPart(begin, list.end);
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

    bool HasMemberAccess(CodeFormatRange range) const noexcept {
        for (usize index = range.begin; index < range.end; index = After(index)) {
            if (IsMemberAccess(index)) {
                return true;
            }
        }

        return false;
    }

    // ---- 인자 ----

    // use 자리에서 넘긴 인자 식의 이름을 모두 out에 더한다. 따라가지 못하면 그 까닭이다.
    CodeFormatGap ReadArguments(CodeFormatRange range, usize use,
                                Array<CodeFormatArgument>& out) noexcept {
        range = Unwrapped(range);
        if (range.IsEmpty()) {
            // `Span<const TextArgument>()`다.
            return CodeFormatGap::None;
        }

        const usize closer = range.end - 1;
        if (IsPunct(range.begin, "{") && match_[range.begin] == closer) {
            return ReadArgumentList(CodeFormatRange{range.begin + 1, closer}, use, out);
        }

        if (IsPunct(closer, ")") && match_[closer] != IndexNone && match_[closer] > range.begin &&
            IsPunct(match_[closer] - 1, ">") && IsSpanType(range.begin)) {
            return ReadArguments(CodeFormatRange{match_[closer] + 1, closer}, use, out);
        }

        // `const TextArgument arguments[] = {…};`다.
        if (range.end - range.begin != 1 || !IsName(range.begin)) {
            return CodeFormatGap::Arguments;
        }

        CodeFormatDeclaration declaration;
        const CodeFormatLookup lookup = FindNearest(TokenAt(range.begin), use, declaration);
        if (lookup == CodeFormatLookup::Unclear || lookup == CodeFormatLookup::Split) {
            return GapOf(lookup);
        }

        const usize name = declaration.position;
        if (lookup == CodeFormatLookup::Missing || declaration.type != "TextArgument" ||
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

        return ReadArgumentList(CodeFormatRange{list + 1, match_[list]}, name, out);
    }

    // `{{…`·`{TextArgument{…`면 읽지 못해도 문구에 넘기는 인자다.
    bool IsArgumentList(CodeFormatRange range) const noexcept {
        range = Unwrapped(range);
        return IsPunct(range.begin, "{") &&
               (IsPunct(range.begin + 1, "{") || IsWord(range.begin + 1, "TextArgument"));
    }

    bool IsSpanType(usize begin) const noexcept {
        return IsWord(begin, "Span") || (IsPunct(begin + 1, "::") && IsWord(begin + 2, "Span"));
    }

    // `{이름, 값}, TextArgument{이름, 값}, …`다.
    CodeFormatGap ReadArgumentList(CodeFormatRange list, usize use,
                                   Array<CodeFormatArgument>& out) noexcept {
        usize begin = list.begin;
        while (begin < list.end) {
            CodeFormatRange element = NextPart(begin, list.end);
            begin = element.end + 1;
            if (IsWord(element.begin, "TextArgument")) {
                ++element.begin;
            }

            if (element.IsEmpty() || !IsPunct(element.begin, "{") ||
                match_[element.begin] != element.end - 1) {
                return CodeFormatGap::Arguments;
            }

            const usize close = element.end - 1;
            const CodeFormatRange name = NextPart(element.begin + 1, close);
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

    CodeFormatGap ReadArgumentName(CodeFormatRange range, usize use,
                                   Array<CodeFormatArgument>& out) noexcept {
        CodeFormatArgument argument;
        StringView value;
        usize last = IndexNone;
        const bool isLiteral = range.end - range.begin == 1 && ReadPlainString(range.begin, value);
        if (!isLiteral && !IsQualifiedName(range, last)) {
            return CodeFormatGap::ArgumentName;
        }

        if (!isLiteral) {
            CodeFormatDeclaration declaration;
            const CodeFormatLookup lookup = FindDeclaration(range, last, use, declaration);
            if (lookup == CodeFormatLookup::Unclear || lookup == CodeFormatLookup::Split) {
                return GapOf(lookup);
            }

            argument.isConstant = lookup == CodeFormatLookup::Missing;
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
    bool ReadStringConstant(const CodeFormatDeclaration& declaration,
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
        CodeFormatRange pattern;
        CodeFormatRange arguments{open + 1, isBalanced ? close : open + 1};
        if (!isStatic) {
            if (isBalanced && arguments.IsEmpty()) {
                // `settings.Format()`은 다른 타입의 함수다.
                return;
            }

            pattern = CodeFormatRange{PostfixBegin(before), before};
        } else if (isBalanced) {
            // 패턴 식의 템플릿 인자에도 쉼표가 있을 수 있으므로 마지막 쉼표에서 나눈다.
            CodeFormatRange part = NextPart(open + 1, close);
            while (part.end < close) {
                pattern = CodeFormatRange{open + 1, part.end};
                arguments = CodeFormatRange{part.end + 1, close};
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
        CodeFormatDeclaration declaration;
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

    Span<const ScannedCodeText> texts_;
    CodeFormatScanResult& out_;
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

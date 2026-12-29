#pragma once

#include "CodeTextLexer.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

// Format 호출 읽기(CodeFormatScan.cpp)가 쓰는 C++ 구문이다: 토큰과 괄호의 짝, 전처리 갈래, 이름의
// 선언과 보이는 범위, 클래스 문맥(Docs/Design/Localization 7.7절 text-check (3a)). 컴파일하지
// 않으므로 확실하지 않은 것은 CodeFormatLookup::Unclear로 알린다. 모듈 안에서만 쓴다.
namespace rocks {

// word가 words 가운데 하나인지다.
bool CodeFormatIsOneOf(StringView word, Span<const StringView> words) noexcept;

// 토큰 구간이다(end는 다음 자리).
struct CodeFormatRange {
    usize begin = 0;
    usize end = 0;

    bool IsEmpty() const noexcept {
        return begin >= end;
    }
};

// 이름의 선언이다. position은 이름 토큰이다.
struct CodeFormatDeclaration {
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
enum class CodeFormatLookup : uint8 {
    Missing,
    Found,
    // 선언일 수 있지만 읽지 못하는 자리가 더 가깝거나, 어느 선언인지 가를 수 없다.
    Unclear,
    // 선언이 쓰는 자리를 감싸지 않는 전처리 갈래에 있다.
    Split
};

// 파일 하나의 구문이다. 자리(usize)는 토큰의 자리이고, 끝을 넘은 자리와 IndexNone은 모든 확인이
// 거짓이다. ReadTokens를 먼저 부른다. 할당 실패는 status_가 기억한다(Keep).
class CodeFormatSyntax {
protected:
    explicit CodeFormatSyntax(StringView text) noexcept;

    // 전처리 줄을 뺀 토큰과 괄호의 짝(match_)·둘러싼 여는 괄호(parent_)·전처리 갈래(branch_)를
    // 만든다.
    Result<void> ReadTokens() noexcept;

    // 전처리 줄 하나를 지나고, 조건이면 지금 갈래 branch를 바꾼다.
    Result<void> ReadDirective(usize& branch) noexcept;

    // [begin, end)의 토큰이 모두 같은 전처리 갈래에 있는지다.
    bool IsInOneBranch(usize begin, usize end) const noexcept;

    // name의 갈래가 use를 감싸는지다(name을 컴파일하면 use도 그 선언을 본다).
    bool BranchEncloses(usize name, usize use) const noexcept;

    char PunctOf(const CodeToken& token) const noexcept;

    bool IsOpening(const CodeToken& token) const noexcept;

    bool IsClosing(const CodeToken& token) const noexcept;

    bool Closes(const CodeToken& open, const CodeToken& close) const noexcept;

    StringView TokenAt(usize index) const noexcept;

    bool IsPunct(usize index, StringView punct) const noexcept;

    bool IsIdentifier(usize index) const noexcept;

    bool IsWord(usize index, StringView word) const noexcept;

    // 키워드가 아닌 식별자다.
    bool IsName(usize index) const noexcept;

    bool IsMemberAccess(usize index) const noexcept;

    // 앞 자리다. 처음이면 IndexNone이다(IndexNone을 넣어도 IndexNone — 모든 확인이 거짓이 된다).
    static usize Before(usize index) noexcept;

    // 괄호 묶음을 통째로 지난 다음 자리다.
    usize After(usize index) const noexcept;

    // `NAME =`인지다(`NAME ==`는 아니다).
    bool IsAssigned(usize name) const noexcept;

    // 바깥 괄호를 벗긴다.
    CodeFormatRange Unwrapped(CodeFormatRange range) const noexcept;

    // begin부터 맨 바깥 쉼표까지다(없으면 end까지).
    CodeFormatRange NextPart(usize begin, usize end) const noexcept;

    // begin에서 시작한 식의 끝이다(맨 바깥 `,`·`;`·닫는 괄호 앞).
    usize ExpressionEnd(usize begin) const noexcept;

    // `A::B::C`(맨 앞 `::`는 있어도 된다)가 구간 전체인지다. 맞으면 last는 마지막 이름의 자리다.
    bool IsQualifiedName(CodeFormatRange range, usize& last) const noexcept;

    // brace가 namespace의 여는 중괄호인지다.
    bool IsNamespaceBrace(usize brace) const noexcept;

    // 클래스 키워드와 이름 사이의 `ROCKS_X_API`·`alignas(16)`·`[[nodiscard]]`를 지난 이름이다. 뒤가
    // 클래스 머리가 아니면(`template <class T>`의 T) IndexNone이다.
    usize ClassNameAfter(usize keyword) const noexcept;

    // brace가 클래스 본문의 여는 중괄호면 클래스 이름의 자리다(아니면 IndexNone).
    usize ClassName(usize brace) const noexcept;

    // index에서 시작한 문장의 마지막 토큰이다(`if`의 `else`까지). 끝을 찾지 못하면 IndexNone이다.
    usize StatementEnd(usize index) const noexcept;

    // `requires requires (T t) { … }`의 다음 자리다(requires 식의 중괄호는 본문이 아니다). index가
    // 그 꼴이 아니면 index다.
    usize AfterRequires(usize index) const noexcept;

    // 여는 괄호 open의 선언이 보이는 구간 (닫는 괄호, 끝)이다(함수·람다의 초기화 목록과 본문이나
    // 문장 하나). 없으면 거짓이다.
    bool BodyOf(usize open, CodeFormatRange& body) const noexcept;

    // `for (`·`if (`·`if constexpr (`의 여는 괄호인지다.
    bool IsStatementParen(usize open) const noexcept;

    bool IsInBody(usize open, usize use) const noexcept;

    // 여는 괄호 scope(IndexNone이면 파일) 바로 안의 선언이 use에서 보이는지다. namespace 중괄호는
    // 이름을 가리지 않는다.
    bool IsVisibleIn(usize scope, usize use) const noexcept;

    // name 자리의 식별자가 선언하는 이름이면 그 선언이다(`<타입> [&*const] NAME`).
    bool ReadDeclaration(usize name, CodeFormatDeclaration& declaration) const noexcept;

    // 선언한 이름 다음에 올 수 있는 토큰인지다.
    bool EndsDeclaredName(usize name) const noexcept;

    // name이 use에서 보이는 선언일 수 있지만 읽지 못하는 꼴인지다. 그러면 바깥의 같은 이름으로
    // 가지 않는다: `Text x(…)`, `auto& [a, x]`, `[x = …]`, `T a = …, x = …`, `decltype(…) x`,
    // `T (&x)[N]`.
    bool IsUnreadDeclaration(usize name, usize use) const noexcept;

    // 한정자 없는 이름 word의, use에서 보이는 가장 가까운 앞 선언이다.
    CodeFormatLookup FindNearest(StringView word, usize use,
                                 CodeFormatDeclaration& declaration) noexcept;

    // use를 둘러싼 클래스가 use 뒤에서 word를 선언하는지다(메서드 본문은 뒤의 멤버도 본다). found가
    // 그 클래스 안의 선언이면 거짓이다.
    bool IsDeclaredLater(StringView word, usize use, usize found) const noexcept;

    // name(클래스 범위의 선언)의 클래스가 context의 코드에서 한정자 없이 보이는지다.
    bool IsMemberOf(usize name, StringView context) noexcept;

    // use의 코드가 속한 클래스 이름을 out에 둔다(`Outer::Inner` — 클래스 본문이거나
    // `Outer::Inner::F` 의 정의. 아니면 비운다). 할당 실패면 거짓이다.
    bool ClassContextOf(usize use, String& out) noexcept;

    bool AppendScope(StringView name, String& out) noexcept;

    // top을 가진 namespace 범위의 문장이 `Outer::Inner::F(…)`의 정의면 `Outer::Inner`를 더한다.
    bool AppendDefinitionClass(usize top, String& out) noexcept;

    // `…::F(`·`…::~F(`·`…::operator==(`·`…::operator Text(`의 여는 괄호 open에서 마지막 `::`다.
    usize DefinitionSeparator(usize open) const noexcept;

    // separator(`::`) 앞의 `Outer::Inner`(템플릿 인자는 뺀다)를 더한다.
    bool AppendClassPath(usize separator, String& out) noexcept;

    // 범위까지 적은 이름을 out에 둔다. inClass는 클래스 바로 안인지다. 함수 안의 이름이면 거짓이다.
    bool QualifiedNameOf(usize name, String& out, bool& inClass) noexcept;

    // name이 written(적은 그대로의 한정자 있는 이름)을 가리키는지다: 범위까지 적은 이름의 끝이
    // 같다.
    bool Names(usize name, StringView written) noexcept;

    // 구간의 이름이 가리키는 이 파일 안의 선언이다.
    CodeFormatLookup FindDeclaration(CodeFormatRange range, usize last, usize use,
                                     CodeFormatDeclaration& declaration) noexcept;

    // 구간의 이름을 적은 그대로 out에 붙인다(맨 앞 `::`는 뺀다).
    bool AppendName(CodeFormatRange range, String& out) noexcept;

    // 할당 실패를 기억한다(Run이 돌려준다). 성공이면 참이다.
    bool Keep(Result<void> result) noexcept;

    CodeTextLexer lexer_;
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

} // namespace rocks

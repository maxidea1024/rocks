#pragma once

#include "PlumeCodeToken.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <PlumeCompiler/PlumeCodeForm.h>
#include <PlumeCompiler/PlumeCodeTree.h>

// Plume 코드 재귀 하강 파서다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.9-OptimizeAndCode.ko.md PU4d3 문법·구현 세부). LexPlumeCode의 낱말을 tree에 마디로
// 짓는다. 처음 결함 하나를 tree.diagnostics에 남기고 멈춘다. 모듈 밖에 보이지 않는다.
//
// 사용 예:
//   PlumeCodeParser parser(tokens.View(), tree, allocator);
//   if (!parser.Run(PlumeCodeForm::Body)) { return ErrorCode::OutOfMemory; }
namespace rocks::plume_compiler_detail {

class PlumeCodeParser {
public:
    PlumeCodeParser(Span<const PlumeCodeToken> tokens, PlumeCodeTree& tree,
                    Allocator& allocator) noexcept;

    // form 꼴로 나무를 짓는다(Auto면 고른 꼴을 tree.form에 둔다). 할당 실패면 false(나무는
    // 쓰다 만 내용)다.
    bool Run(PlumeCodeForm form) noexcept;

private:
    const PlumeCodeToken& Peek(usize ahead = 0) const noexcept;
    const PlumeCodeToken& Take() noexcept;
    bool At(PlumeCodeTokenKind kind) const noexcept;
    bool AtOperator(PlumeCodeOperator operation) const noexcept;
    bool Stopped() const noexcept;

    // 결함(처음 하나만).
    void Fail(PlumeCompileMessageCode code, const PlumeCodeToken& token) noexcept;
    // 기대하지 않은 낱말이다(어휘 결함은 그 code, 대입·증감·쉼표·받지 않는 낱말은
    // CodeUnsupported, 그 밖은 CodeSyntax).
    void FailUnexpected(const PlumeCodeToken& token) noexcept;
    bool Expect(PlumeCodeTokenKind kind) noexcept;
    // 중첩 깊이(PlumeCodeMaxDepth를 넘으면 CodeTooDeep, false).
    bool Enter(const PlumeCodeToken& token) noexcept;
    void Leave() noexcept;

    // 마디. 자식은 pending_의 mark 뒤 번호들이다.
    uint32 Add(PlumeCodeNodeKind kind, PlumeCodeOperator operation, uint32 line, uint32 column,
               StringView text, uint32 literal = 0) noexcept;
    uint32 AddAt(PlumeCodeNodeKind kind, const PlumeCodeToken& token,
                 PlumeCodeOperator operation = PlumeCodeOperator::None) noexcept;
    // 마디 node의 연산 기호 자리를 token으로 둔다(node를 그대로 돌려준다).
    uint32 Mark(uint32 node, const PlumeCodeToken& token) noexcept;
    void Pend(uint32 node) noexcept;
    void Adopt(uint32 node, usize mark) noexcept;

    // 문장.
    uint32 Statement() noexcept;
    uint32 Block() noexcept;
    uint32 Declaration() noexcept;
    uint32 Update() noexcept;
    uint32 If() noexcept;
    uint32 For() noexcept;
    uint32 Target() noexcept;
    // 식 문장(대입이 아닌 식)·문장 첫 낱말 결함이다.
    void FailStatementStart(const PlumeCodeToken& start) noexcept;

    // 식.
    uint32 Expression() noexcept;
    // 이항 연산 사슬(명시 stack — 재귀하지 않는다).
    uint32 Binary() noexcept;
    uint32 Unary() noexcept;
    uint32 Postfix() noexcept;
    uint32 Primary() noexcept;
    // 여는 '('는 먹었다. 인자를 pending_에 쌓고 ')'를 먹는다.
    bool Arguments() noexcept;

    Span<const PlumeCodeToken> tokens_;
    PlumeCodeTree& tree_;
    Array<uint32> pending_;
    usize position_ = 0;
    uint32 depth_ = 0;
    bool failed_ = false;
    bool outOfMemory_ = false;
};

} // namespace rocks::plume_compiler_detail

#include "PlumeCodeParser.h"

#include <PlumeCompiler/PlumeCodeParse.h>

// Plume 코드 파서다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.9-OptimizeAndCode.ko.md
// PU4d3 문법). 우선순위·결합은 HLSL(C)과 같다: 삼항(오른쪽) < || < && < | < ^ < & < == != <
// < <= > >= < << >> < + - < * / % < 단항 < 후위.
namespace rocks::plume_compiler_detail {

namespace {

constexpr uint32 ParserInt32MinBits = 0x80000000u;
// 이항 우선순위 단계 수다(명시 stack 크기 — 쌓인 연산자는 단계가 늘 오른다).
constexpr usize ParserPrecedenceLevels = 10;

// 이항 연산 우선순위다(0이면 이항 연산이 아니다).
uint32 ParserPrecedence(PlumeCodeOperator operation) noexcept {
    switch (operation) {
    case PlumeCodeOperator::LogicalOr:
        return 1;
    case PlumeCodeOperator::LogicalAnd:
        return 2;
    case PlumeCodeOperator::BitOr:
        return 3;
    case PlumeCodeOperator::BitXor:
        return 4;
    case PlumeCodeOperator::BitAnd:
        return 5;
    case PlumeCodeOperator::Equal:
    case PlumeCodeOperator::NotEqual:
        return 6;
    case PlumeCodeOperator::Less:
    case PlumeCodeOperator::LessEqual:
    case PlumeCodeOperator::Greater:
    case PlumeCodeOperator::GreaterEqual:
        return 7;
    case PlumeCodeOperator::ShiftLeft:
    case PlumeCodeOperator::ShiftRight:
        return 8;
    case PlumeCodeOperator::Add:
    case PlumeCodeOperator::Subtract:
        return 9;
    case PlumeCodeOperator::Multiply:
    case PlumeCodeOperator::Divide:
    case PlumeCodeOperator::Remainder:
        return 10;
    default:
        return 0;
    }
}

bool ParserIsAssignment(PlumeCodeOperator operation) noexcept {
    return operation >= PlumeCodeOperator::Assign &&
           operation <= PlumeCodeOperator::ShiftRightAssign;
}

bool ParserIsStep(PlumeCodeOperator operation) noexcept {
    return operation == PlumeCodeOperator::Increment || operation == PlumeCodeOperator::Decrement;
}

// 단항 연산자 낱말의 연산이다(아니면 None).
PlumeCodeOperator ParserUnaryOperation(PlumeCodeOperator operation) noexcept {
    switch (operation) {
    case PlumeCodeOperator::Subtract:
        return PlumeCodeOperator::Negate;
    case PlumeCodeOperator::Add:
        return PlumeCodeOperator::Plus;
    case PlumeCodeOperator::LogicalNot:
    case PlumeCodeOperator::BitNot:
        return operation;
    default:
        return PlumeCodeOperator::None;
    }
}

// 식을 시작할 수 있는 낱말인가(식 문장 판정 — 이름·타입은 따로 본다).
bool ParserStartsExpression(const PlumeCodeToken& token) noexcept {
    switch (token.kind) {
    case PlumeCodeTokenKind::Int:
    case PlumeCodeTokenKind::IntNegativeOnly:
    case PlumeCodeTokenKind::Float:
    case PlumeCodeTokenKind::TrueWord:
    case PlumeCodeTokenKind::FalseWord:
    case PlumeCodeTokenKind::LeftParen:
        return true;
    case PlumeCodeTokenKind::Operator:
        return ParserUnaryOperation(token.operation) != PlumeCodeOperator::None;
    default:
        return false;
    }
}

// 대상 뒤에서 식이 이어지는가(대입이 아닌 식 문장 판정).
bool ParserContinuesExpression(const PlumeCodeToken& token) noexcept {
    switch (token.kind) {
    case PlumeCodeTokenKind::LeftParen:
    case PlumeCodeTokenKind::LeftBracket:
    case PlumeCodeTokenKind::Dot:
    case PlumeCodeTokenKind::Question:
        return true;
    case PlumeCodeTokenKind::Operator:
        return ParserPrecedence(token.operation) != 0;
    default:
        return false;
    }
}

} // namespace

PlumeCodeParser::PlumeCodeParser(Span<const PlumeCodeToken> tokens, PlumeCodeTree& tree,
                                 Allocator& allocator) noexcept
    : tokens_(tokens), tree_(tree), pending_(allocator) {
}

bool PlumeCodeParser::Run(PlumeCodeForm form) noexcept {
    if (form == PlumeCodeForm::Auto) {
        // 낱말이 있고 ';'·'{'가 없으면 식 꼴이다.
        bool statements = false;
        for (const PlumeCodeToken& token : tokens_) {
            statements = statements || token.kind == PlumeCodeTokenKind::Semicolon ||
                         token.kind == PlumeCodeTokenKind::LeftBrace;
        }

        form = !At(PlumeCodeTokenKind::End) && !statements ? PlumeCodeForm::Expression
                                                           : PlumeCodeForm::Body;
    }

    tree_.form = form;
    uint32 root = PlumeCodeNoNode;
    const usize mark = pending_.Size();
    if (form == PlumeCodeForm::Expression) {
        const PlumeCodeToken& first = Peek();
        Pend(Expression());
        if (!Stopped() && !At(PlumeCodeTokenKind::End)) {
            FailUnexpected(Peek());
        }

        root = Add(PlumeCodeNodeKind::Expression, PlumeCodeOperator::None, first.line, first.column,
                   StringView());
    } else {
        while (!Stopped() && !At(PlumeCodeTokenKind::End)) {
            Pend(Statement());
        }

        root = Add(PlumeCodeNodeKind::Body, PlumeCodeOperator::None, 1, 1, StringView());
    }

    Adopt(root, mark);
    tree_.root = failed_ || outOfMemory_ ? PlumeCodeNoNode : root;
    return !outOfMemory_;
}

const PlumeCodeToken& PlumeCodeParser::Peek(usize ahead) const noexcept {
    const usize at = position_ + ahead;
    return tokens_[at < tokens_.Size() ? at : tokens_.Size() - 1];
}

const PlumeCodeToken& PlumeCodeParser::Take() noexcept {
    const PlumeCodeToken& token = Peek();
    if (position_ + 1 < tokens_.Size()) {
        ++position_;
    }

    return token;
}

bool PlumeCodeParser::At(PlumeCodeTokenKind kind) const noexcept {
    return Peek().kind == kind;
}

bool PlumeCodeParser::AtOperator(PlumeCodeOperator operation) const noexcept {
    return Peek().kind == PlumeCodeTokenKind::Operator && Peek().operation == operation;
}

bool PlumeCodeParser::Stopped() const noexcept {
    return failed_ || outOfMemory_;
}

void PlumeCodeParser::Fail(PlumeCompileMessageCode code, const PlumeCodeToken& token) noexcept {
    if (failed_) {
        return;
    }

    failed_ = true;
    PlumeCodeDiagnostic diagnostic;
    diagnostic.code = code;
    diagnostic.subject = token.text;
    diagnostic.line = token.line;
    diagnostic.column = token.column;
    if (!tree_.diagnostics.TryPushBack(diagnostic)) {
        outOfMemory_ = true;
    }
}

void PlumeCodeParser::FailUnexpected(const PlumeCodeToken& token) noexcept {
    if (token.kind == PlumeCodeTokenKind::Error) {
        Fail(token.code, token);
        return;
    }

    // 받지 않는 낱말, 식 안 대입·증감, 쉼표 연산자(식·문장 자리의 ',')는 HLSL에는 있는 꼴이다.
    const bool unsupported =
        token.kind == PlumeCodeTokenKind::UnsupportedWord ||
        token.kind == PlumeCodeTokenKind::Comma ||
        (token.kind == PlumeCodeTokenKind::Operator &&
         (ParserIsAssignment(token.operation) || ParserIsStep(token.operation)));
    Fail(unsupported ? PlumeCompileMessageCode::CodeUnsupported
                     : PlumeCompileMessageCode::CodeSyntax,
         token);
}

bool PlumeCodeParser::Expect(PlumeCodeTokenKind kind) noexcept {
    if (Stopped()) {
        return false;
    }

    if (!At(kind)) {
        FailUnexpected(Peek());
        return false;
    }

    Take();
    return true;
}

bool PlumeCodeParser::Enter(const PlumeCodeToken& token) noexcept {
    if (depth_ >= PlumeCodeMaxDepth) {
        Fail(PlumeCompileMessageCode::CodeTooDeep, token);
        return false;
    }

    ++depth_;
    return true;
}

void PlumeCodeParser::Leave() noexcept {
    --depth_;
}

uint32 PlumeCodeParser::Add(PlumeCodeNodeKind kind, PlumeCodeOperator operation, uint32 line,
                            uint32 column, StringView text, uint32 literal) noexcept {
    if (Stopped()) {
        return PlumeCodeNoNode;
    }

    PlumeCodeNode node;
    node.kind = kind;
    node.operation = operation;
    node.line = line;
    node.column = column;
    node.text = text;
    node.literal = literal;
    if (!tree_.nodes.TryPushBack(node)) {
        outOfMemory_ = true;
        return PlumeCodeNoNode;
    }

    return static_cast<uint32>(tree_.nodes.Size() - 1);
}

uint32 PlumeCodeParser::AddAt(PlumeCodeNodeKind kind, const PlumeCodeToken& token,
                              PlumeCodeOperator operation) noexcept {
    return Add(kind, operation, token.line, token.column, token.text);
}

uint32 PlumeCodeParser::Mark(uint32 node, const PlumeCodeToken& token) noexcept {
    if (node != PlumeCodeNoNode) {
        tree_.nodes[node].symbolLine = token.line;
        tree_.nodes[node].symbolColumn = token.column;
    }

    return node;
}

void PlumeCodeParser::Pend(uint32 node) noexcept {
    if (node == PlumeCodeNoNode || Stopped()) {
        return;
    }

    if (!pending_.TryPushBack(node)) {
        outOfMemory_ = true;
    }
}

void PlumeCodeParser::Adopt(uint32 node, usize mark) noexcept {
    if (node != PlumeCodeNoNode && !Stopped()) {
        PlumeCodeNode& parent = tree_.nodes[node];
        parent.firstChild = static_cast<uint32>(tree_.children.Size());
        parent.childCount = static_cast<uint32>(pending_.Size() - mark);
        if (!tree_.children.TryAppend(pending_.View().Slice(mark, pending_.Size() - mark))) {
            outOfMemory_ = true;
        }
    }

    // 줄이기는 할당하지 않는다.
    (void)pending_.TryResize(mark);
}

uint32 PlumeCodeParser::Statement() noexcept {
    if (Stopped()) {
        return PlumeCodeNoNode;
    }

    const PlumeCodeToken& token = Peek();
    switch (token.kind) {
    case PlumeCodeTokenKind::Semicolon:
        Take();
        return AddAt(PlumeCodeNodeKind::Empty, token);
    case PlumeCodeTokenKind::LeftBrace:
        return Block();
    case PlumeCodeTokenKind::ConstWord:
    case PlumeCodeTokenKind::TypeWord: {
        if (token.kind == PlumeCodeTokenKind::TypeWord &&
            Peek(1).kind == PlumeCodeTokenKind::LeftParen) {
            // 생성자 식 하나(float3(1, 2, 3);)다.
            Fail(PlumeCompileMessageCode::CodeExpressionStatement, token);
            return PlumeCodeNoNode;
        }

        const uint32 node = Declaration();
        return Expect(PlumeCodeTokenKind::Semicolon) ? node : PlumeCodeNoNode;
    }
    case PlumeCodeTokenKind::IfWord:
        return If();
    case PlumeCodeTokenKind::ForWord:
        return For();
    case PlumeCodeTokenKind::Name:
    case PlumeCodeTokenKind::Operator: {
        const uint32 node = Update();
        return Expect(PlumeCodeTokenKind::Semicolon) ? node : PlumeCodeNoNode;
    }
    default:
        FailStatementStart(token);
        return PlumeCodeNoNode;
    }
}

void PlumeCodeParser::FailStatementStart(const PlumeCodeToken& start) noexcept {
    // 대입이 아닌 식 하나는 포트 호출(PU7) 전에는 뜻이 없다.
    if (ParserStartsExpression(start)) {
        Fail(PlumeCompileMessageCode::CodeExpressionStatement, start);
        return;
    }

    FailUnexpected(start);
}

uint32 PlumeCodeParser::Block() noexcept {
    const PlumeCodeToken& open = Take();
    if (!Enter(open)) {
        return PlumeCodeNoNode;
    }

    const usize mark = pending_.Size();
    while (!Stopped() && !At(PlumeCodeTokenKind::RightBrace)) {
        if (At(PlumeCodeTokenKind::End)) {
            FailUnexpected(Peek());
            break;
        }

        Pend(Statement());
    }

    Expect(PlumeCodeTokenKind::RightBrace);
    Leave();
    const uint32 node = AddAt(PlumeCodeNodeKind::Block, open);
    Adopt(node, mark);
    return Stopped() ? PlumeCodeNoNode : node;
}

uint32 PlumeCodeParser::Declaration() noexcept {
    const PlumeCodeToken& start = Peek();
    PlumeCodeNodeKind kind = PlumeCodeNodeKind::Declaration;
    if (At(PlumeCodeTokenKind::ConstWord)) {
        Take();
        kind = PlumeCodeNodeKind::ConstDeclaration;
    }

    const PlumeCodeToken& type = Peek();
    if (!At(PlumeCodeTokenKind::TypeWord)) {
        FailUnexpected(type);
        return PlumeCodeNoNode;
    }

    Take();
    const usize mark = pending_.Size();
    while (!Stopped()) {
        if (!At(PlumeCodeTokenKind::Name)) {
            FailUnexpected(Peek());
            break;
        }

        const PlumeCodeToken& name = Take();
        if (At(PlumeCodeTokenKind::LeftBracket) || At(PlumeCodeTokenKind::LeftParen)) {
            // 배열 선언·함수 정의다.
            Fail(PlumeCompileMessageCode::CodeUnsupported, Peek());
            break;
        }

        const usize declaratorMark = pending_.Size();
        if (AtOperator(PlumeCodeOperator::Assign)) {
            Take();
            Pend(Expression());
        }

        const uint32 declarator = AddAt(PlumeCodeNodeKind::Declarator, name);
        Adopt(declarator, declaratorMark);
        Pend(declarator);
        if (!At(PlumeCodeTokenKind::Comma)) {
            break;
        }

        Take();
    }

    const uint32 node = Add(kind, PlumeCodeOperator::None, start.line, start.column, type.text);
    Adopt(node, mark);
    return Stopped() ? PlumeCodeNoNode : node;
}

uint32 PlumeCodeParser::Update() noexcept {
    const PlumeCodeToken& start = Peek();
    const usize mark = pending_.Size();
    if (start.kind == PlumeCodeTokenKind::Operator && ParserIsStep(start.operation)) {
        Take();
        Pend(Target());
        const uint32 node = Mark(AddAt(PlumeCodeNodeKind::Step, start, start.operation), start);
        Adopt(node, mark);
        return Stopped() ? PlumeCodeNoNode : node;
    }

    if (start.kind != PlumeCodeTokenKind::Name) {
        FailStatementStart(start);
        return PlumeCodeNoNode;
    }

    Pend(Target());
    if (Stopped()) {
        Adopt(PlumeCodeNoNode, mark);
        return PlumeCodeNoNode;
    }

    const PlumeCodeToken& operation = Peek();
    if (operation.kind == PlumeCodeTokenKind::Operator && ParserIsAssignment(operation.operation)) {
        Take();
        Pend(Expression());
        const uint32 node = Mark(Add(PlumeCodeNodeKind::Assign, operation.operation, start.line,
                                     start.column, operation.text),
                                 operation);
        Adopt(node, mark);
        return Stopped() ? PlumeCodeNoNode : node;
    }

    if (operation.kind == PlumeCodeTokenKind::Operator && ParserIsStep(operation.operation)) {
        Take();
        if (ParserContinuesExpression(Peek())) {
            // 식 안 뒤 증감(a++ + 1;)이다(PUD74).
            Adopt(PlumeCodeNoNode, mark);
            Fail(PlumeCompileMessageCode::CodeUnsupported, operation);
            return PlumeCodeNoNode;
        }

        const uint32 node = Mark(Add(PlumeCodeNodeKind::Step, operation.operation, start.line,
                                     start.column, operation.text),
                                 operation);
        Adopt(node, mark);
        return Stopped() ? PlumeCodeNoNode : node;
    }

    const bool bareName = tree_.nodes[pending_[mark]].kind == PlumeCodeNodeKind::Name;
    Adopt(PlumeCodeNoNode, mark);
    if (operation.kind == PlumeCodeTokenKind::LeftParen && !bareName) {
        // 이름이 아닌 것의 호출(메서드 꼴 a.b(1);)이다.
        Fail(PlumeCompileMessageCode::CodeUnsupported, operation);
    } else if (ParserContinuesExpression(operation)) {
        // 대입이 아닌 식 문장(f(x); a + b;)이다.
        Fail(PlumeCompileMessageCode::CodeExpressionStatement, start);
    } else {
        FailUnexpected(operation);
    }

    return PlumeCodeNoNode;
}

uint32 PlumeCodeParser::If() noexcept {
    const PlumeCodeToken& keyword = Take();
    if (!Enter(keyword)) {
        return PlumeCodeNoNode;
    }

    const usize mark = pending_.Size();
    if (Expect(PlumeCodeTokenKind::LeftParen)) {
        Pend(Expression());
        if (Expect(PlumeCodeTokenKind::RightParen)) {
            Pend(Statement());
            if (!Stopped() && At(PlumeCodeTokenKind::ElseWord)) {
                Take();
                Pend(Statement());
            }
        }
    }

    Leave();
    const uint32 node = AddAt(PlumeCodeNodeKind::If, keyword);
    Adopt(node, mark);
    return Stopped() ? PlumeCodeNoNode : node;
}

uint32 PlumeCodeParser::For() noexcept {
    const PlumeCodeToken& keyword = Take();
    if (!Enter(keyword)) {
        return PlumeCodeNoNode;
    }

    const usize mark = pending_.Size();
    if (Expect(PlumeCodeTokenKind::LeftParen)) {
        // 초기.
        if (At(PlumeCodeTokenKind::Semicolon)) {
            Pend(AddAt(PlumeCodeNodeKind::Empty, Peek()));
        } else if (At(PlumeCodeTokenKind::ConstWord) || At(PlumeCodeTokenKind::TypeWord)) {
            Pend(Declaration());
        } else {
            Pend(Update());
        }

        // 조건.
        if (Expect(PlumeCodeTokenKind::Semicolon)) {
            if (At(PlumeCodeTokenKind::Semicolon)) {
                Pend(AddAt(PlumeCodeNodeKind::Empty, Peek()));
            } else {
                Pend(Expression());
            }
        }

        // 갱신.
        if (Expect(PlumeCodeTokenKind::Semicolon)) {
            if (At(PlumeCodeTokenKind::RightParen)) {
                Pend(AddAt(PlumeCodeNodeKind::Empty, Peek()));
            } else {
                Pend(Update());
            }
        }

        if (Expect(PlumeCodeTokenKind::RightParen)) {
            Pend(Statement());
        }
    }

    Leave();
    const uint32 node = AddAt(PlumeCodeNodeKind::For, keyword);
    Adopt(node, mark);
    return Stopped() ? PlumeCodeNoNode : node;
}

uint32 PlumeCodeParser::Target() noexcept {
    const PlumeCodeToken& start = Peek();
    if (!At(PlumeCodeTokenKind::Name)) {
        FailUnexpected(start);
        return PlumeCodeNoNode;
    }

    Take();
    uint32 node = AddAt(PlumeCodeNodeKind::Name, start);
    while (!Stopped()) {
        if (At(PlumeCodeTokenKind::Dot)) {
            Take();
            if (!At(PlumeCodeTokenKind::Name)) {
                FailUnexpected(Peek());
                return PlumeCodeNoNode;
            }

            const PlumeCodeToken& member = Take();
            const usize mark = pending_.Size();
            Pend(node);
            node = Mark(Add(PlumeCodeNodeKind::Member, PlumeCodeOperator::None, start.line,
                            start.column, member.text),
                        member);
            Adopt(node, mark);
            continue;
        }

        if (!At(PlumeCodeTokenKind::LeftBracket)) {
            break;
        }

        const PlumeCodeToken& open = Take();
        if (!Enter(open)) {
            return PlumeCodeNoNode;
        }

        const usize mark = pending_.Size();
        Pend(node);
        Pend(Expression());
        Expect(PlumeCodeTokenKind::RightBracket);
        Leave();
        node = Mark(Add(PlumeCodeNodeKind::Index, PlumeCodeOperator::None, start.line, start.column,
                        open.text),
                    open);
        Adopt(node, mark);
    }

    return Stopped() ? PlumeCodeNoNode : node;
}

uint32 PlumeCodeParser::Expression() noexcept {
    if (Stopped()) {
        return PlumeCodeNoNode;
    }

    const PlumeCodeToken& start = Peek();
    const uint32 condition = Binary();
    if (Stopped() || !At(PlumeCodeTokenKind::Question)) {
        return Stopped() ? PlumeCodeNoNode : condition;
    }

    const PlumeCodeToken& question = Take();
    if (!Enter(question)) {
        return PlumeCodeNoNode;
    }

    const usize mark = pending_.Size();
    Pend(condition);
    Pend(Expression());
    if (Expect(PlumeCodeTokenKind::Colon)) {
        Pend(Expression());
    }

    Leave();
    const uint32 node = Mark(Add(PlumeCodeNodeKind::Conditional, PlumeCodeOperator::None,
                                 start.line, start.column, question.text),
                             question);
    Adopt(node, mark);
    return Stopped() ? PlumeCodeNoNode : node;
}

uint32 PlumeCodeParser::Binary() noexcept {
    // 연산자 우선순위 명시 stack이다(재귀하지 않는다 — 깊이 하나의 frame 수가 이항 연산 수와
    // 무관하다). 쌓인 연산자는 단계가 늘 오르므로 단계 수만큼이면 된다.
    uint32 operands[ParserPrecedenceLevels + 1];
    const PlumeCodeToken* operators[ParserPrecedenceLevels];
    uint32 precedences[ParserPrecedenceLevels];
    usize operandCount = 0;
    usize operatorCount = 0;
    operands[operandCount++] = Unary();
    const auto reduce = [&]() noexcept {
        const uint32 right = operands[--operandCount];
        const uint32 left = operands[--operandCount];
        const PlumeCodeToken& operation = *operators[--operatorCount];
        if (Stopped()) {
            operands[operandCount++] = PlumeCodeNoNode;
            return;
        }

        // 이항 마디 자리는 왼쪽 피연산자 첫 낱말이다.
        const PlumeCodeNode& first = tree_.nodes[left];
        const usize mark = pending_.Size();
        Pend(left);
        Pend(right);
        const uint32 node = Mark(Add(PlumeCodeNodeKind::Binary, operation.operation, first.line,
                                     first.column, operation.text),
                                 operation);
        Adopt(node, mark);
        operands[operandCount++] = node;
    };

    while (!Stopped() && At(PlumeCodeTokenKind::Operator)) {
        const uint32 precedence = ParserPrecedence(Peek().operation);
        if (precedence == 0) {
            break;
        }

        // 같은 단계는 왼쪽 결합이다.
        while (operatorCount > 0 && precedences[operatorCount - 1] >= precedence) {
            reduce();
        }

        operators[operatorCount] = &Take();
        precedences[operatorCount] = precedence;
        ++operatorCount;
        operands[operandCount++] = Unary();
    }

    while (operatorCount > 0) {
        reduce();
    }

    return Stopped() ? PlumeCodeNoNode : operands[0];
}

uint32 PlumeCodeParser::Unary() noexcept {
    if (Stopped()) {
        return PlumeCodeNoNode;
    }

    const PlumeCodeToken& token = Peek();
    if (token.kind == PlumeCodeTokenKind::Operator) {
        if (ParserIsStep(token.operation)) {
            // 식 안 증감은 부수 효과라 받지 않는다(PUD74).
            Fail(PlumeCompileMessageCode::CodeUnsupported, token);
            return PlumeCodeNoNode;
        }

        const PlumeCodeOperator operation = ParserUnaryOperation(token.operation);
        if (operation != PlumeCodeOperator::None) {
            Take();
            if (!Enter(token)) {
                return PlumeCodeNoNode;
            }

            if (operation == PlumeCodeOperator::Negate && At(PlumeCodeTokenKind::IntNegativeOnly)) {
                // HLSL이 받는 -2147483648(INT32_MIN)이다. text는 '-'부터 수 끝까지다.
                const PlumeCodeToken& number = Take();
                const char* begin = token.text.Data();
                const char* end = number.text.Data() + number.text.ByteCount();
                Leave();
                return Add(PlumeCodeNodeKind::IntLiteral, PlumeCodeOperator::None, token.line,
                           token.column, StringView(begin, static_cast<usize>(end - begin)),
                           ParserInt32MinBits);
            }

            const usize mark = pending_.Size();
            Pend(Unary());
            Leave();
            const uint32 node = AddAt(PlumeCodeNodeKind::Unary, token, operation);
            Adopt(node, mark);
            return Stopped() ? PlumeCodeNoNode : node;
        }
    }

    if (token.kind == PlumeCodeTokenKind::LeftParen &&
        Peek(1).kind == PlumeCodeTokenKind::TypeWord &&
        Peek(2).kind == PlumeCodeTokenKind::RightParen) {
        Take();
        const PlumeCodeToken& type = Take();
        Take();
        if (!Enter(token)) {
            return PlumeCodeNoNode;
        }

        const usize mark = pending_.Size();
        Pend(Unary());
        Leave();
        const uint32 node = Add(PlumeCodeNodeKind::Cast, PlumeCodeOperator::None, token.line,
                                token.column, type.text);
        Adopt(node, mark);
        return Stopped() ? PlumeCodeNoNode : node;
    }

    return Postfix();
}

uint32 PlumeCodeParser::Postfix() noexcept {
    const PlumeCodeToken& start = Peek();
    uint32 node = Primary();
    while (!Stopped()) {
        const PlumeCodeToken& token = Peek();
        if (token.kind == PlumeCodeTokenKind::Dot) {
            Take();
            if (!At(PlumeCodeTokenKind::Name)) {
                FailUnexpected(Peek());
                return PlumeCodeNoNode;
            }

            const PlumeCodeToken& member = Take();
            const usize mark = pending_.Size();
            Pend(node);
            node = Mark(Add(PlumeCodeNodeKind::Member, PlumeCodeOperator::None, start.line,
                            start.column, member.text),
                        member);
            Adopt(node, mark);
            continue;
        }

        if (token.kind == PlumeCodeTokenKind::LeftBracket) {
            Take();
            if (!Enter(token)) {
                return PlumeCodeNoNode;
            }

            const usize mark = pending_.Size();
            Pend(node);
            Pend(Expression());
            Expect(PlumeCodeTokenKind::RightBracket);
            Leave();
            node = Mark(Add(PlumeCodeNodeKind::Index, PlumeCodeOperator::None, start.line,
                            start.column, token.text),
                        token);
            Adopt(node, mark);
            continue;
        }

        // 이름이 아닌 것의 호출(메서드 꼴)과 식 안 뒤 증감은 받지 않는다.
        if (token.kind == PlumeCodeTokenKind::LeftParen ||
            (token.kind == PlumeCodeTokenKind::Operator && ParserIsStep(token.operation))) {
            Fail(PlumeCompileMessageCode::CodeUnsupported, token);
            return PlumeCodeNoNode;
        }

        break;
    }

    return Stopped() ? PlumeCodeNoNode : node;
}

uint32 PlumeCodeParser::Primary() noexcept {
    const PlumeCodeToken& token = Peek();
    switch (token.kind) {
    case PlumeCodeTokenKind::Int:
        Take();
        return Add(PlumeCodeNodeKind::IntLiteral, PlumeCodeOperator::None, token.line, token.column,
                   token.text, token.literal);
    case PlumeCodeTokenKind::Float:
        Take();
        return Add(PlumeCodeNodeKind::FloatLiteral, PlumeCodeOperator::None, token.line,
                   token.column, token.text, token.literal);
    case PlumeCodeTokenKind::TrueWord:
    case PlumeCodeTokenKind::FalseWord:
        Take();
        return Add(PlumeCodeNodeKind::BoolLiteral, PlumeCodeOperator::None, token.line,
                   token.column, token.text, token.kind == PlumeCodeTokenKind::TrueWord ? 1u : 0u);
    case PlumeCodeTokenKind::Name:
    case PlumeCodeTokenKind::TypeWord: {
        Take();
        const bool type = token.kind == PlumeCodeTokenKind::TypeWord;
        if (!At(PlumeCodeTokenKind::LeftParen)) {
            if (type) {
                // 타입 낱말은 생성자 꼴(float3(...))로만 식이 된다.
                Fail(PlumeCompileMessageCode::CodeSyntax, token);
                return PlumeCodeNoNode;
            }

            return AddAt(PlumeCodeNodeKind::Name, token);
        }

        const PlumeCodeToken& open = Take();
        if (!Enter(open)) {
            return PlumeCodeNoNode;
        }

        const usize mark = pending_.Size();
        Arguments();
        Leave();
        const uint32 node =
            AddAt(type ? PlumeCodeNodeKind::Construct : PlumeCodeNodeKind::Call, token);
        Adopt(node, mark);
        return Stopped() ? PlumeCodeNoNode : node;
    }
    case PlumeCodeTokenKind::LeftParen: {
        Take();
        if (!Enter(token)) {
            return PlumeCodeNoNode;
        }

        const uint32 inner = Expression();
        Expect(PlumeCodeTokenKind::RightParen);
        Leave();
        return Stopped() ? PlumeCodeNoNode : inner;
    }
    case PlumeCodeTokenKind::IntNegativeOnly:
        // '-' 없는 2147483648은 int32를 넘는다.
        Fail(PlumeCompileMessageCode::CodeSyntax, token);
        return PlumeCodeNoNode;
    default:
        FailUnexpected(token);
        return PlumeCodeNoNode;
    }
}

bool PlumeCodeParser::Arguments() noexcept {
    if (At(PlumeCodeTokenKind::RightParen)) {
        Take();
        return true;
    }

    while (!Stopped()) {
        Pend(Expression());
        if (!At(PlumeCodeTokenKind::Comma)) {
            return Expect(PlumeCodeTokenKind::RightParen);
        }

        Take();
    }

    return false;
}

} // namespace rocks::plume_compiler_detail

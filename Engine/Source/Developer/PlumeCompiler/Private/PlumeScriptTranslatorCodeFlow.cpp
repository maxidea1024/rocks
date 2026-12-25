#include "PlumeScriptTranslator.h"

#include "PlumeVmIntRules.h"

#include <Base/NumericLimits.h>
#include <Core/Text/StringBuilder.h>
#include <PlumeCompiler/PlumeCodeParse.h>

// Plume 코드 분기·루프 낮추기다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.9-OptimizeAndCode.ko.md PU4d4d): if 두 쪽 낮추기와 select 합치기(지역·핀 값, 코드 맵
// 쓰기, seed 호출 번호), for 상수 펼침(머리 꼴, 중첩을 곱한 반복 수 상한, 읽기 전용 루프 변수,
// 펼치지 않는 몸 한 번 검사).
namespace rocks::plume_compiler_detail {

namespace {

constexpr StringView CodeFlowForWord = "for";
constexpr StringView CodeFlowUnbounded = "unbounded";
constexpr uint32 CodeFlowConditionChild = 0;
constexpr uint32 CodeFlowThenChild = 1;
constexpr uint32 CodeFlowElseChild = 2;
constexpr uint32 CodeFlowInitChild = 0;
constexpr uint32 CodeFlowTestChild = 1;
constexpr uint32 CodeFlowUpdateChild = 2;
constexpr uint32 CodeFlowBodyChild = 3;
// 선언의 첫 선언자, 선언자의 초기 식, 비교의 왼쪽·오른쪽, 갱신의 대상·양 자식 번호다.
constexpr uint32 CodeFlowDeclaratorChild = 0;
constexpr uint32 CodeFlowInitializerChild = 0;
constexpr uint32 CodeFlowLeftChild = 0;
constexpr uint32 CodeFlowRightChild = 1;
constexpr uint32 CodeFlowTargetChild = 0;
constexpr uint32 CodeFlowAmountChild = 1;

bool CodeFlowIsDeclaration(PlumeCodeNodeKind kind) noexcept {
    return kind == PlumeCodeNodeKind::Declaration || kind == PlumeCodeNodeKind::ConstDeclaration;
}

bool CodeFlowIsComparison(PlumeCodeOperator operation) noexcept {
    return operation == PlumeCodeOperator::Less || operation == PlumeCodeOperator::LessEqual ||
           operation == PlumeCodeOperator::Greater ||
           operation == PlumeCodeOperator::GreaterEqual || operation == PlumeCodeOperator::NotEqual;
}

// VM 정수 비교다(부호 있는 32비트).
bool CodeFlowCompare(PlumeCodeOperator compare, int32 left, int32 right) noexcept {
    switch (compare) {
    case PlumeCodeOperator::Less:
        return left < right;
    case PlumeCodeOperator::LessEqual:
        return left <= right;
    case PlumeCodeOperator::Greater:
        return left > right;
    case PlumeCodeOperator::GreaterEqual:
        return left >= right;
    default:
        return left != right;
    }
}

// 감김 없이 끝나는 루프의 반복 수다(감김 없이는 끝나지 않으면 -1 — 상한 메시지의 subject용).
int64 CodeFlowExactIterations(int32 start, PlumeCodeOperator compare, int32 bound,
                              int32 step) noexcept {
    const int64 distance = static_cast<int64>(bound) - static_cast<int64>(start);
    const int64 stride = step;
    int64 count = -1;
    if (compare == PlumeCodeOperator::Less && stride > 0) {
        count = (distance + stride - 1) / stride;
    } else if (compare == PlumeCodeOperator::LessEqual && stride > 0) {
        count = distance / stride + 1;
    } else if (compare == PlumeCodeOperator::Greater && stride < 0) {
        count = (-distance - stride - 1) / -stride;
    } else if (compare == PlumeCodeOperator::GreaterEqual && stride < 0) {
        count = -distance / -stride + 1;
    } else if (compare == PlumeCodeOperator::NotEqual && stride != 0 && distance % stride == 0 &&
               distance / stride > 0) {
        count = distance / stride;
    }

    // 마지막 걸음 뒤 값이 int32 밖이면 VM은 감겨 계속 돈다.
    const int64 last = static_cast<int64>(start) + count * stride;
    if (count < 0 || last < NumericLimits<int32>::Min() || last > NumericLimits<int32>::Max()) {
        return -1;
    }

    return count;
}

} // namespace

void PlumeScriptTranslator::CodeIf(FrontCodeContext& context, uint32 statement) noexcept {
    const PlumeCodeNode& node = CodeNode(context, statement);
    const uint32 conditionIndex = CodeChild(context, statement, CodeFlowConditionChild);
    const FrontCodeValue condition = CodeEvaluate(context, conditionIndex);
    FrontCodeValue mask;
    if (!condition.IsError()) {
        // HLSL if 조건은 스칼라다(bool로는 0이 아니면 참 — PUD76). 자리는 조건 뿌리(이항이면
        // 연산자 — 삼항 결함과 같다)다.
        if (!condition.type.IsScalar()) {
            CodeReport(context, PlumeCompileMessageCode::CodeTypeMismatch,
                       CodeNode(context, conditionIndex));
        } else {
            mask = CodeFit(condition, FrontCodeType{PlumeIrType::Bool, 1, 1}, PlumeIrType::Bool);
        }
    }

    FrontCodeSnapshot before(allocator_);
    FrontCodeSnapshot whenTrue(allocator_);
    if (!CodeSave(context, before)) {
        outOfMemory_ = true;
        return;
    }

    CodeBranch(context, CodeChild(context, statement, CodeFlowThenChild));
    if (!CodeSave(context, whenTrue)) {
        outOfMemory_ = true;
        return;
    }

    CodeRestore(context, before, false);
    if (node.childCount > CodeFlowElseChild) {
        CodeBranch(context, CodeChild(context, statement, CodeFlowElseChild));
    }

    // 조건·몸 결함이면 두 쪽은 메시지만 남기고 되돌린다(노드 출력은 오류 값이다).
    if (mask.IsError() || context.failed || outOfMemory_) {
        CodeRestore(context, before, true);
        return;
    }

    CodeMergeBranches(context, node, CodeComponent(mask, 0), before, whenTrue);
}

void PlumeScriptTranslator::CodeBranch(FrontCodeContext& context, uint32 statement) noexcept {
    const usize mark = codeVariables_.Size();
    ++context.scope;
    CodeStatement(context, statement);
    --context.scope;
    static_cast<void>(codeVariables_.TryResize(mark));
}

bool PlumeScriptTranslator::CodeSave(const FrontCodeContext& context,
                                     FrontCodeSnapshot& out) noexcept {
    out.values.Clear();
    if (!out.values.TryReserve(codeVariables_.Size())) {
        return false;
    }

    for (const FrontCodeVariable& variable : codeVariables_) {
        static_cast<void>(out.values.TryPushBack(variable.value));
    }

    out.mapHead = context.mapHead;
    out.mapWritten = context.mapWritten;
    out.mapWrites = codeMapWrites_.Size();
    out.counter = seedCounter_;
    return true;
}

void PlumeScriptTranslator::CodeRestore(FrontCodeContext& context, const FrontCodeSnapshot& state,
                                        bool dropWrites) noexcept {
    // 이름은 몸 블록 끝에서 이미 담은 수로 줄었다(늘리지 않는다).
    static_cast<void>(codeVariables_.TryResize(state.values.Size()));
    for (usize index = 0; index < codeVariables_.Size(); ++index) {
        codeVariables_[index].value = state.values[index];
    }

    context.mapHead = state.mapHead;
    context.mapWritten = state.mapWritten;
    seedCounter_ = state.counter;
    if (dropWrites) {
        static_cast<void>(codeMapWrites_.TryResize(state.mapWrites));
    }
}

void PlumeScriptTranslator::CodeMergeBranches(FrontCodeContext& context, const PlumeCodeNode& at,
                                              PlumeIrValue mask, const FrontCodeSnapshot& before,
                                              const FrontCodeSnapshot& whenTrue) noexcept {
    // 지역·핀 값: 두 쪽 값이 다르면 성분마다 고른다.
    for (usize index = 0; index < before.values.Size(); ++index) {
        const FrontCodeValue first = whenTrue.values[index];
        const FrontCodeValue second = codeVariables_[index].value;
        if (first.first == second.first || first.IsError() || second.IsError()) {
            continue;
        }

        PlumeIrValue components[FrontCodeMaxComponents];
        for (uint32 component = 0; component < first.type.Count(); ++component) {
            const PlumeIrValue operands[] = {mask, CodeComponent(first, component),
                                             CodeComponent(second, component)};
            components[component] = builder_.Compute(PlumeVmOp::Select, operands);
        }

        codeVariables_[index].value =
            CodeMake(first.type, Span<const PlumeIrValue>(components, first.type.Count()));
    }

    // seed 호출 번호: 두 쪽 셈이 다르면 입자마다 지난 쪽 번호다(UE와 같다).
    const FrontSeedCounter trueCounter = whenTrue.counter;
    const FrontSeedCounter falseCounter = seedCounter_;
    const bool sameCounter = (!trueCounter.dynamic && !falseCounter.dynamic &&
                              trueCounter.constant == falseCounter.constant) ||
                             (trueCounter.dynamic && falseCounter.dynamic &&
                              trueCounter.value.index == falseCounter.value.index);
    if (!sameCounter) {
        const PlumeIrValue operands[] = {mask, SeedCounterValue(trueCounter),
                                         SeedCounterValue(falseCounter)};
        seedCounter_.dynamic = true;
        seedCounter_.value = builder_.Compute(PlumeVmOp::Select, operands);
    }

    // 맵 쓰기: 어느 쪽이든 쓴 이름은 두 쪽 끝 사슬에서 읽은 값(쓰지 않은 쪽은 앞선 값 — 읽기
    // 규칙, 갱신 단계의 쓰지 않은 속성은 0)을 골라 if 앞 사슬에 차례로 쓴다.
    const uint32 trueHead = whenTrue.mapHead;
    const uint32 falseHead = context.mapHead;
    if (trueHead == before.mapHead && falseHead == before.mapHead) {
        return;
    }

    Array<FrontCodeMapName> merged(allocator_);
    uint32 head = before.mapHead;
    for (usize index = before.mapWrites; index < codeMapWrites_.Size(); ++index) {
        const FrontCodeMapName written = codeMapWrites_[index];
        bool seen = false;
        for (const FrontCodeMapName& name : merged) {
            seen = seen || name.name == written.name;
        }

        if (seen) {
            continue;
        }

        if (!merged.TryPushBack(written)) {
            outOfMemory_ = true;
            return;
        }

        const usize firstMessage = messages_.Size();
        codeMergeRead_ = true;
        context.mapHead = trueHead;
        const uint32 trueValue = CodeMapReadValue(context, written);
        context.mapHead = falseHead;
        const uint32 falseValue = CodeMapReadValue(context, written);
        codeMergeRead_ = false;
        CodeMapPlaceMessages(context, firstMessage, at.line, at.column);
        if (values_[trueValue].IsError() || values_[falseValue].IsError() || outOfMemory_) {
            context.failed = true;
            return;
        }

        // 성분 Span은 값을 만들면 옮겨질 수 있어 먼저 고른다.
        const Span<const PlumeIrValue> first = Components(trueValue);
        PlumeIrValue firstComponents[FrontCodeMaxComponents];
        const usize count = first.Size();
        if (count > FrontCodeMaxComponents || Components(falseValue).Size() != count) {
            CodeReport(context, PlumeCompileMessageCode::InternalError, at);
            return;
        }

        for (usize component = 0; component < count; ++component) {
            firstComponents[component] = first[component];
        }

        PlumeIrValue components[FrontCodeMaxComponents];
        for (usize component = 0; component < count; ++component) {
            const PlumeIrValue operands[] = {mask, firstComponents[component],
                                             Components(falseValue)[component]};
            components[component] = builder_.Compute(PlumeVmOp::Select, operands);
        }

        const uint32 value = MakeValue(written.type, Span<const PlumeIrValue>(components, count));
        const usize writeMessage = messages_.Size();
        const uint32 next = WriteParameter(context.graphNode, head, written.name, written.original,
                                           value, context.node, Name(), false);
        CodeMapPlaceMessages(context, writeMessage, at.line, at.column);
        if (next == head) {
            context.failed = true;
            return;
        }

        head = next;
    }

    context.mapHead = head;
    context.mapWritten = context.mapWritten || whenTrue.mapWritten;
    // 바깥 if가 볼 기록은 합친 쓰기다.
    static_cast<void>(codeMapWrites_.TryResize(before.mapWrites));
    for (const FrontCodeMapName& name : merged) {
        if (!codeMapWrites_.TryPushBack(name)) {
            outOfMemory_ = true;
            return;
        }
    }
}

bool PlumeScriptTranslator::CodeLoopHead(FrontCodeContext& context, uint32 statement,
                                         StringView& name, int32& start, PlumeCodeOperator& compare,
                                         int32& bound, int32& step) noexcept {
    const PlumeCodeNode& loop = CodeNode(context, statement);
    const uint32 initIndex = CodeChild(context, statement, CodeFlowInitChild);
    const PlumeCodeNode& init = CodeNode(context, initIndex);
    const PlumeCodeNode place = init.kind == PlumeCodeNodeKind::Empty ? loop : CodeStartOf(init);
    if (!CodeFlowIsDeclaration(init.kind)) {
        CodeReportSubject(context, PlumeCompileMessageCode::CodeLoopNotConstant, place,
                          CodeFlowForWord);
        return false;
    }

    // 초기: const가 아닌 int 선언자 하나와 상수 정수 초기 식이다.
    const uint32 declaratorIndex = CodeChild(context, initIndex, CodeFlowDeclaratorChild);
    const PlumeCodeNode& declarator = CodeNode(context, declaratorIndex);
    name = declarator.text;
    const FrontCodeType type = CodeTypeOfWord(init.text);
    if (init.kind != PlumeCodeNodeKind::Declaration || init.childCount != 1 ||
        type.base != PlumeIrType::Int || !type.IsScalar() || declarator.childCount != 1) {
        CodeReportSubject(context, PlumeCompileMessageCode::CodeLoopNotConstant, place, name);
        return false;
    }

    // 루프 변수는 제 선언자부터 보이고(일반 선언과 같다 — int i = i + 1은 상수가 아니다), 머리
    // 계산 동안 상수가 아닌 값이다(상한·걸음은 루프 변수를 쓸 수 없다).
    FrontCodeVariable variable;
    variable.name = name;
    variable.value = CodeConstantInt(0);
    variable.value.constant = false;
    variable.scope = context.scope;
    variable.readOnly = true;
    variable.loop = true;
    if (!codeVariables_.TryPushBack(variable)) {
        outOfMemory_ = true;
        return false;
    }

    const FrontCodeValue initial =
        CodeEvaluate(context, CodeChild(context, declaratorIndex, CodeFlowInitializerChild));
    if (initial.IsError()) {
        return false;
    }

    if (!initial.constant) {
        CodeReportSubject(context, PlumeCompileMessageCode::CodeLoopNotConstant, place, name);
        return false;
    }

    start = initial.constantValue;
    // 조건: <루프 변수> <비교> <상수 정수 식>.
    const uint32 testIndex = CodeChild(context, statement, CodeFlowTestChild);
    const PlumeCodeNode& test = CodeNode(context, testIndex);
    const PlumeCodeNode testPlace =
        test.kind == PlumeCodeNodeKind::Empty ? loop : CodeStartOf(test);
    if (test.kind != PlumeCodeNodeKind::Binary || !CodeFlowIsComparison(test.operation) ||
        CodeNode(context, CodeChild(context, testIndex, CodeFlowLeftChild)).kind !=
            PlumeCodeNodeKind::Name ||
        CodeNode(context, CodeChild(context, testIndex, CodeFlowLeftChild)).text != name) {
        CodeReportSubject(context, PlumeCompileMessageCode::CodeLoopNotConstant, testPlace, name);
        return false;
    }

    const FrontCodeValue limit =
        CodeEvaluate(context, CodeChild(context, testIndex, CodeFlowRightChild));
    if (limit.IsError()) {
        return false;
    }

    if (!limit.constant) {
        CodeReportSubject(context, PlumeCompileMessageCode::CodeLoopNotConstant, testPlace, name);
        return false;
    }

    compare = test.operation;
    bound = limit.constantValue;
    // 갱신: i++·i--·++i·--i·i += c·i -= c.
    const uint32 updateIndex = CodeChild(context, statement, CodeFlowUpdateChild);
    const PlumeCodeNode& update = CodeNode(context, updateIndex);
    const PlumeCodeNode updatePlace =
        update.kind == PlumeCodeNodeKind::Empty ? loop : CodeStartOf(update);
    const bool stepForm = update.kind == PlumeCodeNodeKind::Step;
    const bool assignForm = update.kind == PlumeCodeNodeKind::Assign &&
                            (update.operation == PlumeCodeOperator::AddAssign ||
                             update.operation == PlumeCodeOperator::SubtractAssign);
    if ((!stepForm && !assignForm) ||
        CodeNode(context, CodeChild(context, updateIndex, CodeFlowTargetChild)).kind !=
            PlumeCodeNodeKind::Name ||
        CodeNode(context, CodeChild(context, updateIndex, CodeFlowTargetChild)).text != name) {
        CodeReportSubject(context, PlumeCompileMessageCode::CodeLoopNotConstant, updatePlace, name);
        return false;
    }

    if (stepForm) {
        step = update.operation == PlumeCodeOperator::Increment ? 1 : -1;
        return true;
    }

    const FrontCodeValue amount =
        CodeEvaluate(context, CodeChild(context, updateIndex, CodeFlowAmountChild));
    if (amount.IsError()) {
        return false;
    }

    if (!amount.constant) {
        CodeReportSubject(context, PlumeCompileMessageCode::CodeLoopNotConstant, updatePlace, name);
        return false;
    }

    step = update.operation == PlumeCodeOperator::AddAssign ? amount.constantValue
                                                            : VmIntSub(0, amount.constantValue);
    return true;
}

void PlumeScriptTranslator::CodeFor(FrontCodeContext& context, uint32 statement) noexcept {
    const PlumeCodeNode& loop = CodeNode(context, statement);
    const usize mark = codeVariables_.Size();
    ++context.scope;
    StringView name;
    int32 start = 0;
    PlumeCodeOperator compare = PlumeCodeOperator::None;
    int32 bound = 0;
    int32 step = 0;
    const bool head = CodeLoopHead(context, statement, name, start, compare, bound, step);
    const uint32 body = CodeChild(context, statement, CodeFlowBodyChild);
    uint32 iterations = 0;
    if (head) {
        // 몸 가장 바깥에서 루프 변수 이름을 다시 선언할 수 없다(DXC redefinition과 같다).
        const PlumeCodeNode& bodyNode = CodeNode(context, body);
        const bool block = bodyNode.kind == PlumeCodeNodeKind::Block;
        const uint32 statements = block ? bodyNode.childCount : 1;
        for (uint32 index = 0; index < statements; ++index) {
            const uint32 child = block ? CodeChild(context, body, index) : body;
            const PlumeCodeNode& declaration = CodeNode(context, child);
            for (uint32 item = 0;
                 CodeFlowIsDeclaration(declaration.kind) && item < declaration.childCount; ++item) {
                const PlumeCodeNode& declarator =
                    CodeNode(context, CodeChild(context, child, item));
                if (declarator.text == name) {
                    CodeReport(context, PlumeCompileMessageCode::CodeDuplicateName, declarator);
                }
            }
        }

        // 반복 수는 VM 정수 의미(감김)로 센다. 상한은 바깥 루프 반복 수를 곱한 몸 낮추기 수다.
        bool exceeded = false;
        for (int32 value = start; CodeFlowCompare(compare, value, bound);
             value = VmIntAdd(value, step)) {
            if (iterations == PlumeCodeMaxUnrolledIterations) {
                exceeded = true;
                break;
            }

            ++iterations;
        }

        const uint64 total = static_cast<uint64>(codeLoopScale_) * iterations;
        if (exceeded || total > PlumeCodeMaxUnrolledIterations) {
            const int64 exact = exceeded ? CodeFlowExactIterations(start, compare, bound, step)
                                         : static_cast<int64>(iterations);
            StringBuilder<> count(allocator_);
            const bool written = exact < 0 ? static_cast<bool>(count.TryAppend(CodeFlowUnbounded))
                                           : static_cast<bool>(count.TryAppendFormat(
                                                 "{}", exact * static_cast<int64>(codeLoopScale_)));
            if (!written) {
                outOfMemory_ = true;
            } else {
                CodeReportSubject(context, PlumeCompileMessageCode::CodeLoopLimit, loop,
                                  count.View());
            }

            iterations = 0;
        }
    }

    if (head && iterations > 0) {
        const bool failedBefore = context.failed;
        const uint32 scale = codeLoopScale_;
        codeLoopScale_ = scale * iterations;
        int32 value = start;
        for (uint32 iteration = 0; iteration < iterations && !outOfMemory_; ++iteration) {
            codeVariables_[mark].value = CodeConstantInt(value);
            CodeBranch(context, body);
            // 같은 자리 메시지는 ReportAt·CodeMapPlaceMessages가 하나로 둔다.
            if (context.failed && !failedBefore) {
                break;
            }

            value = VmIntAdd(value, step);
        }

        codeLoopScale_ = scale;
    } else if (codeVariables_.Size() > mark) {
        // 펼치지 않는 몸(0번 반복·상한 넘음·머리 결함)도 시작 값으로 한 번 검사한다(HLSL처럼
        // 몸 결함도 알린다) — 결과는 버린다.
        FrontCodeSnapshot before(allocator_);
        if (!CodeSave(context, before)) {
            outOfMemory_ = true;
        } else {
            codeVariables_[mark].value = CodeConstantInt(start);
            CodeBranch(context, body);
            CodeRestore(context, before, true);
        }
    }

    --context.scope;
    static_cast<void>(codeVariables_.TryResize(mark));
}

} // namespace rocks::plume_compiler_detail

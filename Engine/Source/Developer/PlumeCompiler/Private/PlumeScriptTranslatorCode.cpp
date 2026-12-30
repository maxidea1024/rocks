#include "PlumeScriptTranslator.h"

#include "PlumeCodeLexer.h"

#include <Core/Guid.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <PlumeCompiler/PlumeCodeParse.h>
#include <PlumeSchema/PlumeCustomCodeNodeProperties.generated.h>
#include <PlumeSchema/PlumePinType.h>

// Plume 코드 노드의 틀·문장 낮추기다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.9-OptimizeAndCode.ko.md PU4d4). 식은 PlumeScriptTranslatorCodeExpr.cpp, 타입·연산은
// PlumeScriptTranslatorCodeTypes.cpp다.
namespace rocks::plume_compiler_detail {

namespace {

// 복합 대입의 이항 연산이다(대입이 아니면 None).
PlumeCodeOperator CodeCompoundOperator(PlumeCodeOperator operation) noexcept {
    switch (operation) {
    case PlumeCodeOperator::AddAssign:
        return PlumeCodeOperator::Add;
    case PlumeCodeOperator::SubtractAssign:
        return PlumeCodeOperator::Subtract;
    case PlumeCodeOperator::MultiplyAssign:
        return PlumeCodeOperator::Multiply;
    case PlumeCodeOperator::DivideAssign:
        return PlumeCodeOperator::Divide;
    case PlumeCodeOperator::RemainderAssign:
        return PlumeCodeOperator::Remainder;
    case PlumeCodeOperator::BitAndAssign:
        return PlumeCodeOperator::BitAnd;
    case PlumeCodeOperator::BitOrAssign:
        return PlumeCodeOperator::BitOr;
    case PlumeCodeOperator::BitXorAssign:
        return PlumeCodeOperator::BitXor;
    case PlumeCodeOperator::ShiftLeftAssign:
        return PlumeCodeOperator::ShiftLeft;
    case PlumeCodeOperator::ShiftRightAssign:
        return PlumeCodeOperator::ShiftRight;
    default:
        return PlumeCodeOperator::None;
    }
}

// 핀 이름이 코드 이름 낱말 하나인가(키워드·타입 낱말·기호가 섞인 이름은 코드에서 부를 수 없다).
// 할당 실패면 false이고 outOfMemory가 참이다.
bool CodePinNameIsName(StringView name, Allocator& allocator, bool& outOfMemory) noexcept {
    Array<PlumeCodeToken> tokens(allocator);
    if (!LexPlumeCode(name, tokens)) {
        outOfMemory = true;
        return false;
    }

    // 이름 하나와 End 낱말이다.
    constexpr usize NameTokens = 2;
    return tokens.Size() == NameTokens && tokens[0].kind == PlumeCodeTokenKind::Name &&
           tokens[0].text == name;
}

} // namespace

bool PlumeScriptTranslator::LowerCustomCode(uint32 node) noexcept {
    if (!RequireInputs(node)) {
        return false;
    }

    const nodegraph::GraphNode& graphNode = GraphNodeOf(node);
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, graphNode.properties.bytes.View(),
                                            GeneratedType<PlumeCustomCodeNodeProperties>::Schema());
    auto code =
        reader ? reader.Value().ReadText("code") : Result<StringView>::Failure(reader.Error());
    auto gpuOnly =
        reader ? reader.Value().ReadBool("gpuOnly", false) : Result<bool>::Failure(reader.Error());
    auto expression = reader ? reader.Value().ReadBool("expression", false)
                             : Result<bool>::Failure(reader.Error());
    if (!code || !gpuOnly || !expression) {
        outOfMemory_ = outOfMemory_ || (!code && code.Error() == ErrorCode::OutOfMemory);
        Report(PlumeCompileMessageCode::InvalidNodeProperties, graphNode.id, Name(), StringView());
        return FailOutputs(node);
    }

    // 요청 대상은 CPU뿐이다(GPU 원문 넣기는 PU9).
    if (gpuOnly.Value()) {
        StringBuilder<> id(allocator_);
        if (!id.TryAppendFormat("{}", graphNode.id)) {
            outOfMemory_ = true;
            return FailOutputs(node);
        }

        Report(PlumeCompileMessageCode::CodeGpuOnly, graphNode.id, Name(), id.View());
        return FailOutputs(node);
    }

    auto parsed = ParsePlumeCode(
        code.Value(), expression.Value() ? PlumeCodeForm::Expression : PlumeCodeForm::Body,
        allocator_);
    if (!parsed) {
        outOfMemory_ = true;
        return FailOutputs(node);
    }

    const PlumeCodeTree& tree = parsed.Value();
    FrontCodeContext context;
    context.tree = &tree;
    context.node = graphNode.id;
    context.graphNode = node;
    codeVariables_.Clear();
    codeMapWrites_.Clear();
    Array<int32> outputs(allocator_);
    uint32 mapValue = FrontNone;
    bool firstInputIsMap = false;
    uint32 outputCount = 0;
    if (!CodeBindPins(node, context, outputs, mapValue, firstInputIsMap, outputCount)) {
        outOfMemory_ = true;
        codeVariables_.Clear();
        codeMapWrites_.Clear();
        return FailOutputs(node);
    }

    if (expression.Value()) {
        // 식 꼴은 출력 하나와 맵 입력이 앞에 있어야 한다(UE 동적 입력 서명 — 출력부터 보고 첫
        // 결함에서 멈춘다).
        if (outputCount != 1 || !firstInputIsMap) {
            Report(outputCount != 1 ? PlumeCompileMessageCode::CustomHlslDynamicInputMissingOutputs
                                    : PlumeCompileMessageCode::CustomHlslDynamicInputMissingInputs,
                   graphNode.id, Name(), StringView());
            context.failed = true;
            CodeFinishOutputs(node, context, outputs.View(), mapValue);
            codeVariables_.Clear();
            codeMapWrites_.Clear();
            return true;
        }
    }

    if (!tree.diagnostics.IsEmpty()) {
        const PlumeCodeDiagnostic& diagnostic = tree.diagnostics[0];
        ReportAt(diagnostic.code, graphNode.id, Name(), diagnostic.subject, diagnostic.line,
                 diagnostic.column);
        context.failed = true;
    } else if (tree.root != PlumeCodeNoNode) {
        const PlumeCodeNode& root = tree.nodes[tree.root];
        if (tree.form == PlumeCodeForm::Expression) {
            const uint32 body = CodeChild(context, tree.root, 0);
            const FrontCodeValue value = CodeEvaluate(context, body);
            if (outputs[0] < 0 && !context.failed && !value.IsError()) {
                // 하나뿐인 출력이 맵이면 식 값을 담을 곳이 없다.
                CodeReport(context, PlumeCompileMessageCode::CodeTypeMismatch,
                           CodeStartOf(CodeNode(context, body)));
            } else if (outputs[0] >= 0) {
                FrontCodeVariable& output = codeVariables_[static_cast<usize>(outputs[0])];
                const FrontCodeValue converted = CodeConvert(
                    context, value, output.value.type, CodeStartOf(CodeNode(context, body)), true);
                if (!converted.IsError()) {
                    output.value = converted;
                }
            }
        } else {
            for (uint32 index = 0; index < root.childCount && !outOfMemory_; ++index) {
                CodeStatement(context, CodeChild(context, tree.root, index));
            }
        }
    }

    // 낮추는 도중 메모리가 모자랐으면 출력은 모두 오류 값이다.
    context.failed = context.failed || outOfMemory_;
    CodeFinishOutputs(node, context, outputs.View(), mapValue);
    codeVariables_.Clear();
    codeMapWrites_.Clear();
    return true;
}

bool PlumeScriptTranslator::CodeBindPins(uint32 node, FrontCodeContext& context,
                                         Array<int32>& outputs, uint32& mapValue,
                                         bool& firstInputIsMap, uint32& outputCount) noexcept {
    const Span<const nodegraph::PinDescriptor> pins = Pins(node);
    // 핀 이름 글을 먼저 모두 담을 크기를 잡는다(변수 이름이 이 버퍼를 빌린다).
    usize nameBytes = 0;
    for (const nodegraph::PinDescriptor& pin : pins) {
        NameLease lease;
        nameBytes += NameText(pin.key, lease).ByteCount();
    }

    codePinNames_.Clear();
    if (!codePinNames_.TryReserve(nameBytes + 1)) {
        return false;
    }

    uint32 mapInputs = 0;
    uint32 mapOutputs = 0;
    bool firstInput = true;
    for (const nodegraph::PinDescriptor& pin : pins) {
        NameLease lease;
        const StringView text = NameText(pin.key, lease);
        const usize offset = codePinNames_.ByteCount();
        if (!codePinNames_.TryAppend(text)) {
            return false;
        }

        const StringView name(codePinNames_.Data() + offset, text.ByteCount());
        const PlumePinTypeRef type = PlumePinTypeOf(pin.type);
        const bool input = pin.direction == nodegraph::PinDirection::Input;
        if (type.type == PlumeTypes::ParameterMap) {
            // 맵 핀은 방향마다 하나다(어느 사슬인지 정할 수 없다).
            uint32& count = input ? mapInputs : mapOutputs;
            ++count;
            context.hasMap = true;
            if (count > 1) {
                Report(PlumeCompileMessageCode::CodeUnsupported, context.node, pin.key, name);
                context.failed = true;
            } else if (input) {
                mapValue = InputValue(node, pin.key, type);
                context.mapInputPin = name;
                context.mapFailed = values_[mapValue].IsError();
                context.mapHead = context.mapFailed ? FrontNone : values_[mapValue].map;
            } else {
                context.mapOutputPin = name;
            }

            firstInputIsMap = firstInputIsMap || (input && firstInput);
        }

        if (input) {
            firstInput = false;
        } else {
            ++outputCount;
        }

        if (type.type == PlumeTypes::ParameterMap) {
            if (!input && !outputs.TryPushBack(-1)) {
                return false;
            }

            continue;
        }

        FrontCodeVariable variable;
        variable.name = name;
        const FrontCodeType codeType = CodeTypeOfPin(type.type);
        bool outOfMemory = false;
        const bool callable = CodePinNameIsName(name, allocator_, outOfMemory);
        if (outOfMemory) {
            return false;
        }

        if (!callable) {
            // 코드가 이 핀을 부를 이름이 없다(UE는 생성 HLSL이 컴파일되지 않는다).
            Report(PlumeCompileMessageCode::CodeSyntax, context.node, pin.key, name);
            context.failed = true;
        } else if (!codeType.IsValid()) {
            ReportType(PlumeCompileMessageCode::UnsupportedType, context.node, pin.key, type.type);
            context.failed = true;
        } else if (!input && type.isStatic) {
            // 코드 결과는 실행 값이라 static 출력이 될 수 없다.
            Report(PlumeCompileMessageCode::CodeUnsupported, context.node, pin.key, name);
            context.failed = true;
        } else if (input) {
            const uint32 value = InputValue(node, pin.key, type);
            if (values_[value].IsError()) {
                context.failed = true;
            } else {
                const Span<const PlumeIrValue> components = Components(value);
                if (components.Size() != codeType.Count()) {
                    // 핀 타입 대응(CodeTypeOfPin)과 값 성분 수가 어긋나면 번역기 결함이다.
                    Report(PlumeCompileMessageCode::InternalError, context.node, pin.key, name);
                    context.failed = true;
                } else {
                    variable.value = CodeMake(codeType, components);
                }
            }
        } else {
            variable.value = CodeZero(codeType);
        }

        if (!codeVariables_.TryPushBack(variable)) {
            return false;
        }

        if (!input && !outputs.TryPushBack(variable.value.IsError()
                                               ? -1
                                               : static_cast<int32>(codeVariables_.Size() - 1))) {
            return false;
        }
    }

    return true;
}

void PlumeScriptTranslator::CodeFinishOutputs(uint32 node, const FrontCodeContext& context,
                                              Span<const int32> outputs, uint32 mapValue) noexcept {
    usize output = 0;
    for (const nodegraph::PinDescriptor& pin : Pins(node)) {
        if (pin.direction != nodegraph::PinDirection::Output) {
            continue;
        }

        const int32 variable = output < outputs.Size() ? outputs[output] : -1;
        ++output;
        if (context.failed) {
            AddOutput(node, pin.key, ErrorValue());
            continue;
        }

        const PlumePinTypeRef type = PlumePinTypeOf(pin.type);
        if (type.type == PlumeTypes::ParameterMap) {
            // 코드가 맵 이름을 썼으면 노드 안 사슬 머리다(입력 맵 + 코드 쓰기 — PU4d4c2).
            if (context.mapWritten) {
                AddOutput(node, pin.key, MakeMap(context.mapHead));
            } else {
                AddOutput(node, pin.key, mapValue != FrontNone ? mapValue : MakeMap(FrontNone));
            }

            continue;
        }

        if (variable < 0) {
            AddOutput(node, pin.key, ErrorValue());
            continue;
        }

        const FrontCodeValue value = codeVariables_[static_cast<usize>(variable)].value;
        PlumeIrValue components[FrontCodeMaxComponents];
        for (uint32 index = 0; index < value.type.Count(); ++index) {
            components[index] = CodeComponent(value, index);
        }

        AddOutput(node, pin.key,
                  MakeValue(type.type, Span<const PlumeIrValue>(components, value.type.Count())));
    }
}

void PlumeScriptTranslator::CodeStatement(FrontCodeContext& context, uint32 statement) noexcept {
    const PlumeCodeNode& node = CodeNode(context, statement);
    switch (node.kind) {
    case PlumeCodeNodeKind::Empty:
        return;
    case PlumeCodeNodeKind::Block:
        CodeBlock(context, statement);
        return;
    case PlumeCodeNodeKind::Declaration:
    case PlumeCodeNodeKind::ConstDeclaration:
        CodeDeclaration(context, statement);
        return;
    case PlumeCodeNodeKind::Assign:
        CodeAssign(context, statement);
        return;
    case PlumeCodeNodeKind::Step:
        CodeStep(context, statement);
        return;
    case PlumeCodeNodeKind::If:
        CodeIf(context, statement);
        return;
    case PlumeCodeNodeKind::For:
        CodeFor(context, statement);
        return;
    default:
        CodeReport(context, PlumeCompileMessageCode::InternalError, node);
        return;
    }
}

void PlumeScriptTranslator::CodeBlock(FrontCodeContext& context, uint32 block) noexcept {
    const PlumeCodeNode& node = CodeNode(context, block);
    const usize mark = codeVariables_.Size();
    ++context.scope;
    for (uint32 index = 0; index < node.childCount && !outOfMemory_; ++index) {
        CodeStatement(context, CodeChild(context, block, index));
    }

    --context.scope;
    static_cast<void>(codeVariables_.TryResize(mark));
}

void PlumeScriptTranslator::CodeDeclaration(FrontCodeContext& context,
                                            uint32 declaration) noexcept {
    const PlumeCodeNode& node = CodeNode(context, declaration);
    const FrontCodeType type = CodeTypeOfWord(node.text);
    const bool readOnly = node.kind == PlumeCodeNodeKind::ConstDeclaration;
    if (!type.IsValid()) {
        CodeReport(context, PlumeCompileMessageCode::InternalError, node);
        return;
    }

    for (uint32 index = 0; index < node.childCount && !outOfMemory_; ++index) {
        const uint32 declaratorIndex = CodeChild(context, declaration, index);
        const PlumeCodeNode& declarator = CodeNode(context, declaratorIndex);
        bool duplicate = false;
        for (const FrontCodeVariable& variable : codeVariables_) {
            duplicate =
                duplicate || (variable.scope == context.scope && variable.name == declarator.text);
        }

        if (duplicate) {
            CodeReport(context, PlumeCompileMessageCode::CodeDuplicateName, declarator);
            continue;
        }

        // 이름은 제 선언자부터 보인다(HLSL — float a = a + 1;의 오른쪽 a는 새 a다). 초기화 전
        // 값은 정의되지 않으므로 VM에서는 0이다.
        FrontCodeVariable variable;
        variable.name = declarator.text;
        variable.value = CodeZero(type);
        variable.scope = context.scope;
        variable.readOnly = readOnly;
        if (!codeVariables_.TryPushBack(variable)) {
            outOfMemory_ = true;
            return;
        }

        const usize slot = codeVariables_.Size() - 1;
        FrontCodeValue value;
        if (declarator.childCount == 1) {
            const uint32 initializer = CodeChild(context, declaratorIndex, 0);
            value = CodeConvert(context, CodeEvaluate(context, initializer), type,
                                CodeStartOf(CodeNode(context, initializer)), false);
        } else if (readOnly) {
            CodeReport(context, PlumeCompileMessageCode::CodeSyntax, declarator);
        } else {
            value = CodeZero(type);
        }

        // const 지역만 상수 정수 식이다.
        value.constant = value.constant && readOnly;
        codeVariables_[slot].value = value;
    }
}

void PlumeScriptTranslator::CodeAssign(FrontCodeContext& context, uint32 assign) noexcept {
    const PlumeCodeNode& node = CodeNode(context, assign);
    const uint32 valueIndex = CodeChild(context, assign, 1);
    const FrontCodeValue value = CodeEvaluate(context, valueIndex);
    const PlumeCodeOperator binary = CodeCompoundOperator(node.operation);
    FrontCodeTarget target;
    if (!CodeTarget(context, CodeChild(context, assign, 0),
                    binary == PlumeCodeOperator::None ? &value : nullptr, target)) {
        return;
    }

    if (value.IsError()) {
        return;
    }

    FrontCodeValue result = value;
    if (binary != PlumeCodeOperator::None) {
        if (target.type.base == PlumeIrType::Bool) {
            CodeReport(context, PlumeCompileMessageCode::CodeTypeMismatch, node);
            return;
        }

        result = CodeBinary(context, node, binary, CodeTargetValue(target), value);
    }

    // 단순 대입의 변환 결함은 값 식 자리, 복합 대입은 연산자 자리다.
    const PlumeCodeNode at =
        binary == PlumeCodeOperator::None ? CodeStartOf(CodeNode(context, valueIndex)) : node;
    const FrontCodeValue converted = CodeConvert(context, result, target.type, at, false);
    if (!converted.IsError()) {
        CodeWriteTarget(context, target, converted);
    }
}

void PlumeScriptTranslator::CodeStep(FrontCodeContext& context, uint32 step) noexcept {
    const PlumeCodeNode& node = CodeNode(context, step);
    FrontCodeTarget target;
    if (!CodeTarget(context, CodeChild(context, step, 0), nullptr, target)) {
        return;
    }

    if (target.type.base == PlumeIrType::Bool) {
        CodeReport(context, PlumeCompileMessageCode::CodeTypeMismatch, node);
        return;
    }

    const FrontCodeValue one = CodeConstantInt(1);
    const PlumeCodeOperator binary = node.operation == PlumeCodeOperator::Increment
                                         ? PlumeCodeOperator::Add
                                         : PlumeCodeOperator::Subtract;
    const FrontCodeValue result = CodeBinary(context, node, binary, CodeTargetValue(target), one);
    const FrontCodeValue converted = CodeConvert(context, result, target.type, node, false);
    if (!converted.IsError()) {
        CodeWriteTarget(context, target, converted);
    }
}

bool PlumeScriptTranslator::CodeTarget(FrontCodeContext& context, uint32 target,
                                       const FrontCodeValue* assigned,
                                       FrontCodeTarget& out) noexcept {
    // 사슬을 바깥부터 모으고 뿌리 이름부터 거꾸로 푼다(긴 사슬도 재귀하지 않는다).
    Array<uint32> chain(allocator_);
    uint32 current = target;
    while (CodeNode(context, current).kind == PlumeCodeNodeKind::Member ||
           CodeNode(context, current).kind == PlumeCodeNodeKind::Index) {
        if (!chain.TryPushBack(current)) {
            outOfMemory_ = true;
            return false;
        }

        current = CodeChild(context, current, 0);
    }

    const PlumeCodeNode& root = CodeNode(context, current);
    const int32 found = CodeFindVariable(root.text);
    if (found < 0) {
        // 맵 핀이 있는 노드에서 지역·핀이 아닌 뿌리의 멤버 사슬은 맵 이름 쓰기다(PU4d4c2).
        if (context.hasMap && root.kind == PlumeCodeNodeKind::Name && !chain.IsEmpty() &&
            CodeNode(context, chain[chain.Size() - 1]).kind == PlumeCodeNodeKind::Member) {
            return CodeMapTarget(context, chain.View(), root, assigned, out);
        }

        CodeReport(context, PlumeCompileMessageCode::CodeUnknownName, root);
        return false;
    }

    const FrontCodeVariable& variable = codeVariables_[static_cast<usize>(found)];
    if (variable.readOnly) {
        // 펼친 루프 변수는 반복마다 상수다(PU4d4d).
        CodeReport(context,
                   variable.loop ? PlumeCompileMessageCode::CodeLoopNotConstant
                                 : PlumeCompileMessageCode::CodeNotAssignable,
                   root);
        return false;
    }

    if (variable.value.IsError()) {
        return false;
    }

    out.variable = static_cast<uint32>(found);
    out.type = variable.value.type;
    for (uint32 index = 0; index < out.type.Count(); ++index) {
        out.components[index] = static_cast<uint8>(index);
    }

    return CodeTargetSelect(context, chain.View(), chain.Size(), out);
}

bool PlumeScriptTranslator::CodeTargetSelect(FrontCodeContext& context, Span<const uint32> chain,
                                             usize limit, FrontCodeTarget& out) noexcept {
    for (usize step = limit; step > 0; --step) {
        const uint32 link = chain[step - 1];
        const PlumeCodeNode& node = CodeNode(context, link);
        uint8 picks[FrontCodeMaxComponents] = {};
        uint32 count = 0;
        FrontCodeType type = out.type;
        if (node.kind == PlumeCodeNodeKind::Member) {
            count = CodeSwizzleIndices(context, node, out.type, picks);
            for (uint32 first = 0; first < count; ++first) {
                for (uint32 second = first + 1; second < count; ++second) {
                    if (picks[first] == picks[second]) {
                        CodeReport(context, PlumeCompileMessageCode::CodeNotAssignable, node);
                        return false;
                    }
                }
            }

            type.columns = static_cast<uint8>(count);
            type.rows = 1;
        } else {
            const FrontCodeValue index = CodeEvaluate(context, CodeChild(context, link, 1));
            if (index.IsError()) {
                return false;
            }

            count = CodeIndexIndices(context, node, out.type, index, picks);
            type.columns = static_cast<uint8>(out.type.IsMatrix() ? out.type.columns : 1);
            type.rows = 1;
        }

        if (count == 0) {
            return false;
        }

        uint8 components[FrontCodeMaxComponents] = {};
        for (uint32 index = 0; index < count; ++index) {
            components[index] = out.components[picks[index]];
        }

        for (uint32 index = 0; index < count; ++index) {
            out.components[index] = components[index];
        }

        out.type = type;
    }

    return true;
}

FrontCodeValue PlumeScriptTranslator::CodeTargetValue(const FrontCodeTarget& target) noexcept {
    const FrontCodeValue variable =
        target.map ? target.mapCurrent : codeVariables_[target.variable].value;
    PlumeIrValue components[FrontCodeMaxComponents];
    for (uint32 index = 0; index < target.type.Count(); ++index) {
        components[index] = CodeComponent(variable, target.components[index]);
    }

    return CodeMake(target.type, Span<const PlumeIrValue>(components, target.type.Count()));
}

void PlumeScriptTranslator::CodeWriteTarget(FrontCodeContext& context,
                                            const FrontCodeTarget& target,
                                            const FrontCodeValue& value) noexcept {
    const FrontCodeValue variable =
        target.map ? target.mapCurrent : codeVariables_[target.variable].value;
    PlumeIrValue components[FrontCodeMaxComponents];
    for (uint32 index = 0; index < variable.type.Count(); ++index) {
        components[index] = CodeComponent(variable, index);
    }

    for (uint32 index = 0; index < target.type.Count(); ++index) {
        components[target.components[index]] = CodeComponent(value, index);
    }

    if (target.map) {
        // 맵 이름 쓰기는 노드 안 사슬에 쓰기 규칙으로 더한다(6.12.4절 — 거부면 사슬은 그대로다).
        const uint32 written =
            MakeValue(target.mapType, Span<const PlumeIrValue>(components, variable.type.Count()));
        const usize firstMessage = messages_.Size();
        const uint32 head =
            WriteParameter(context.graphNode, context.mapHead, target.mapName, target.mapOriginal,
                           written, context.node, Name(), false);
        CodeMapPlaceMessages(context, firstMessage, target.line, target.column);
        if (head == context.mapHead) {
            // Warning으로 버린 쓰기(막힌 이름공간 — PUD86)는 노드를 실패시키지 않는다.
            context.failed = context.failed || HasErrorsSince(firstMessage) || outOfMemory_;
            return;
        }

        context.mapHead = head;
        context.mapWritten = true;
        // if 합치기가 두 쪽에서 쓴 이름을 찾는다(PU4d4d).
        FrontCodeMapName logged;
        logged.name = target.mapName;
        logged.original = target.mapOriginal;
        logged.type = target.mapType;
        if (!codeMapWrites_.TryPushBack(logged)) {
            outOfMemory_ = true;
        }

        return;
    }

    // 쓴 변수는 상수 정수 식이 아니다(const 지역은 쓸 수 없다).
    codeVariables_[target.variable].value =
        CodeMake(variable.type, Span<const PlumeIrValue>(components, variable.type.Count()));
}

int32 PlumeScriptTranslator::CodeFindVariable(StringView name) const noexcept {
    for (usize index = codeVariables_.Size(); index > 0; --index) {
        if (codeVariables_[index - 1].name == name) {
            return static_cast<int32>(index - 1);
        }
    }

    return -1;
}

void PlumeScriptTranslator::CodeReport(FrontCodeContext& context, PlumeCompileMessageCode code,
                                       const PlumeCodeNode& at) noexcept {
    CodeReportSubject(context, code, at,
                      at.text.IsEmpty() ? PlumeCodeOperatorText(at.operation) : at.text);
}

void PlumeScriptTranslator::CodeReportSubject(FrontCodeContext& context,
                                              PlumeCompileMessageCode code, const PlumeCodeNode& at,
                                              StringView subject) noexcept {
    const bool symbol = at.symbolLine != 0;
    ReportAt(code, context.node, Name(), subject, symbol ? at.symbolLine : at.line,
             symbol ? at.symbolColumn : at.column);
    if (PlumeCompileMessageSeverity(code) == PlumeCompileSeverity::Error) {
        context.failed = true;
    }
}

const PlumeCodeNode& PlumeScriptTranslator::CodeNode(const FrontCodeContext& context,
                                                     uint32 node) const noexcept {
    return context.tree->nodes[node];
}

PlumeCodeNode PlumeScriptTranslator::CodeStartOf(const PlumeCodeNode& node) noexcept {
    PlumeCodeNode start = node;
    start.symbolLine = 0;
    start.symbolColumn = 0;
    return start;
}

uint32 PlumeScriptTranslator::CodeChild(const FrontCodeContext& context, uint32 node,
                                        uint32 index) const noexcept {
    const PlumeCodeTree& tree = *context.tree;
    return tree.children[tree.nodes[node].firstChild + index];
}

} // namespace rocks::plume_compiler_detail

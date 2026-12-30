#include "PlumeScriptTranslator.h"

// Plume 코드 식 낮추기다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.9-OptimizeAndCode.ko.md
// PU4d4). 이항 사슬 나무는 깊이가 원문 길이만큼이라 명시 stack으로 후위 순회한다.
namespace rocks::plume_compiler_detail {

namespace {

constexpr StringView CodeSwizzlePosition = "xyzw";
constexpr StringView CodeSwizzleColor = "rgba";
// swizzle 글자 수 상한이다(벡터 성분 수).
constexpr usize CodeMaxSwizzle = 4;
// 행렬 행 수다(float4x4).
constexpr int32 CodeMatrixRows = 4;

// c의 swizzle 성분 번호다(없으면 -1).
int32 CodeSwizzleLetter(StringView set, char c) noexcept {
    for (usize index = 0; index < set.ByteCount(); ++index) {
        if (set.Data()[index] == c) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

bool CodeIsLeaf(PlumeCodeNodeKind kind) noexcept {
    return kind == PlumeCodeNodeKind::IntLiteral || kind == PlumeCodeNodeKind::FloatLiteral ||
           kind == PlumeCodeNodeKind::BoolLiteral || kind == PlumeCodeNodeKind::Name;
}

} // namespace

FrontCodeValue PlumeScriptTranslator::CodeEvaluate(FrontCodeContext& context,
                                                   uint32 expression) noexcept {
    const usize workBase = codeWork_.Size();
    const usize valueBase = codeValues_.Size();
    if (!codeWork_.TryPushBack(FrontCodeWork{expression, false})) {
        outOfMemory_ = true;
        return FrontCodeValue{};
    }

    while (codeWork_.Size() > workBase && !outOfMemory_) {
        FrontCodeWork& work = codeWork_.Last();
        const uint32 index = work.node;
        const PlumeCodeNode& node = CodeNode(context, index);
        if (!work.expanded && CodeIsMapPath(context, index)) {
            // 맵 경로는 사슬 전체가 값 하나다(뿌리 이름을 따로 계산하지 않는다 — PU4d4c1).
            static_cast<void>(codeWork_.TryPopBack());
            if (!codeValues_.TryPushBack(CodeMapRead(context, index))) {
                outOfMemory_ = true;
            }

            continue;
        }

        if (!work.expanded && !CodeIsLeaf(node.kind)) {
            // 자식을 왼쪽부터 계산하도록 거꾸로 쌓는다(값 stack에는 왼쪽부터 쌓인다).
            work.expanded = true;
            for (uint32 child = node.childCount; child > 0; --child) {
                if (!codeWork_.TryPushBack(
                        FrontCodeWork{CodeChild(context, index, child - 1), false})) {
                    outOfMemory_ = true;
                    break;
                }
            }

            continue;
        }

        static_cast<void>(codeWork_.TryPopBack());
        const usize childBase = codeValues_.Size() - node.childCount;
        const FrontCodeValue value =
            CodeIsLeaf(node.kind)
                ? CodeCombine(context, index, Span<const FrontCodeValue>())
                : CodeCombine(
                      context, index,
                      Span<const FrontCodeValue>(codeValues_.Data() + childBase, node.childCount));
        static_cast<void>(
            codeValues_.TryResize(CodeIsLeaf(node.kind) ? codeValues_.Size() : childBase));
        if (!codeValues_.TryPushBack(value)) {
            outOfMemory_ = true;
        }
    }

    const FrontCodeValue result =
        !outOfMemory_ && codeValues_.Size() > valueBase ? codeValues_[valueBase] : FrontCodeValue{};
    static_cast<void>(codeWork_.TryResize(workBase));
    static_cast<void>(codeValues_.TryResize(valueBase));
    return result;
}

FrontCodeValue PlumeScriptTranslator::CodeCombine(FrontCodeContext& context, uint32 index,
                                                  Span<const FrontCodeValue> children) noexcept {
    const PlumeCodeNode& node = CodeNode(context, index);
    switch (node.kind) {
    case PlumeCodeNodeKind::IntLiteral:
        return CodeConstantInt(static_cast<int32>(node.literal));
    case PlumeCodeNodeKind::FloatLiteral: {
        const PlumeIrValue components[] = {builder_.Constant(PlumeIrType::Float, node.literal)};
        return CodeMake(FrontCodeType{PlumeIrType::Float, 1, 1}, components);
    }
    case PlumeCodeNodeKind::BoolLiteral: {
        const PlumeIrValue components[] = {builder_.ConstantBool(node.literal != 0)};
        return CodeMake(FrontCodeType{PlumeIrType::Bool, 1, 1}, components);
    }
    case PlumeCodeNodeKind::Name:
        return CodeName(context, node);
    case PlumeCodeNodeKind::Member:
        return CodeSwizzle(context, node, children[0]);
    case PlumeCodeNodeKind::Index:
        return CodeIndex(context, node, children[0], children[1]);
    case PlumeCodeNodeKind::Call:
        return CodeCall(context, node, children);
    case PlumeCodeNodeKind::Construct:
        return CodeConstruct(context, node, children);
    case PlumeCodeNodeKind::Cast:
        return CodeConvert(context, children[0], CodeTypeOfWord(node.text), node, true);
    case PlumeCodeNodeKind::Unary:
        return CodeUnary(context, node, children[0]);
    case PlumeCodeNodeKind::Binary:
        return CodeBinary(context, node, node.operation, children[0], children[1]);
    case PlumeCodeNodeKind::Conditional:
        return CodeConditional(context, node, children[0], children[1], children[2]);
    default:
        CodeReport(context, PlumeCompileMessageCode::InternalError, node);
        return FrontCodeValue{};
    }
}

FrontCodeValue PlumeScriptTranslator::CodeName(FrontCodeContext& context,
                                               const PlumeCodeNode& node) noexcept {
    // 점 없는 이름은 지역·값 핀이다(맵 이름은 점 경로 — CodeMapRead).
    const int32 found = CodeFindVariable(node.text);
    if (found < 0) {
        CodeReport(context, PlumeCompileMessageCode::CodeUnknownName, node);
        return FrontCodeValue{};
    }

    return codeVariables_[static_cast<usize>(found)].value;
}

FrontCodeValue PlumeScriptTranslator::CodeSwizzle(FrontCodeContext& context,
                                                  const PlumeCodeNode& at,
                                                  const FrontCodeValue& value) noexcept {
    if (value.IsError()) {
        return FrontCodeValue{};
    }

    uint8 picks[FrontCodeMaxComponents] = {};
    const uint32 count = CodeSwizzleIndices(context, at, value.type, picks);
    if (count == 0) {
        return FrontCodeValue{};
    }

    PlumeIrValue components[FrontCodeMaxComponents];
    for (uint32 index = 0; index < count; ++index) {
        components[index] = CodeComponent(value, picks[index]);
    }

    FrontCodeValue result = CodeMake(FrontCodeType{value.type.base, static_cast<uint8>(count), 1},
                                     Span<const PlumeIrValue>(components, count));
    // 상수 스칼라의 .x는 그 상수다.
    result.constant = value.constant && count == 1;
    result.constantValue = value.constantValue;
    return result;
}

uint32 PlumeScriptTranslator::CodeSwizzleIndices(FrontCodeContext& context, const PlumeCodeNode& at,
                                                 FrontCodeType type,
                                                 uint8 (&out)[FrontCodeMaxComponents]) noexcept {
    const StringView name = at.text;
    if (type.IsMatrix() || name.IsEmpty() || name.ByteCount() > CodeMaxSwizzle) {
        CodeReport(context, PlumeCompileMessageCode::CodeTypeMismatch, at);
        return 0;
    }

    bool position = false;
    bool color = false;
    for (usize index = 0; index < name.ByteCount(); ++index) {
        const int32 positionIndex = CodeSwizzleLetter(CodeSwizzlePosition, name.Data()[index]);
        const int32 colorIndex = CodeSwizzleLetter(CodeSwizzleColor, name.Data()[index]);
        if (positionIndex < 0 && colorIndex < 0) {
            // swizzle 꼴이 아닌 이름(a.foo)이다.
            CodeReport(context, PlumeCompileMessageCode::CodeTypeMismatch, at);
            return 0;
        }

        position = position || positionIndex >= 0;
        color = color || colorIndex >= 0;
        out[index] = static_cast<uint8>(positionIndex >= 0 ? positionIndex : colorIndex);
    }

    if (position && color) {
        CodeReport(context, PlumeCompileMessageCode::CodeSyntax, at);
        return 0;
    }

    for (usize index = 0; index < name.ByteCount(); ++index) {
        if (out[index] >= type.columns) {
            CodeReport(context, PlumeCompileMessageCode::CodeTypeMismatch, at);
            return 0;
        }
    }

    return static_cast<uint32>(name.ByteCount());
}

FrontCodeValue PlumeScriptTranslator::CodeIndex(FrontCodeContext& context, const PlumeCodeNode& at,
                                                const FrontCodeValue& value,
                                                const FrontCodeValue& index) noexcept {
    if (value.IsError() || index.IsError()) {
        return FrontCodeValue{};
    }

    uint8 picks[FrontCodeMaxComponents] = {};
    const uint32 count = CodeIndexIndices(context, at, value.type, index, picks);
    if (count == 0) {
        return FrontCodeValue{};
    }

    PlumeIrValue components[FrontCodeMaxComponents];
    for (uint32 component = 0; component < count; ++component) {
        components[component] = CodeComponent(value, picks[component]);
    }

    return CodeMake(FrontCodeType{value.type.base, static_cast<uint8>(count), 1},
                    Span<const PlumeIrValue>(components, count));
}

uint32 PlumeScriptTranslator::CodeIndexIndices(FrontCodeContext& context, const PlumeCodeNode& at,
                                               FrontCodeType type, const FrontCodeValue& index,
                                               uint8 (&out)[FrontCodeMaxComponents]) noexcept {
    // 스칼라는 index할 수 없고 index는 int 스칼라다(타입 결함). 그 가운데 상수 정수 식만
    // 받는다(실행 index는 VM에 없다 — CodeUnsupported).
    if (type.IsScalar() || index.type.base != PlumeIrType::Int || !index.type.IsScalar()) {
        CodeReport(context, PlumeCompileMessageCode::CodeTypeMismatch, at);
        return 0;
    }

    if (!index.constant) {
        CodeReport(context, PlumeCompileMessageCode::CodeUnsupported, at);
        return 0;
    }

    const int32 value = index.constantValue;
    if (type.IsMatrix()) {
        if (value < 0 || value >= CodeMatrixRows) {
            CodeReport(context, PlumeCompileMessageCode::CodeTypeMismatch, at);
            return 0;
        }

        for (uint32 column = 0; column < type.columns; ++column) {
            out[column] = static_cast<uint8>(static_cast<uint32>(value) * type.columns + column);
        }

        return type.columns;
    }

    if (type.IsScalar() || value < 0 || value >= type.columns) {
        CodeReport(context, PlumeCompileMessageCode::CodeTypeMismatch, at);
        return 0;
    }

    out[0] = static_cast<uint8>(value);
    return 1;
}

FrontCodeValue PlumeScriptTranslator::CodeConstruct(FrontCodeContext& context,
                                                    const PlumeCodeNode& at,
                                                    Span<const FrontCodeValue> arguments) noexcept {
    const FrontCodeType type = CodeTypeOfWord(at.text);
    uint32 total = 0;
    for (const FrontCodeValue& argument : arguments) {
        if (argument.IsError()) {
            return FrontCodeValue{};
        }

        total += argument.type.Count();
    }

    // 성분을 차례로 채운다(HLSL — 수가 정확히 맞아야 한다).
    if (!type.IsValid() || total != type.Count()) {
        CodeReport(context, PlumeCompileMessageCode::CodeArgumentMismatch, at);
        return FrontCodeValue{};
    }

    PlumeIrValue components[FrontCodeMaxComponents];
    uint32 next = 0;
    for (const FrontCodeValue& argument : arguments) {
        for (uint32 index = 0; index < argument.type.Count(); ++index) {
            components[next++] = CodeConvertBase(CodeComponent(argument, index), type.base);
        }
    }

    FrontCodeValue result = CodeMake(type, Span<const PlumeIrValue>(components, total));
    // int(상수 정수)는 그 상수다.
    if (type.base == PlumeIrType::Int && type.IsScalar() && arguments[0].constant) {
        result.constant = true;
        result.constantValue = arguments[0].constantValue;
    }

    return result;
}

} // namespace rocks::plume_compiler_detail

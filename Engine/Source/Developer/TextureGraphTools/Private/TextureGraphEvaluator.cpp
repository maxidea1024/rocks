#include "TextureGraphExpand.h"
#include "TextureGraphInterface.h"
#include "TextureGraphRun.h"
#include "TexturePinValueCodec.h"

#include <Core/Move.h>
#include <TextureGraphTools/TextureGraphEvaluator.h>

// 텍스처 그래프 계산의 겉이다(Docs/Design/TextureGraph.ko.md 6장).
namespace rocks::texturegraph {

namespace {

Result<void> FailEvaluation(TextureGraphProblem& problem, TextureGraphProblemKind kind,
                            Guid node = {}) noexcept {
    problem = {.kind = kind, .node = node};
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// 에셋 이름의 뒤에 붙일 수 있는 이름인지다.
bool IsOutputName(StringView name) noexcept {
    for (const char character : name) {
        const bool letter =
            (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
        if (!letter && character != '_' && (character < '0' || character > '9')) {
            return false;
        }
    }

    return !name.IsEmpty();
}

char LowerAscii(char character) noexcept {
    return character >= 'A' && character <= 'Z' ? static_cast<char>(character - 'A' + 'a')
                                                : character;
}

// 에셋 경로는 대소문자를 가리지 않으므로 이름도 그렇게 비교한다.
bool IsSameOutputName(StringView left, StringView right) noexcept {
    if (left.ByteCount() != right.ByteCount()) {
        return false;
    }

    for (usize at = 0; at < left.ByteCount(); ++at) {
        if (LowerAscii(left.Data()[at]) != LowerAscii(right.Data()[at])) {
            return false;
        }
    }

    return true;
}

uint32 OutputSizeOf(int64 value) noexcept {
    return value >= MinTextureOutputSize && value <= MaxTextureOutputSize
               ? static_cast<uint32>(value)
               : DefaultTextureOutputSize;
}

// 문서의 크기와 종류를 out에 읽는다. settings는 Output 노드나 Output Settings 노드이고 first는 그
// 노드의 Type 핀이다. 다음 두 핀은 Width와 Height다.
Result<void> ReadOutputSettings(Allocator& allocator, const TextureGraphCatalog& catalog,
                                const nodegraph::GraphNode& settings, usize first,
                                TextureGraphOutput& out) noexcept {
    auto kind = ReadTextureNodePin(allocator, catalog, settings, first);
    auto width = ReadTextureNodePin(allocator, catalog, settings, first + 1);
    auto height = ReadTextureNodePin(allocator, catalog, settings, first + 2);
    if (!kind || !width || !height) {
        return Result<void>::Failure(!kind    ? kind.Error()
                                     : !width ? width.Error()
                                              : height.Error());
    }

    out.kind = static_cast<TextureOutputKind>(kind.Value().enumValue);
    out.width = OutputSizeOf(width.Value().enumValue);
    out.height = OutputSizeOf(height.Value().enumValue);
    return Result<void>::Success();
}
static_assert(TextureOutputWidthPin == TextureOutputKindPin + 1 &&
              TextureOutputHeightPin == TextureOutputKindPin + 2 &&
              TextureSettingsWidthPin == TextureSettingsKindPin + 1 &&
              TextureSettingsHeightPin == TextureSettingsKindPin + 2);

// node의 pin 입력을 만드는 노드다. pin이 None이면 첫 입력이다. 없으면 null이다.
const nodegraph::GraphNode* FindSourceNode(const nodegraph::Graph& graph, Guid node,
                                           Name pin) noexcept {
    for (const nodegraph::GraphEdge& edge : graph.edges) {
        if (edge.toNode != node || (!pin.IsNone() && edge.toPin != pin)) {
            continue;
        }

        for (const nodegraph::GraphNode& each : graph.nodes) {
            if (each.id == edge.fromNode) {
                return &each;
            }
        }
    }

    return nullptr;
}

} // namespace

TextureGraphEvaluator::TextureGraphEvaluator(Allocator& allocator,
                                             const TextureGraphNodeRegistry& nodes) noexcept
    : allocator_(&allocator), nodes_(&nodes), flat_(allocator), calls_(allocator) {
}

Result<void> TextureGraphEvaluator::Open(const nodegraph::GraphDocument& document,
                                         TextureGraphProblem& problem) noexcept {
    problem = {};
    graph_ = nullptr;
    flat_ = nodegraph::Graph(*allocator_);
    calls_.Clear();
    auto main = OpenTextureGraph(*allocator_, *nodes_, document, flat_, problem);
    if (!main) {
        return Result<void>::Failure(main.Error());
    }

    auto expanded = ExpandTextureGraphCalls(*allocator_, *nodes_, loader_, *main.Value(), flat_,
                                            calls_, problem);
    if (!expanded) {
        return Result<void>::Failure(expanded.Error());
    }

    graph_ = expanded.Value() ? &flat_ : main.Value();
    return Result<void>::Success();
}

const nodegraph::GraphNode* TextureGraphEvaluator::FindSettings(Guid output) const noexcept {
    const Name pin =
        nodes_->Catalog().InputKey(nodes_->Catalog().OutputType(), TextureOutputSettingsPin);
    const nodegraph::GraphNode* node = FindSourceNode(*graph_, output, pin);
    // 재경유만으로 된 순환에서 끝나게 노드 수까지만 간다.
    for (usize step = 0; node != nullptr && step < graph_->nodes.Size(); ++step) {
        const TextureNodeType* type = nodes_->Catalog().Find(node->type);
        if (type != nullptr) {
            return type->op == TextureNodeOp::OutputSettings ? node : nullptr;
        }

        // 재경유의 입력은 하나다.
        node = FindSourceNode(*graph_, node->id, Name());
    }

    return nullptr;
}

Result<void> TextureGraphEvaluator::CollectOutputs(Array<TextureGraphOutput>& out,
                                                   TextureGraphProblem& problem) noexcept {
    problem = {};
    out.Clear();
    if (graph_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const TextureGraphCatalog& catalog = nodes_->Catalog();
    for (const nodegraph::GraphNode& node : graph_->nodes) {
        if (node.type != catalog.OutputType()) {
            continue;
        }

        TextureGraphOutput output(*allocator_);
        output.node = node.id;
        const nodegraph::GraphNode* shared = FindSettings(node.id);
        auto name = ReadTextureNodePin(*allocator_, catalog, node, TextureOutputNamePin);
        auto settings = ReadOutputSettings(
            *allocator_, catalog, shared != nullptr ? *shared : node,
            shared != nullptr ? TextureSettingsKindPin : TextureOutputKindPin, output);
        if (!name || !settings) {
            return FailEvaluation(problem, TextureGraphProblemKind::BadPinValue, node.id);
        }

        const StringView text = name.Value().text;
        if (!IsOutputName(text)) {
            return FailEvaluation(problem, TextureGraphProblemKind::BadOutputName, node.id);
        }

        for (const TextureGraphOutput& other : out) {
            if (IsSameOutputName(other.name.View(), text)) {
                return FailEvaluation(problem, TextureGraphProblemKind::DuplicateOutputName,
                                      node.id);
            }
        }

        if (auto assigned = output.name.TryAssign(text); !assigned) {
            return assigned;
        }

        if (auto added = out.TryPushBack(Move(output)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> TextureGraphEvaluator::Evaluate(Guid node, usize output, uint32 width, uint32 height,
                                             TextureImage& out,
                                             TextureGraphProblem& problem) noexcept {
    problem = {};
    if (graph_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (width == 0 || height == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const TextureRowRunner rows(scheduler_, *allocator_);
    const TextureGraphRun::Settings settings{.graph = *graph_,
                                             .nodes = *nodes_,
                                             .loader = loader_,
                                             .rows = rows,
                                             .width = width,
                                             .height = height};
    TextureGraphRun run(*allocator_, settings, problem);
    const TextureGraphCallTarget target = calls_.Resolve(node, output);
    return Report(run.Run(target.node, target.output, out), problem);
}

Result<void> TextureGraphEvaluator::Record(Guid node, usize output, uint32 width, uint32 height,
                                           TextureGraphProgram& out,
                                           TextureGraphProblem& problem) noexcept {
    problem = {};
    out.passes.Clear();
    out.images.Clear();
    if (graph_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (width == 0 || height == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const TextureRowRunner rows(scheduler_, *allocator_);
    const TextureGraphRun::Settings settings{.graph = *graph_,
                                             .nodes = *nodes_,
                                             .loader = loader_,
                                             .rows = rows,
                                             .width = width,
                                             .height = height};
    TextureGraphRun run(*allocator_, settings, problem);
    const TextureGraphCallTarget target = calls_.Resolve(node, output);
    return Report(run.Record(target.node, target.output, out), problem);
}

Result<void> TextureGraphEvaluator::Sign(Guid node, uint64& out,
                                         TextureGraphProblem& problem) noexcept {
    problem = {};
    if (graph_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const TextureRowRunner rows(nullptr, *allocator_);
    const TextureGraphRun::Settings settings{.graph = *graph_,
                                             .nodes = *nodes_,
                                             .loader = nullptr,
                                             .rows = rows,
                                             .width = 1,
                                             .height = 1};
    TextureGraphRun run(*allocator_, settings, problem);
    // 부르는 노드는 출력마다 다른 노드가 되므로 모두 섞는다.
    const usize outputs = calls_.OutputCount(node);
    if (outputs == 0) {
        return Report(run.Sign(node, out), problem);
    }

    out = 0;
    for (usize at = 0; at < outputs; ++at) {
        TextureGraphRun each(*allocator_, settings, problem);
        uint64 signature = 0;
        if (auto signedOutput = each.Sign(calls_.Resolve(node, at).node, signature);
            !signedOutput) {
            return Report(Move(signedOutput), problem);
        }

        out = MixTextureSignature(out, signature);
    }

    return Result<void>::Success();
}

Result<void> TextureGraphEvaluator::Report(Result<void>&& done,
                                           TextureGraphProblem& problem) const noexcept {
    if (!done) {
        problem.node = calls_.OwnerOf(problem.node);
    }

    return Move(done);
}

} // namespace rocks::texturegraph

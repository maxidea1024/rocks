#include "TextureGraphRun.h"
#include "TexturePinValueCodec.h"

#include <Core/Move.h>
#include <NodeGraph/GraphFlatten.h>
#include <NodeGraph/GraphPinValue.h>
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

// Output 노드의 pin 값을 읽는다. text는 node의 저장 값이나 표를 가리킨다.
Result<nodegraph::GraphPinValue> ReadOutputPin(Allocator& allocator,
                                               const TextureGraphCatalog& catalog,
                                               const nodegraph::GraphNode& node,
                                               usize pin) noexcept {
    using Read = Result<nodegraph::GraphPinValue>;
    const Name key = catalog.InputKey(node.type, pin);
    const TextureNodePin& description = *catalog.FindInput(node.type, key);
    nodegraph::GraphPinValue value = DefaultTexturePinValue(description);
    const nodegraph::PinValueEntry* stored = nodegraph::FindInputDefault(node, key);
    if (stored == nullptr) {
        return Read::Success(value);
    }

    auto read = ReadTexturePinValue(allocator, description.type, stored->value.bytes.View(), value);
    return read ? Read::Success(value) : Read::Failure(read.Error());
}

} // namespace

TextureGraphEvaluator::TextureGraphEvaluator(Allocator& allocator,
                                             const TextureGraphNodeRegistry& nodes) noexcept
    : allocator_(&allocator), nodes_(&nodes), flat_(allocator) {
}

Result<void> TextureGraphEvaluator::Open(const nodegraph::GraphDocument& document,
                                         TextureGraphProblem& problem) noexcept {
    problem = {};
    graph_ = nullptr;
    flat_ = nodegraph::Graph(*allocator_);
    const nodegraph::Graph* main = nullptr;
    for (const nodegraph::Graph& graph : document.graphs) {
        main = graph.id == document.mainGraph ? &graph : main;
    }

    if (main == nullptr || document.domain != nodes_->Catalog().Domain()) {
        return FailEvaluation(problem, TextureGraphProblemKind::BadDocument);
    }

    nodegraph::FlattenProblem flatten;
    Array<nodegraph::FlattenedNodeOwner> owners(*allocator_);
    auto flattened =
        nodegraph::FlattenCollapsedGraphs(document, *main, nodes_->Names(), flat_, owners, flatten);
    if (!flattened) {
        return Result<void>::Failure(flattened.Error());
    }

    if (flatten.kind != nodegraph::FlattenProblemKind::None) {
        return FailEvaluation(problem, TextureGraphProblemKind::BadCollapsedNode, flatten.node);
    }

    graph_ = flattened.Value() ? &flat_ : main;
    return Result<void>::Success();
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

        auto name = ReadOutputPin(*allocator_, catalog, node, TextureOutputNamePin);
        auto kind = ReadOutputPin(*allocator_, catalog, node, TextureOutputKindPin);
        auto width = ReadOutputPin(*allocator_, catalog, node, TextureOutputWidthPin);
        auto height = ReadOutputPin(*allocator_, catalog, node, TextureOutputHeightPin);
        if (!name || !kind || !width || !height) {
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

        TextureGraphOutput output(*allocator_);
        output.node = node.id;
        output.kind = static_cast<TextureOutputKind>(kind.Value().enumValue);
        output.width = OutputSizeOf(width.Value().enumValue);
        output.height = OutputSizeOf(height.Value().enumValue);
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
    return run.Run(node, output, out);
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
    return run.Record(node, output, out);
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
    return run.Sign(node, out);
}

} // namespace rocks::texturegraph

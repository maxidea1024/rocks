#include "TextureGraphRun.h"

#include "Nodes/TextureNodeKernels.h"
#include "TexturePinValueCodec.h"

#include <Core/Hash/Fnv1a.h>
#include <Core/Move.h>
#include <NodeGraph/GraphPinValue.h>

// 그래프 한 번의 계산이다(Docs/Design/TextureGraph.ko.md 6.1절).
namespace rocks::texturegraph {

namespace {

// 그림 하나를 잇는 값으로 읽는다. 핀의 성분 순서와 채널 순서가 같다.
void SetConnectedValue(const LinearColor& color, nodegraph::GraphPinValue& out) noexcept {
    out.components[0] = static_cast<double>(color.r);
    out.components[1] = static_cast<double>(color.g);
    out.components[2] = static_cast<double>(color.b);
    out.components[3] = static_cast<double>(color.a);
}

LinearColor ColorOfValue(const nodegraph::GraphPinValue& value) noexcept {
    return LinearColor(
        static_cast<float>(value.components[0]), static_cast<float>(value.components[1]),
        static_cast<float>(value.components[2]), static_cast<float>(value.components[3]));
}

uint64 HashBytes(Span<const uint8> bytes) noexcept {
    return Fnv1a64(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));
}

bool AcceptsConnection(TexturePinType type) noexcept {
    return type == TexturePinType::Image || type == TexturePinType::Float ||
           type == TexturePinType::Color || type == TexturePinType::Vector2;
}

} // namespace

TextureGraphRun::TextureGraphRun(Allocator& allocator, const Settings& settings,
                                 TextureGraphProblem& problem) noexcept
    : allocator_(allocator), settings_(settings), problem_(problem), nodes_(allocator),
      order_(allocator) {
}

Result<void> TextureGraphRun::Fail(TextureGraphProblemKind kind, Guid node) noexcept {
    problem_ = {.kind = kind, .node = node};
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> TextureGraphRun::IndexNodes() noexcept {
    const Array<nodegraph::GraphNode>& nodes = settings_.graph.nodes;
    if (auto reserved = nodes_.TryReserve(nodes.Size()); !reserved) {
        return reserved;
    }

    for (const nodegraph::GraphNode& node : nodes) {
        auto added = nodes_.TryEmplaceBack(allocator_);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        added.Value()->node = &node;
        added.Value()->type = settings_.nodes.Catalog().Find(node.type);
    }

    return Result<void>::Success();
}

usize TextureGraphRun::FindNode(Guid id) const noexcept {
    for (usize at = 0; at < nodes_.Size(); ++at) {
        if (nodes_[at].node->id == id) {
            return at;
        }
    }

    return IndexNone;
}

const nodegraph::GraphEdge* TextureGraphRun::FindEdge(Guid node, Name pin) const noexcept {
    for (const nodegraph::GraphEdge& edge : settings_.graph.edges) {
        if (edge.toNode == node && edge.toPin == pin) {
            return &edge;
        }
    }

    return nullptr;
}

const nodegraph::GraphEdge* TextureGraphRun::FindFirstEdge(Guid node) const noexcept {
    for (const nodegraph::GraphEdge& edge : settings_.graph.edges) {
        if (edge.toNode == node) {
            return &edge;
        }
    }

    return nullptr;
}

Result<TextureGraphRun::Source> TextureGraphRun::Follow(const nodegraph::GraphEdge* edge) noexcept {
    using Found = Result<Source>;
    // 재경유만으로 된 순환에서 끝나게 노드 수까지만 간다.
    for (usize step = 0; step <= nodes_.Size(); ++step) {
        if (edge == nullptr) {
            return Found::Success(Source{});
        }

        const usize index = FindNode(edge->fromNode);
        if (index == IndexNone) {
            return Found::Failure(Fail(TextureGraphProblemKind::UnknownNode, edge->toNode).Error());
        }

        const NodeState& state = nodes_[index];
        if (state.type != nullptr) {
            const usize output =
                settings_.nodes.Catalog().FindOutputIndex(state.node->type, edge->fromPin);
            if (output == IndexNone) {
                return Found::Failure(
                    Fail(TextureGraphProblemKind::MissingPin, state.node->id).Error());
            }

            return Found::Success(Source{index, output});
        }

        if (!settings_.nodes.Registry().IsReroute(state.node->type)) {
            return Found::Failure(
                Fail(TextureGraphProblemKind::UnknownNode, state.node->id).Error());
        }

        // 재경유의 입력은 하나다.
        edge = FindFirstEdge(state.node->id);
    }

    return Found::Failure(Fail(TextureGraphProblemKind::Cycle, Guid{}).Error());
}

Result<TextureGraphRun::Source> TextureGraphRun::FindSource(const NodeState& state,
                                                            usize pin) noexcept {
    return Follow(
        FindEdge(state.node->id, settings_.nodes.Catalog().InputKey(state.node->type, pin)));
}

Result<bool> TextureGraphRun::OpenInputs(const NodeState& state, Array<usize>& stack) noexcept {
    using Opened = Result<bool>;
    for (usize pin = 0; pin < state.type->inputs.Size(); ++pin) {
        auto source = FindSource(state, pin);
        if (!source) {
            return Opened::Failure(source.Error());
        }

        if (source.Value().node == IndexNone) {
            continue;
        }

        const NodeState& input = nodes_[source.Value().node];
        if (input.visit == Visit::Open) {
            return Opened::Failure(Fail(TextureGraphProblemKind::Cycle, input.node->id).Error());
        }

        if (input.visit == Visit::New) {
            auto pushed = stack.TryPushBack(source.Value().node);
            return pushed ? Opened::Success(true) : Opened::Failure(pushed.Error());
        }
    }

    return Opened::Success(false);
}

Result<void> TextureGraphRun::Order(usize target) noexcept {
    // 깊은 그래프에서 호출 스택이 넘치지 않게 쌓기를 직접 한다.
    Array<usize> stack(allocator_);
    if (auto pushed = stack.TryPushBack(target); !pushed) {
        return pushed;
    }

    while (!stack.IsEmpty()) {
        const usize index = stack.Last();
        nodes_[index].visit = Visit::Open;
        auto opened = OpenInputs(nodes_[index], stack);
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        if (opened.Value()) {
            continue;
        }

        nodes_[index].visit = Visit::Done;
        (void)stack.TryPopBack();
        if (auto added = order_.TryPushBack(index); !added) {
            return added;
        }

        for (usize pin = 0; pin < nodes_[index].type->inputs.Size(); ++pin) {
            if (auto source = FindSource(nodes_[index], pin);
                source && source.Value().node != IndexNone) {
                ++nodes_[source.Value().node].readers;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> TextureGraphRun::ReadConnectedPin(const NodeState& state, usize pin, Source source,
                                               TextureNodeCall& call) noexcept {
    const TexturePinType type = state.type->inputs[pin].type;
    if (!AcceptsConnection(type)) {
        return Fail(TextureGraphProblemKind::NotConnectable, state.node->id);
    }

    const TextureImage& image = nodes_[source.node].results[source.output];
    if (type == TexturePinType::Image) {
        call.images[pin] = &image;
        return Result<void>::Success();
    }

    if (!image.IsConstant()) {
        return Fail(TextureGraphProblemKind::NeedsSingleValue, state.node->id);
    }

    call.values[pin].kind = TexturePinValueKind(type);
    SetConnectedValue(image.At(0, 0), call.values[pin]);
    return Result<void>::Success();
}

Result<void> TextureGraphRun::ReadPin(const NodeState& state, usize pin, TextureNodeCall& call,
                                      TextureImage& constant) noexcept {
    auto source = FindSource(state, pin);
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    if (source.Value().node != IndexNone) {
        return ReadConnectedPin(state, pin, source.Value(), call);
    }

    const TextureNodePin& description = state.type->inputs[pin];
    nodegraph::GraphPinValue& value = call.values[pin];
    value = DefaultTexturePinValue(description);
    const Name key = settings_.nodes.Catalog().InputKey(state.node->type, pin);
    if (const nodegraph::PinValueEntry* stored = nodegraph::FindInputDefault(*state.node, key);
        stored != nullptr) {
        auto read =
            ReadTexturePinValue(allocator_, description.type, stored->value.bytes.View(), value);
        if (!read) {
            return read.Error() == ErrorCode::OutOfMemory
                       ? Result<void>::Failure(read.Error())
                       : Fail(TextureGraphProblemKind::BadPinValue, state.node->id);
        }
    }

    if (description.type != TexturePinType::Image) {
        return Result<void>::Success();
    }

    call.images[pin] = &constant;
    return constant.TrySetConstant(ColorOfValue(value));
}

Result<void> TextureGraphRun::LoadTexture(const NodeState& state, TextureNodeCall& call,
                                          TextureImage& texture) noexcept {
    const AssetId asset{call.values[0].asset};
    if (asset.IsNull()) {
        return Result<void>::Success();
    }

    const bool isMaterial = call.op != TextureNodeOp::Texture;
    Result<void> loaded = Result<void>::Failure(ErrorCode::NotFound);
    if (settings_.loader != nullptr && isMaterial) {
        const bool isFunction = call.op == TextureNodeOp::MaterialFunction;
        TextureMaterialRequest request{
            .asset = asset, .isFunction = isFunction, .width = call.width, .height = call.height};
        if (isFunction) {
            const int64 output = call.values[TextureMaterialSelectPin].integer;
            request.output = output > 0 ? static_cast<uint32>(output) : 0;
        } else {
            request.attribute = call.Choice<TextureMaterialAttribute>(TextureMaterialSelectPin);
        }

        loaded = settings_.loader->LoadMaterial(request, texture);
    } else if (settings_.loader != nullptr) {
        loaded = settings_.loader->LoadTexture(asset, texture);
    }

    if (!loaded) {
        if (loaded.Error() == ErrorCode::OutOfMemory) {
            return loaded;
        }

        return Fail(!isMaterial ? TextureGraphProblemKind::TextureNotLoaded
                    : loaded.Error() == ErrorCode::NotReady
                        ? TextureGraphProblemKind::MaterialNotReady
                        : TextureGraphProblemKind::MaterialNotLoaded,
                    state.node->id);
    }

    call.texture = &texture;
    return Result<void>::Success();
}

void TextureGraphRun::ReleaseInputs(const NodeState& state) noexcept {
    for (usize pin = 0; pin < state.type->inputs.Size(); ++pin) {
        auto source = FindSource(state, pin);
        if (!source || source.Value().node == IndexNone) {
            continue;
        }

        NodeState& input = nodes_[source.Value().node];
        if (--input.readers == 0) {
            for (TextureImage& image : input.results) {
                image.Reset();
            }
        }
    }
}

Result<void> TextureGraphRun::RecordNode(NodeState& state, const TextureNodeCall& call) noexcept {
    // 입력을 그대로 내는 노드는 입력을 만든 계산이 곧 결과다.
    if (call.op == TextureNodeOp::InputImage && !call.images[0]->IsConstant()) {
        auto source = FindSource(state, TextureInputDefaultPin);
        if (!source) {
            return Result<void>::Failure(source.Error());
        }

        state.passes[0] = nodes_[source.Value().node].passes[source.Value().output];
        return Result<void>::Success();
    }

    if (!IsTextureAssetNode(call.op) && !TextureProgramBuilder::IsConstantResult(call)) {
        usize sources[MaxTextureNodeInputs];
        for (usize pin = 0; pin < MaxTextureNodeInputs; ++pin) {
            sources[pin] = IndexNone;
            if (call.images[pin] == nullptr || call.images[pin]->IsConstant()) {
                continue;
            }

            auto source = FindSource(state, pin);
            if (!source) {
                return Result<void>::Failure(source.Error());
            }

            sources[pin] = nodes_[source.Value().node].passes[source.Value().output];
        }

        return builder_->Add(call, sources, state.passes);
    }

    // 자리만 옮기는 노드는 둘째 그림이 비어 있을 수 있다. 첫 그림이 색 하나라 그 색이 결과다.
    if (TextureProgramBuilder::KeepsConstantImage(call.op)) {
        return state.results[0].TrySetConstant(call.images[0]->At(0, 0));
    }

    if (auto computed = RunTextureNode(call, state.results); !computed) {
        return computed;
    }

    for (usize at = 0; at < MaxTextureNodeOutputs; ++at) {
        TextureImage& image = state.results[at];
        if (image.IsEmpty() || image.IsConstant()) {
            continue;
        }

        auto added = builder_->AddImage(Move(image));
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        state.passes[at] = added.Value();
        image.Reset();
    }

    return Result<void>::Success();
}

Result<void> TextureGraphRun::Compute(usize index) noexcept {
    NodeState& state = nodes_[index];
    TextureNodeCall call;
    call.op = state.type->op;
    call.width = settings_.width;
    call.height = settings_.height;
    call.rows = &settings_.rows;
    call.allocator = &allocator_;
    // 잇지 않은 Image 핀의 색이다.
    Array<TextureImage> constants(allocator_);
    if (auto reserved = constants.TryReserve(MaxTextureNodeInputs); !reserved) {
        return reserved;
    }

    for (usize pin = 0; pin < state.type->inputs.Size(); ++pin) {
        auto constant = constants.TryEmplaceBack(allocator_);
        if (!constant) {
            return Result<void>::Failure(constant.Error());
        }

        if (auto read = ReadPin(state, pin, call, *constant.Value()); !read) {
            return read;
        }
    }

    TextureImage texture(allocator_);
    if (IsTextureAssetNode(call.op)) {
        if (auto loaded = LoadTexture(state, call, texture); !loaded) {
            return loaded;
        }
    }

    auto computed =
        builder_ != nullptr ? RecordNode(state, call) : RunTextureNode(call, state.results);
    if (!computed) {
        return computed;
    }

    ReleaseInputs(state);
    return Result<void>::Success();
}

Result<TextureGraphRun::Source> TextureGraphRun::Prepare(Guid node, usize output,
                                                         TextureImage& constant) noexcept {
    using Prepared = Result<Source>;
    if (auto indexed = IndexNodes(); !indexed) {
        return Prepared::Failure(indexed.Error());
    }

    Source target{FindNode(node), output};
    if (target.node == IndexNone) {
        return Prepared::Failure(ErrorCode::NotFound);
    }

    const NodeState& state = nodes_[target.node];
    if (state.type == nullptr) {
        // 재경유는 이은 출력을 보인다.
        if (!settings_.nodes.Registry().IsReroute(state.node->type)) {
            return Prepared::Failure(Fail(TextureGraphProblemKind::UnknownNode, node).Error());
        }

        auto source = Follow(FindFirstEdge(node));
        if (!source) {
            return Prepared::Failure(source.Error());
        }

        if (source.Value().node == IndexNone) {
            auto black = constant.TrySetConstant(LinearColor::Black());
            return black ? Prepared::Success(Source{}) : Prepared::Failure(black.Error());
        }

        target = source.Value();
    } else if (state.type->op == TextureNodeOp::Output) {
        auto source = FindSource(state, TextureOutputImagePin);
        if (!source) {
            return Prepared::Failure(source.Error());
        }

        if (source.Value().node == IndexNone) {
            TextureNodeCall call;
            auto read = ReadPin(state, TextureOutputImagePin, call, constant);
            return read ? Prepared::Success(Source{}) : Prepared::Failure(read.Error());
        }

        target = source.Value();
    } else if (state.type->op == TextureNodeOp::Graph) {
        // 펼치지 않은 것은 부를 그래프를 고르지 않은 노드다.
        auto black = constant.TrySetConstant(LinearColor::Black());
        return black ? Prepared::Success(Source{}) : Prepared::Failure(black.Error());
    } else if (output >= state.type->outputs.Size()) {
        return Prepared::Failure(ErrorCode::NotFound);
    }

    if (auto ordered = Order(target.node); !ordered) {
        return Prepared::Failure(ordered.Error());
    }

    return Prepared::Success(target);
}

Result<void> TextureGraphRun::Run(Guid node, usize output, TextureImage& out) noexcept {
    auto target = Prepare(node, output, out);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    if (target.Value().node == IndexNone) {
        return Result<void>::Success();
    }

    for (const usize index : order_) {
        if (auto computed = Compute(index); !computed) {
            return computed;
        }
    }

    out = Move(nodes_[target.Value().node].results[target.Value().output]);
    return Result<void>::Success();
}

Result<void> TextureGraphRun::Record(Guid node, usize output, TextureGraphProgram& out) noexcept {
    out.width = settings_.width;
    out.height = settings_.height;
    TextureImage constant(allocator_);
    auto target = Prepare(node, output, constant);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    if (target.Value().node == IndexNone) {
        out.color = constant.At(0, 0);
        return Result<void>::Success();
    }

    TextureProgramBuilder builder(out);
    builder_ = &builder;
    Result<void> computed = Result<void>::Success();
    for (usize at = 0; at < order_.Size() && computed; ++at) {
        computed = Compute(order_[at]);
    }

    builder_ = nullptr;
    if (!computed) {
        return computed;
    }

    const NodeState& state = nodes_[target.Value().node];
    const usize pass = state.passes[target.Value().output];
    if (pass != IndexNone) {
        return builder.Finish(pass);
    }

    out.color = state.results[target.Value().output].At(0, 0);
    out.passes.Clear();
    out.images.Clear();
    return Result<void>::Success();
}

Result<uint64> TextureGraphRun::SignNode(const NodeState& state) noexcept {
    using Signed = Result<uint64>;
    uint64 signature = Fnv1a64(state.type->type);
    for (usize pin = 0; pin < state.type->inputs.Size(); ++pin) {
        auto source = FindSource(state, pin);
        if (!source) {
            return Signed::Failure(source.Error());
        }

        // 이은 입력과 저장 값과 기본값이 서로 섞이지 않게 앞에 표시를 둔다.
        if (source.Value().node != IndexNone) {
            signature = MixTextureSignature(signature, source.Value().output + 1);
            signature = MixTextureSignature(signature, nodes_[source.Value().node].signature);
            continue;
        }

        signature = MixTextureSignature(signature, 0);
        const Name key = settings_.nodes.Catalog().InputKey(state.node->type, pin);
        const nodegraph::PinValueEntry* stored = nodegraph::FindInputDefault(*state.node, key);
        signature = MixTextureSignature(
            signature, stored != nullptr ? HashBytes(stored->value.bytes.View()) : uint64{0});
    }

    return Signed::Success(signature);
}

Result<void> TextureGraphRun::Sign(Guid node, uint64& out) noexcept {
    if (auto indexed = IndexNodes(); !indexed) {
        return indexed;
    }

    Source target{FindNode(node), 0};
    if (target.node == IndexNone) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const NodeState& state = nodes_[target.node];
    if (state.type == nullptr) {
        if (!settings_.nodes.Registry().IsReroute(state.node->type)) {
            return Fail(TextureGraphProblemKind::UnknownNode, node);
        }

        auto source = Follow(FindFirstEdge(node));
        if (!source) {
            return Result<void>::Failure(source.Error());
        }

        target = source.Value();
        if (target.node == IndexNone) {
            out = 0;
            return Result<void>::Success();
        }
    }

    if (auto ordered = Order(target.node); !ordered) {
        return ordered;
    }

    for (const usize index : order_) {
        auto signature = SignNode(nodes_[index]);
        if (!signature) {
            return Result<void>::Failure(signature.Error());
        }

        nodes_[index].signature = signature.Value();
    }

    out = MixTextureSignature(nodes_[target.node].signature, target.output);
    return Result<void>::Success();
}

} // namespace rocks::texturegraph

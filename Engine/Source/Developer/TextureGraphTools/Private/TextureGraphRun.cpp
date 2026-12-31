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

// 지문에 값 하나를 섞는다(FNV-1a의 64비트 단위다).
constexpr uint64 MixSignature(uint64 signature, uint64 value) noexcept {
    constexpr uint64 Prime = 0x100000001B3ull;
    constexpr uint32 Fold = 32;
    const uint64 mixed = (signature ^ value) * Prime;
    return mixed ^ (mixed >> Fold);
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

    const Result<void> loaded = settings_.loader != nullptr
                                    ? settings_.loader->LoadTexture(asset, texture)
                                    : Result<void>::Failure(ErrorCode::NotFound);
    if (!loaded) {
        return loaded.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(loaded.Error())
                   : Fail(TextureGraphProblemKind::TextureNotLoaded, state.node->id);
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
    if (call.op == TextureNodeOp::Texture) {
        if (auto loaded = LoadTexture(state, call, texture); !loaded) {
            return loaded;
        }
    }

    if (auto computed = RunTextureNode(call, state.results); !computed) {
        return computed;
    }

    ReleaseInputs(state);
    return Result<void>::Success();
}

Result<void> TextureGraphRun::Run(Guid node, usize output, TextureImage& out) noexcept {
    if (auto indexed = IndexNodes(); !indexed) {
        return indexed;
    }

    Source target{FindNode(node), output};
    if (target.node == IndexNone) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const NodeState& state = nodes_[target.node];
    if (state.type == nullptr) {
        // 재경유는 이은 출력을 보인다.
        if (!settings_.nodes.Registry().IsReroute(state.node->type)) {
            return Fail(TextureGraphProblemKind::UnknownNode, node);
        }

        auto source = Follow(FindFirstEdge(node));
        if (!source) {
            return Result<void>::Failure(source.Error());
        }

        if (source.Value().node == IndexNone) {
            return out.TrySetConstant(LinearColor::Black());
        }

        target = source.Value();
    } else if (state.type->op == TextureNodeOp::Output) {
        auto source = FindSource(state, TextureOutputImagePin);
        if (!source) {
            return Result<void>::Failure(source.Error());
        }

        if (source.Value().node == IndexNone) {
            TextureNodeCall call;
            return ReadPin(state, TextureOutputImagePin, call, out);
        }

        target = source.Value();
    } else if (output >= state.type->outputs.Size()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto ordered = Order(target.node); !ordered) {
        return ordered;
    }

    for (const usize index : order_) {
        if (auto computed = Compute(index); !computed) {
            return computed;
        }
    }

    out = Move(nodes_[target.node].results[target.output]);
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
            signature = MixSignature(signature, source.Value().output + 1);
            signature = MixSignature(signature, nodes_[source.Value().node].signature);
            continue;
        }

        signature = MixSignature(signature, 0);
        const Name key = settings_.nodes.Catalog().InputKey(state.node->type, pin);
        const nodegraph::PinValueEntry* stored = nodegraph::FindInputDefault(*state.node, key);
        signature = MixSignature(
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

    out = MixSignature(nodes_[target.node].signature, target.output);
    return Result<void>::Success();
}

} // namespace rocks::texturegraph

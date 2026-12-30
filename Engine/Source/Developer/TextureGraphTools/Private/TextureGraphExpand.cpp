#include "TextureGraphExpand.h"

#include "TextureGraphInterface.h"

#include <ContentHashing/DeriveGuid.h>
#include <Core/Move.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/GraphPinValue.h>
#include <TextureGraphTools/TextureGraphCall.h>

// 부르는 노드를 펴는 계산이다(Docs/Design/TextureGraph.ko.md 6.1절).
namespace rocks::texturegraph {

namespace {

constexpr StringView CalledNodeDomain = "rocks.texture-graph-called-node";

class TextureGraphExpander {
public:
    struct Sources {
        Allocator& allocator;
        const TextureGraphNodeRegistry& nodes;
        TextureImageLoader* loader;
        TextureGraphCallMap& calls;
        TextureGraphProblem& problem;
    };

    TextureGraphExpander(const Sources& sources, nodegraph::Graph& graph) noexcept
        : sources_(sources), graph_(graph), frames_(sources.allocator),
          frameOf_(sources.allocator) {
    }

    Result<void> Run() noexcept {
        auto type = sources_.nodes.Names().TryIntern(PassNodeName);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        passType_ = type.Value();
        passInput_ = sources_.nodes.Catalog().InputKey(passType_, TextureInputDefaultPin);
        auto output = sources_.nodes.Names().TryIntern(PassOutputName);
        if (!output) {
            return Result<void>::Failure(output.Error());
        }

        passOutput_ = output.Value();
        for (usize at = 0; at < graph_.nodes.Size(); ++at) {
            if (auto added = frameOf_.TryPushBack(IndexNone); !added) {
                return added;
            }
        }

        // 편 노드도 뒤에 붙으므로 안에서 다시 부르는 노드도 차례가 온다.
        for (usize at = 0; at < graph_.nodes.Size(); ++at) {
            if (auto expanded = ExpandNode(at); !expanded) {
                return expanded;
            }
        }

        return Result<void>::Success();
    }

private:
    // Output 노드 자리에 두는, 그림을 그대로 내는 노드다.
    static constexpr StringView PassNodeName = "Texture.InputImage";
    static constexpr StringView PassOutputName = "Output";

    // 부른 그래프 하나다.
    struct Frame {
        AssetId asset{};
        usize parent = IndexNone;
        // 문서에 있는 부르는 노드다.
        Guid owner{};
    };

    Result<void> Fail(TextureGraphProblemKind kind, Guid node) noexcept {
        sources_.problem = {.kind = kind, .node = sources_.calls.OwnerOf(node)};
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Result<void> ExpandNode(usize index) noexcept {
        auto asset = ReadTextureGraphCall(sources_.allocator, sources_.nodes, graph_.nodes[index]);
        if (!asset) {
            return Result<void>::Failure(asset.Error());
        }

        if (asset.Value().IsNull()) {
            return Result<void>::Success();
        }

        const Guid call = graph_.nodes[index].id;
        const usize parent = frameOf_[index];
        for (usize at = parent; at != IndexNone; at = frames_[at].parent) {
            if (frames_[at].asset == asset.Value()) {
                return Fail(TextureGraphProblemKind::GraphCallsItself, call);
            }
        }

        auto document = sources_.loader != nullptr
                            ? sources_.loader->LoadGraph(asset.Value())
                            : Result<const nodegraph::GraphDocument*>::Failure(ErrorCode::NotFound);
        if (!document) {
            return document.Error() == ErrorCode::OutOfMemory
                       ? Result<void>::Failure(document.Error())
                       : Fail(TextureGraphProblemKind::GraphNotLoaded, call);
        }

        nodegraph::Graph flat(sources_.allocator);
        TextureGraphProblem inner;
        auto called =
            OpenTextureGraph(sources_.allocator, sources_.nodes, *document.Value(), flat, inner);
        if (!called) {
            return called.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(called.Error())
                                                            : Fail(inner.kind, call);
        }

        if (graph_.nodes.Size() + called.Value()->nodes.Size() > nodegraph::MaxGraphNodes) {
            return Fail(TextureGraphProblemKind::TooManyNodes, call);
        }

        const Frame frame{.asset = asset.Value(),
                          .parent = parent,
                          .owner = parent == IndexNone ? call : frames_[parent].owner};
        if (auto added = frames_.TryPushBack(frame); !added) {
            return added;
        }

        return Splice(index, *called.Value());
    }

    Guid CalledId(Guid call, Guid node) const noexcept {
        return DeriveGuid(CalledNodeDomain, call, node);
    }

    // called의 노드와 간선을 부르는 노드 index의 자리에 잇는다.
    Result<void> Splice(usize index, const nodegraph::Graph& called) noexcept {
        const Guid call = graph_.nodes[index].id;
        const usize first = graph_.nodes.Size();
        if (auto added = AddNodes(call, called); !added) {
            return added;
        }

        Array<TextureGraphInterfacePin> pins(sources_.allocator);
        if (auto collected =
                CollectTextureGraphInterface(sources_.allocator, sources_.nodes, called, pins);
            !collected) {
            return collected;
        }

        const usize outerEdges = graph_.edges.Size();
        if (auto added = AddEdges(call, called); !added) {
            return added;
        }

        for (const TextureGraphInterfacePin& pin : pins) {
            auto joined = pin.output ? JoinOutput(call, pin, first, outerEdges)
                                     : JoinInput(index, pin, first, outerEdges);
            if (!joined) {
                return joined;
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddNodes(Guid call, const nodegraph::Graph& called) noexcept {
        const usize frame = frames_.Size() - 1;
        for (const nodegraph::GraphNode& source : called.nodes) {
            nodegraph::GraphNode node(sources_.allocator);
            if (auto cloned = nodegraph::CloneGraphNode(source, node); !cloned) {
                return cloned;
            }

            node.id = CalledId(call, source.id);
            if (auto owned = sources_.calls.owners.TryPushBack(
                    TextureGraphCallMap::Owner{.node = node.id, .call = frames_[frame].owner});
                !owned) {
                return owned;
            }

            if (auto added = graph_.nodes.TryPushBack(Move(node)); !added) {
                return added;
            }

            if (auto added = frameOf_.TryPushBack(frame); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddEdges(Guid call, const nodegraph::Graph& called) noexcept {
        for (nodegraph::GraphEdge edge : called.edges) {
            edge.fromNode = CalledId(call, edge.fromNode);
            edge.toNode = CalledId(call, edge.toNode);
            if (auto added = graph_.edges.TryPushBack(edge); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 부르는 노드가 pin에 이은 것이나 고친 값을 입력 노드의 Default 핀에 준다.
    Result<void> JoinInput(usize index, const TextureGraphInterfacePin& pin, usize first,
                           usize outerEdges) noexcept {
        nodegraph::GraphNode& node = graph_.nodes[first + pin.node];
        const Name key = sources_.nodes.Catalog().InputKey(node.type, TextureInputDefaultPin);
        const Guid call = graph_.nodes[index].id;
        for (usize at = 0; at < outerEdges; ++at) {
            nodegraph::GraphEdge edge = graph_.edges[at];
            if (edge.toNode != call || edge.toPin != pin.key) {
                continue;
            }

            // 부른 그래프 안에서 이미 이은 것보다 부르는 쪽이 먼저다.
            RemoveEdgeInto(node.id, key, outerEdges);
            edge.toNode = node.id;
            edge.toPin = key;
            return graph_.edges.TryPushBack(edge);
        }

        const nodegraph::PinValueEntry* stored =
            nodegraph::FindInputDefault(graph_.nodes[index], pin.key);
        if (stored == nullptr) {
            return Result<void>::Success();
        }

        RemoveEdgeInto(node.id, key, outerEdges);
        return SetDefault(node, key, stored->value.bytes);
    }

    // Output 노드를 그림을 그대로 내는 노드로 바꾸고, 부르는 노드의 출력에서 나가던 간선을 옮긴다.
    Result<void> JoinOutput(Guid call, const TextureGraphInterfacePin& pin, usize first,
                            usize outerEdges) noexcept {
        nodegraph::GraphNode& node = graph_.nodes[first + pin.node];
        const Name image = sources_.nodes.Catalog().InputKey(node.type, TextureOutputImagePin);
        for (usize at = outerEdges; at < graph_.edges.Size(); ++at) {
            nodegraph::GraphEdge& edge = graph_.edges[at];
            if (edge.toNode == node.id && edge.toPin == image) {
                edge.toPin = passInput_;
            }
        }

        nodegraph::GraphNode pass(sources_.allocator);
        pass.id = node.id;
        pass.type = passType_;
        pass.typeSchemaVersion = TextureNodeVersion;
        if (const nodegraph::PinValueEntry* stored = nodegraph::FindInputDefault(node, image);
            stored != nullptr) {
            if (auto set = SetDefault(pass, passInput_, stored->value.bytes); !set) {
                return set;
            }
        }

        node = Move(pass);
        for (usize at = 0; at < outerEdges; ++at) {
            nodegraph::GraphEdge& edge = graph_.edges[at];
            if (edge.fromNode == call && edge.fromPin == pin.key) {
                edge.fromNode = node.id;
                edge.fromPin = passOutput_;
            }
        }

        return sources_.calls.outputs.TryPushBack(
            TextureGraphCallMap::Output{.call = call, .node = node.id});
    }

    // from번째부터의 간선 가운데 node의 pin에 들어오는 것을 뺀다.
    void RemoveEdgeInto(Guid node, Name pin, usize from) noexcept {
        for (usize at = graph_.edges.Size(); at > from; --at) {
            const nodegraph::GraphEdge& edge = graph_.edges[at - 1];
            if (edge.toNode == node && edge.toPin == pin) {
                (void)graph_.edges.TryRemoveAt(at - 1);
            }
        }
    }

    Result<void> SetDefault(nodegraph::GraphNode& node, Name pin,
                            const Array<uint8>& value) noexcept {
        for (nodegraph::PinValueEntry& entry : node.inputDefaults) {
            if (entry.pin == pin) {
                entry.value.bytes.Clear();
                return entry.value.bytes.TryAppend(value.View());
            }
        }

        nodegraph::PinValueEntry entry(sources_.allocator);
        entry.pin = pin;
        if (auto copied = entry.value.bytes.TryAppend(value.View()); !copied) {
            return copied;
        }

        return node.inputDefaults.TryPushBack(Move(entry));
    }

    Sources sources_;
    nodegraph::Graph& graph_;
    Array<Frame> frames_;
    // graph_의 노드마다 그 노드를 가져온 frame이다. 문서의 노드는 IndexNone이다.
    Array<usize> frameOf_;
    Name passType_;
    Name passInput_;
    Name passOutput_;
};

} // namespace

Result<bool> ExpandTextureGraphCalls(Allocator& allocator, const TextureGraphNodeRegistry& nodes,
                                     TextureImageLoader* loader, const nodegraph::Graph& main,
                                     nodegraph::Graph& out, TextureGraphCallMap& calls,
                                     TextureGraphProblem& problem) noexcept {
    using Expanded = Result<bool>;
    bool found = false;
    for (const nodegraph::GraphNode& node : main.nodes) {
        const TextureNodeType* type = nodes.Catalog().Find(node.type);
        found = found || (type != nullptr && type->op == TextureNodeOp::Graph);
    }

    if (!found) {
        return Expanded::Success(false);
    }

    if (&main != &out) {
        if (auto cloned = nodegraph::CloneGraph(main, out); !cloned) {
            return Expanded::Failure(cloned.Error());
        }
    }

    TextureGraphExpander expander({.allocator = allocator,
                                   .nodes = nodes,
                                   .loader = loader,
                                   .calls = calls,
                                   .problem = problem},
                                  out);
    auto done = expander.Run();
    return done ? Expanded::Success(true) : Expanded::Failure(done.Error());
}

} // namespace rocks::texturegraph

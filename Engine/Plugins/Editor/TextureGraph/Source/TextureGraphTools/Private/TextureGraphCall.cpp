#include "TextureGraphInterface.h"
#include "TexturePinValueCodec.h"

#include <Core/Move.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphPinValue.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <TextureGraph/TextureGraphCall.generated.h>
#include <TextureGraph/TextureGraphCall.h>
#include <TextureGraph/TexturePinValue.generated.h>
#include <TextureGraphTools/TextureGraphCall.h>

// 부르는 노드의 핀 사본을 쓴다(Docs/Design/TextureGraph.ko.md 5.7절).
namespace rocks::texturegraph {

namespace {

bool HasKeyBefore(Span<const TextureGraphInterfacePin> pins, usize index) noexcept {
    for (usize at = 0; at < index; ++at) {
        if (pins[at].key == pins[index].key) {
            return true;
        }
    }

    return false;
}

// 핀 사본 하나의 Record다. node는 핀을 만든 노드다.
Result<Array<uint8>> WriteCallPin(Allocator& allocator, const TextureGraphCatalog& catalog,
                                  const TextureGraphInterfacePin& pin,
                                  const nodegraph::GraphNode& node) noexcept {
    using Written = Result<Array<uint8>>;
    nodegraph::NodePropertyWriter writer(allocator, GeneratedType<TextureGraphCallPin>::Schema());
    if (auto named = writer.WriteText("name", pin.name); !named) {
        return Written::Failure(named.Error());
    }

    if (auto typed = writer.WriteInteger("type", static_cast<int64>(pin.type)); !typed) {
        return Written::Failure(typed.Error());
    }

    if (pin.output) {
        return writer.Finish();
    }

    auto value = ReadTextureNodePin(allocator, catalog, node, TextureInputDefaultPin);
    if (!value) {
        // 읽을 수 없는 값은 계산이 알린다. 핀은 만든다.
        return value.Error() == ErrorCode::OutOfMemory ? Written::Failure(value.Error())
                                                       : writer.Finish();
    }

    Array<uint8> record(allocator);
    if (auto encoded = WriteTexturePinValue(allocator, pin.type, value.Value(), record); !encoded) {
        return Written::Failure(encoded.Error());
    }

    if (auto stored = writer.WriteRecord("defaultValue", GeneratedType<TexturePinValue>::Schema(),
                                         record.View());
        !stored) {
        return Written::Failure(stored.Error());
    }

    return writer.Finish();
}

Result<Array<uint8>> WriteCallProperties(Allocator& allocator, const TextureGraphCatalog& catalog,
                                         const nodegraph::Graph& called,
                                         Span<const TextureGraphInterfacePin> pins) noexcept {
    using Written = Result<Array<uint8>>;
    Array<Array<uint8>> inputs(allocator);
    Array<Array<uint8>> outputs(allocator);
    for (usize at = 0; at < pins.Size(); ++at) {
        // 이름이 같은 입력은 핀 하나를 함께 쓴다.
        if (HasKeyBefore(pins, at)) {
            continue;
        }

        auto record = WriteCallPin(allocator, catalog, pins[at], called.nodes[pins[at].node]);
        if (!record) {
            return record;
        }

        if (auto added = (pins[at].output ? outputs : inputs).TryPushBack(Move(record.Value()));
            !added) {
            return Written::Failure(added.Error());
        }
    }

    const TypeSchema& element = GeneratedType<TextureGraphCallPin>::Schema();
    nodegraph::NodePropertyWriter writer(allocator,
                                         GeneratedType<TextureGraphCallProperties>::Schema());
    if (auto stored = writer.WriteRecordArray("inputs", element, inputs.View()); !stored) {
        return Written::Failure(stored.Error());
    }

    if (auto stored = writer.WriteRecordArray("outputs", element, outputs.View()); !stored) {
        return Written::Failure(stored.Error());
    }

    return writer.Finish();
}

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize at = 0; at < left.Size(); ++at) {
        if (left[at] != right[at]) {
            return false;
        }
    }

    return true;
}

bool IsTextureGraphCall(const TextureGraphNodeRegistry& nodes,
                        const nodegraph::GraphNode& node) noexcept {
    const TextureNodeType* type = nodes.Catalog().Find(node.type);
    return type != nullptr && type->op == TextureNodeOp::Graph;
}

} // namespace

Result<AssetId> ReadTextureGraphCall(Allocator& allocator, const TextureGraphNodeRegistry& nodes,
                                     const nodegraph::GraphNode& node) noexcept {
    using Read = Result<AssetId>;
    if (!IsTextureGraphCall(nodes, node)) {
        return Read::Success(AssetId{});
    }

    auto value = ReadTextureNodePin(allocator, nodes.Catalog(), node, TextureGraphAssetPin);
    if (!value) {
        return value.Error() == ErrorCode::OutOfMemory ? Read::Failure(value.Error())
                                                       : Read::Success(AssetId{});
    }

    return Read::Success(AssetId{value.Value().asset});
}

Result<void> AddTextureGraphCallCommands(Allocator& allocator,
                                         const TextureGraphNodeRegistry& nodes, Guid graph,
                                         const nodegraph::GraphNode& node,
                                         const nodegraph::GraphDocument* called,
                                         nodegraph::GraphCommandList& out) noexcept {
    nodegraph::Graph flat(allocator);
    const nodegraph::Graph* source = &flat;
    if (called != nullptr) {
        TextureGraphProblem problem;
        auto opened = OpenTextureGraph(allocator, nodes, *called, flat, problem);
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        source = opened.Value();
    }

    Array<TextureGraphInterfacePin> pins(allocator);
    if (auto collected = CollectTextureGraphInterface(allocator, nodes, *source, pins);
        !collected) {
        return collected;
    }

    auto properties = WriteCallProperties(allocator, nodes.Catalog(), *source, pins.View());
    if (!properties) {
        return Result<void>::Failure(properties.Error());
    }

    if (SameBytes(properties.Value().View(), node.properties.bytes.View())) {
        return Result<void>::Success();
    }

    return out.SetNodeProperties(graph, node.id, properties.Value().View());
}

Result<void> RefreshTextureGraphCalls(Allocator& allocator, const TextureGraphNodeRegistry& nodes,
                                      const nodegraph::GraphDocument& document,
                                      TextureImageLoader& loader,
                                      nodegraph::GraphCommandList& out) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            auto asset = ReadTextureGraphCall(allocator, nodes, node);
            if (!asset) {
                return Result<void>::Failure(asset.Error());
            }

            if (asset.Value().IsNull()) {
                continue;
            }

            auto called = loader.LoadGraph(asset.Value());
            Result<void> added = called ? AddTextureGraphCallCommands(allocator, nodes, graph.id,
                                                                      node, called.Value(), out)
                                        : Result<void>::Failure(called.Error());
            if (!added && added.Error() == ErrorCode::OutOfMemory) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::texturegraph

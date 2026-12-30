#include "ExchangeRigGraphHash.h"

#include <AssetNugget/NuggetKey.h>
#include <Core/Text/StringView.h>

namespace rocks::exchange_detail {

namespace exchange_rig_graph_hash {

using namespace nodegraph;

struct Hasher {
    NamePool& names;
    NuggetKeyWriter writer;

    void Write(Name name) noexcept {
        if (name.IsNone()) {
            writer.WriteNone();
            return;
        }

        const auto lease = names.Acquire(name);
        if (!lease) {
            writer.Fail(lease.Error());
            return;
        }

        Write(lease.Value().View());
    }

    // 기록기의 문자열은 UTF-8이 아니면 실패한다. 견주기만 하므로 바이트로 적는다.
    void Write(StringView value) noexcept {
        writer.WriteBytes(
            Span<const uint8>(reinterpret_cast<const uint8*>(value.Data()), value.ByteCount()));
    }

    void Write(Vec2 value) noexcept {
        writer.WriteF32(value.x);
        writer.WriteF32(value.y);
    }

    void Write(const PropertyRecord& value) noexcept {
        writer.WriteBytes(value.bytes.View());
    }

    void Write(const Array<GraphBoundaryPin>& pins) noexcept {
        writer.WriteList(pins.Size());
        for (const GraphBoundaryPin& pin : pins) {
            Write(pin.key);
            writer.WriteU32(static_cast<uint32>(pin.kind));
            Write(pin.type);
            writer.WriteU32(pin.maxEdges);
        }
    }

    void Write(const GraphNode& node) noexcept {
        writer.WriteGuid(node.id);
        Write(node.type);
        writer.WriteU32(node.typeSchemaVersion);
        Write(node.properties);
        writer.WriteList(node.inputDefaults.Size());
        for (const PinValueEntry& entry : node.inputDefaults) {
            Write(entry.pin);
            Write(entry.value);
        }

        writer.WriteList(node.retainedPins.Size());
        for (const RetainedPin& pin : node.retainedPins) {
            Write(pin.key);
            writer.WriteU32(static_cast<uint32>(pin.direction));
            writer.WriteU32(pin.lastType);
            Write(pin.value);
        }

        writer.WriteU32(static_cast<uint32>(node.enableState));
    }

    void Write(const Graph& graph) noexcept {
        writer.WriteGuid(graph.id);
        writer.WriteU32(static_cast<uint32>(graph.role));
        writer.WriteU32(graph.domainRole);
        writer.WriteGuid(graph.ownerNode);
        Write(graph.inputs);
        Write(graph.outputs);
        writer.WriteList(graph.nodes.Size());
        for (const GraphNode& node : graph.nodes) {
            Write(node);
        }

        writer.WriteList(graph.edges.Size());
        for (const GraphEdge& edge : graph.edges) {
            writer.WriteGuid(edge.fromNode);
            Write(edge.fromPin);
            writer.WriteGuid(edge.toNode);
            Write(edge.toPin);
            writer.WriteU32(edge.order);
        }
    }

    void Write(const NodeLayout& node) noexcept {
        writer.WriteGuid(node.node);
        Write(node.position);
        Write(node.size);
        writer.WriteBool(node.collapsed);
        writer.WriteBool(node.bodyLive);
        writer.WriteBool(node.showAdvanced);
        Write(node.bubble.View());
        writer.WriteBool(node.bubbleVisible);
    }

    void Write(const CommentBox& comment) noexcept {
        writer.WriteGuid(comment.id);
        Write(comment.position);
        Write(comment.size);
        Write(comment.text.View());
        writer.WriteF32(comment.color.r);
        writer.WriteF32(comment.color.g);
        writer.WriteF32(comment.color.b);
        writer.WriteF32(comment.color.a);
        writer.WriteU32(comment.fontSize);
        writer.WriteBool(comment.moveContents);
        writer.WriteBool(comment.showBubble);
        writer.WriteBool(comment.colorBubble);
    }

    void Write(const GraphLayout& layout) noexcept {
        writer.WriteGuid(layout.graph);
        Write(layout.title.View());
        writer.WriteList(layout.nodes.Size());
        for (const NodeLayout& node : layout.nodes) {
            Write(node);
        }

        writer.WriteList(layout.comments.Size());
        for (const CommentBox& comment : layout.comments) {
            Write(comment);
        }

        writer.WriteList(layout.bookmarks.Size());
        for (const Bookmark& bookmark : layout.bookmarks) {
            writer.WriteU32(bookmark.number);
            Write(bookmark.viewCenter);
            writer.WriteF32(bookmark.zoom);
        }
    }
};

} // namespace exchange_rig_graph_hash

Result<ContentHash> HashRigGraph(const nodegraph::GraphDocument& document,
                                 const nodegraph::GraphDocumentLayout& layout,
                                 NamePool& names) noexcept {
    exchange_rig_graph_hash::Hasher hasher{names, {}};
    hasher.Write(document.domain);
    hasher.writer.WriteU32(document.documentFormatVersion);
    hasher.writer.WriteGuid(document.mainGraph);
    hasher.writer.WriteList(document.graphs.Size());
    for (const nodegraph::Graph& graph : document.graphs) {
        hasher.Write(graph);
    }

    hasher.writer.WriteList(layout.graphs.Size());
    for (const nodegraph::GraphLayout& graph : layout.graphs) {
        hasher.Write(graph);
    }

    return hasher.writer.Finish();
}

} // namespace rocks::exchange_detail

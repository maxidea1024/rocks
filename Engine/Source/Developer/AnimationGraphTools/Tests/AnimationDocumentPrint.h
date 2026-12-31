#pragma once

#include "AnimationGraphEditTestScene.h"

#include <Core/Text/StringBuilder.h>

// 문서를 고치고 되돌린 결과를 견주는 시험 도우미다.
namespace animation_graph_tools_test {

// 문서의 노드, 속성, 핀 값, 고아 핀, 간선, 배치의 자리와 크기와 말풍선을 모두 적은 글이다. 같은
// 문서면 글이 같다.
inline bool PrintDocument(const EditScene& edit, StringBuilder<>& out) noexcept {
    NamePool& names = edit.scene.env.assets.names;
    const auto name = [&](Name value) noexcept {
        auto lease = names.Acquire(value);
        return lease && out.TryAppend(lease.Value().View()) && out.TryAppend(" ");
    };
    const auto bytes = [&](const Array<uint8>& values) noexcept {
        bool ok = true;
        for (const uint8 value : values) {
            ok = ok && out.TryAppendFormat("{},", uint32{value});
        }

        return ok;
    };
    out.Clear();
    bool ok = true;
    for (const nodegraph::Graph& graph : edit.scene.document.graphs) {
        ok = ok && out.TryAppendFormat("graph {}\n", graph.id.low);
        for (const nodegraph::GraphNode& node : graph.nodes) {
            ok = ok &&
                 out.TryAppendFormat("node {} {} {} ", node.id.low, node.typeSchemaVersion,
                                     static_cast<uint32>(node.enableState)) &&
                 name(node.type) && bytes(node.properties.bytes);
            for (const nodegraph::PinValueEntry& value : node.inputDefaults) {
                ok = ok && name(value.pin) && bytes(value.value.bytes);
            }

            for (const nodegraph::RetainedPin& pin : node.retainedPins) {
                ok = ok &&
                     out.TryAppendFormat("retained {} {} ", static_cast<uint32>(pin.direction),
                                         pin.lastType) &&
                     name(pin.key) && bytes(pin.value.bytes);
            }

            ok = ok && out.TryAppend("\n");
        }

        for (const nodegraph::GraphEdge& edge : graph.edges) {
            ok = ok &&
                 out.TryAppendFormat("edge {} {} {} ", edge.fromNode.low, edge.toNode.low,
                                     edge.order) &&
                 name(edge.fromPin) && name(edge.toPin) && out.TryAppend("\n");
        }
    }

    for (const nodegraph::GraphLayout& graph : edit.layout.graphs) {
        for (const nodegraph::NodeLayout& node : graph.nodes) {
            ok = ok &&
                 out.TryAppendFormat("at {} {} {} {} {} {}\n", node.node.low, node.position.x,
                                     node.position.y, node.size.x, node.size.y, node.bubble.View());
        }
    }

    return ok;
}

// 명령을 실행하고, 되돌리면 처음과 같고 다시 하면 실행한 때와 같은지 본다. 실행한 채로 둔다.
inline bool RunsBothWays(EditScene& edit, const nodegraph::GraphCommandList& list) noexcept {
    Allocator& memory = edit.scene.env.Memory();
    StringBuilder<> before(memory);
    StringBuilder<> after(memory);
    StringBuilder<> now(memory);
    if (!PrintDocument(edit, before)) {
        return false;
    }

    auto patch = edit.mutator.Execute(TestSource, edit.mutator.Revision(), list);
    if (!patch || !PrintDocument(edit, after) || !edit.mutator.Undo(TestSource, patch.Value()) ||
        !PrintDocument(edit, now)) {
        return false;
    }

    CHECK(now.View() == before.View());
    const bool redone =
        edit.mutator.Redo(TestSource, patch.Value()).IsOk() && PrintDocument(edit, now);
    CHECK(redone && now.View() == after.View());
    return redone;
}

} // namespace animation_graph_tools_test

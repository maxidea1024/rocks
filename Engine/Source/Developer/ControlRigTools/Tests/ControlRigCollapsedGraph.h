#pragma once

#include "ControlRigCompileTestScene.h"

#include <Core/Move.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::rig_tools_test {

// 접힌 그래프 하나를 만드는 도우미다. Close가 문서에 넣는다.
struct Inner {
    Inner(CompileScene& target, uint64 number) noexcept
        : scene(target), graph(target.env.allocator), none(target.env.allocator) {
        graph.id = Guid{0x5249474756414c55ull, number};
        graph.role = nodegraph::GraphRole::Collapsed;
        entry = scene.AddTo(graph, nodegraph::GraphInputNodeTypeName, none);
        exit = scene.AddTo(graph, nodegraph::GraphOutputNodeTypeName, none);
    }

    nodegraph::GraphBoundaryPin Boundary(StringView key, StringView type) const noexcept {
        nodegraph::GraphBoundaryPin pin;
        pin.key = scene.env.N(key);
        pin.type = scene.env.N(type);
        pin.kind = type == "Execution" ? nodegraph::PinKind::Flow : nodegraph::PinKind::Data;
        return pin;
    }

    void Input(StringView key, StringView type) noexcept {
        CHECK(graph.inputs.TryPushBack(Boundary(key, type)));
    }

    void Output(StringView key, StringView type) noexcept {
        CHECK(graph.outputs.TryPushBack(Boundary(key, type)));
    }

    Guid Add(StringView type) noexcept {
        return scene.AddTo(graph, type, none);
    }

    void Connect(Guid from, StringView fromPin, Guid to, StringView toPin) noexcept {
        scene.ConnectIn(graph, from, fromPin, to, toPin);
    }

    // node의 pin에 수를 적는다.
    void SetNumber(Guid node, StringView pin, double value) noexcept {
        scene.SetPinIn(graph, node, pin, Span<const double>(&value, 1));
    }

    // parent에 접은 노드를 두고 이 그래프를 문서에 넣는다.
    Guid Close(nodegraph::Graph& parent) noexcept {
        const Guid owner = scene.AddTo(parent, nodegraph::CollapsedNodeTypeName, none);
        graph.ownerNode = owner;
        return owner;
    }

    CompileScene& scene;
    nodegraph::Graph graph;
    const Array<uint8> none;
    Guid entry;
    Guid exit;
};

inline void Store(CompileScene& scene, Inner& inner) noexcept {
    CHECK(scene.document.graphs.TryPushBack(Move(inner.graph)));
}

} // namespace rocks::rig_tools_test

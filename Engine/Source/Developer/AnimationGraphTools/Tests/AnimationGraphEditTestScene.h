#pragma once

#include "AnimationGraphToolsTestEnv.h"

#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphConnectCheck.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphMutator.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <NodeGraph/GraphReadView.h>

// 화면이 문서를 고치는 것을 흉내 내는 시험 도우미다(Docs/Design/AnimationGraph 13.8절, 16.3절).
namespace animation_graph_tools_test {

using nodegraph::ConnectAction;
using nodegraph::ConnectBlock;

inline constexpr uint64 TestIdSeed = 0x414e494d53434831ull;
inline constexpr uint64 TestSource = 1;

// graph 안의 두 핀을 이을 수 있는지 본다.
inline nodegraph::ConnectCheck CheckIn(GraphScene& scene, Guid graph, Guid from, StringView fromPin,
                                       Guid to, StringView toPin) noexcept {
    ToolsEnv& env = scene.env;
    CHECK(nodegraph::CanonicalizeGraphDocument(scene.document, nullptr, env.assets.names,
                                               env.Memory()));
    const nodegraph::GraphReadView view(scene.document, env.documentNodes.Registry());
    auto checked = nodegraph::CheckConnection(
        view, graph, {{from, env.N(fromPin)}, nodegraph::PinDirection::Output},
        {{to, env.N(toPin)}, nodegraph::PinDirection::Input}, env.Memory());
    CHECK(checked);
    return checked ? checked.Value() : nodegraph::ConnectCheck{};
}

inline nodegraph::ConnectCheck Check(GraphScene& scene, Guid from, StringView fromPin, Guid to,
                                     StringView toPin) noexcept {
    return CheckIn(scene, MainGraphId, from, fromPin, to, toPin);
}

inline bool Allows(const nodegraph::ConnectCheck& check, ConnectAction action) noexcept {
    return check.Allowed() && check.verdict.action == action;
}

inline bool Denies(const nodegraph::ConnectCheck& check, Code reason) noexcept {
    return check.block == ConnectBlock::None && check.verdict.action == ConnectAction::Deny &&
           check.verdict.reasonCode == static_cast<uint32>(reason);
}

// 문서를 고치는 편집기다. 배치는 모두 원점이다.
struct EditScene {
    explicit EditScene(GraphScene& source) noexcept
        : scene(source), layout(source.env.Memory()), ids(TestIdSeed, GraphAssetId),
          mutator(source.document, layout, source.env.documentNodes.Registry(), ids) {
        ToolsEnv& env = source.env;
        ready = nodegraph::CanonicalizeGraphDocument(source.document, nullptr, env.assets.names,
                                                     env.Memory())
                    .IsOk();
        for (const nodegraph::Graph& graph : source.document.graphs) {
            nodegraph::GraphLayout placed(env.Memory());
            placed.graph = graph.id;
            for (const nodegraph::GraphNode& node : graph.nodes) {
                nodegraph::NodeLayout at(env.Memory());
                at.node = node.id;
                ready = ready && placed.nodes.TryPushBack(Move(at)).IsOk();
            }

            ready = ready && layout.graphs.TryPushBack(Move(placed)).IsOk();
        }

        ready = ready && mutator.Initialize().IsOk();
    }

    bool Execute(const nodegraph::GraphCommandList& list) noexcept {
        return mutator.Execute(TestSource, mutator.Revision(), list).IsOk();
    }

    GraphScene& scene;
    nodegraph::GraphDocumentLayout layout;
    nodegraph::SeededGraphIdSource ids;
    nodegraph::GraphMutator mutator;
    bool ready = false;
};

// 메뉴로 만드는 새 노드의 속성이다. placed가 거짓이면 문서에 넣지 않는 시험 노드다.
inline Array<uint8> NewProperties(GraphScene& scene, StringView type, bool placed) noexcept {
    ToolsEnv& env = scene.env;
    Array<uint8> bytes(env.Memory());
    const nodegraph::RegisteredNodeType* registered =
        env.documentNodes.Registry().FindNodeType(env.N(AnimationGraphDomainName), env.N(type));
    if (registered == nullptr) {
        platform::Fatal("Animation graph test node type is not registered");
    }

    nodegraph::SeededGraphIdSource ids(TestIdSeed, GraphAssetId);
    const nodegraph::GraphReadView view(scene.document, env.documentNodes.Registry());
    CHECK(env.documentNodes.Catalog().Schema().WriteNewNodeProperties(
        view, registered->descriptor, placed ? &ids : nullptr, env.Memory(), bytes));
    return bytes;
}

inline bool TitleIs(GraphScene& scene, Guid node, StringView expected) noexcept {
    ToolsEnv& env = scene.env;
    nodegraph::GraphNodeTitle title(env.Memory());
    const nodegraph::GraphReadView view(scene.document, env.documentNodes.Registry());
    return env.documentNodes.Catalog()
               .Schema()
               .DescribeNodeTitle(view, scene.Node(node), env.Memory(), title)
               .IsOk() &&
           title.name.View() == expected;
}

} // namespace animation_graph_tools_test

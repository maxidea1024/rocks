#pragma once

#include "../Private/Graph/AnimationGraphEditorNodes.h"
#include "../Private/Graph/Live/AnimationGraphLiveFrame.h"
#include "../Private/Graph/Live/AnimationGraphLiveNames.h"
#include "../Private/Graph/Live/AnimationGraphLivePlan.h"
#include "../Private/Graph/Live/AnimationGraphLiveValues.h"
#include "AnimationEditsTestSupport.h"

#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphSourceMap.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/GraphValidation.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <TestSupport/Test.h>

// 도는 그래프의 상태를 노드와 선에 잇는 시험이 함께 쓰는 문서다(Docs/Design/AnimationGraph 26.7절).
// 컴파일하지 않고 대응표와 도는 상태를 직접 적는다.
namespace rocks::editor::animation_graph_live_test_support {

inline constexpr Guid LiveMain{1, 1};

using LiveKind = GraphNodeActivityKind;
using WireKind = GraphWireActivityKind;

struct LiveScene {
    LiveScene() noexcept
        : names(allocator), nodes(allocator), document(allocator), map(allocator),
          groups(allocator), plan(allocator), values(allocator, plan, groups), frame(allocator) {
        frame.isValid = true;
        document.mainGraph = LiveMain;
        ready = names.Initialize().IsOk() && nodes.Prepare(&names, nullptr).IsOk() &&
                AddGraph(LiveMain, nodegraph::GraphRole::Main);
    }

    ~LiveScene() noexcept {
        nodes.Release(nullptr);
    }

    bool AddGraph(Guid id, nodegraph::GraphRole role, Guid owner = {}) noexcept {
        nodegraph::Graph graph(allocator);
        graph.id = id;
        graph.role = role;
        graph.ownerNode = owner;
        return document.graphs.TryPushBack(Move(graph)).IsOk();
    }

    // key는 애니메이션 노드의 키이거나 공통 노드의 이름이다. 노드의 id는 더한 차례다.
    Guid Add(StringView key, Guid graph = LiveMain) noexcept {
        const Name known = nodes.Documents().Catalog().FindName(key);
        nodegraph::GraphNode node(allocator);
        node.id = {2, ++lastNode};
        node.type = known.IsNone() ? Intern(key) : known;
        const Guid id = node.id;
        CHECK(Find(graph).nodes.TryPushBack(Move(node)));
        return id;
    }

    // 프로그램의 다음 pose 번호를 갖는 노드다.
    Guid AddPose(StringView key, Guid graph = LiveMain) noexcept {
        const Guid node = Add(key, graph);
        CHECK(map.poses.TryPushBack(AnimationSourceNode{graph, node}));
        CHECK(map.firstInputNames.TryPushBack(static_cast<uint32>(map.inputNames.Size())));
        CHECK(frame.poses.TryPushBack(AnimationGraphLiveFrame::Pose{}));
        return node;
    }

    // 마지막에 더한 pose 노드의 자세 입력 하나가 컴파일한 때 보이던 이름이다.
    void NameInput(StringView name) noexcept {
        String text(allocator);
        CHECK(text.TryAssign(name) && map.inputNames.TryPushBack(Move(text)));
    }

    // 접은 그래프와 그 입출구다.
    struct Folded {
        Guid node;
        Guid graph;
        Guid input;
        Guid output;
    };

    Folded AddFolded(Guid outer = LiveMain) noexcept {
        Folded folded;
        folded.node = Add(nodegraph::CollapsedNodeTypeName, outer);
        folded.graph = {3, folded.node.low};
        CHECK(AddGraph(folded.graph, nodegraph::GraphRole::Collapsed, folded.node));
        folded.input = Add(nodegraph::GraphInputNodeTypeName, folded.graph);
        folded.output = Add(nodegraph::GraphOutputNodeTypeName, folded.graph);
        return folded;
    }

    nodegraph::GraphEdge Connect(Guid from, StringView fromPin, Guid to, StringView toPin,
                                 Guid graph = LiveMain) noexcept {
        nodegraph::GraphEdge edge;
        edge.fromNode = from;
        edge.fromPin = Intern(fromPin);
        edge.toNode = to;
        edge.toPin = Intern(toPin);
        CHECK(Find(graph).edges.TryPushBack(edge));
        return edge;
    }

    // 상태 기계 하나를 표에 더한다. 상태와 전이는 준 차례의 번호를 갖는다.
    void AddMachine(Guid node, Span<const Guid> states, Span<const Guid> transitions) noexcept {
        AnimationSourceMachine machine;
        machine.source = {LiveMain, node};
        machine.firstState = static_cast<uint32>(map.states.Size());
        machine.stateCount = static_cast<uint32>(states.Size());
        machine.firstTransition = static_cast<uint32>(map.transitions.Size());
        machine.transitionCount = static_cast<uint32>(transitions.Size());
        for (const Guid& state : states) {
            CHECK(map.states.TryPushBack(AnimationSourceNode{LiveMain, state}));
        }

        for (const Guid& transition : transitions) {
            CHECK(map.transitions.TryPushBack(AnimationSourceNode{LiveMain, transition}));
        }

        CHECK(map.machines.TryPushBack(machine));
    }

    bool Build() noexcept {
        (void)values.Clear();
        return nodegraph::CanonicalizeGraphDocument(document, nullptr, names, allocator).IsOk() &&
               plan.Build(nodegraph::GraphReadView(document, nodes.Documents().Registry()),
                          nodes.Documents().Catalog(), map)
                   .IsOk();
    }

    // pose 번호가 index인 노드가 돌았다고 적는다.
    AnimationGraphLiveFrame::Pose& Run(uint32 index, float weight) noexcept {
        AnimationGraphLiveFrame::Pose& pose = frame.poses[index];
        pose.hasRun = true;
        pose.weight = weight;
        return pose;
    }

    // 보이는 것이 달라졌는지다.
    bool Update() noexcept {
        const auto updated = values.Update(frame);
        CHECK(updated);
        return updated && updated.Value();
    }

    bool Shows(Guid node, LiveKind kind, float level = 0.0f) const noexcept {
        const GraphNodeActivity activity = values.Activity(node);
        return activity.kind == kind && (kind != LiveKind::Running || activity.level == level);
    }

    bool ShowsWire(const nodegraph::GraphEdge& edge, WireKind kind,
                   float level = 0.0f) const noexcept {
        const GraphWireActivity activity = values.WireActivity(edge);
        return activity.kind == kind && (kind != WireKind::Weight || activity.level == level);
    }

    // node의 글이 expected와 같은지다. 비었으면 글이 없는지를 본다.
    bool Says(Guid node, StringView expected) noexcept {
        const auto text = values.Caption(node);
        if (values.Activity(node).caption == 0 || !text) {
            return expected.IsEmpty() && !text && values.Activity(node).caption == 0;
        }

        return animation_edits_test_support::ShowsAs(text.Value(), expected);
    }

    Name Intern(StringView text) noexcept {
        const auto name = names.TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name{};
    }

    nodegraph::Graph& Find(Guid id) noexcept {
        for (nodegraph::Graph& graph : document.graphs) {
            if (graph.id == id) {
                return graph;
            }
        }

        platform::Fatal("A live graph test names a graph that it did not add");
    }

    SystemAllocator allocator;
    NamePool names;
    AnimationGraphEditorNodes nodes;
    nodegraph::GraphDocument document;
    AnimationGraphSourceMap map;
    AnimationGraphLiveNames groups;
    AnimationGraphLivePlan plan;
    AnimationGraphLiveValues values;
    AnimationGraphLiveFrame frame;
    uint64 lastNode = 0;
    bool ready = false;
};

} // namespace rocks::editor::animation_graph_live_test_support

#pragma once

#include "../Private/Graph/AnimationGraphNodeIcons.h"
#include "../Private/Graph/AnimationGraphPresenter.h"
#include "AnimationGraphCallTestBench.h"

#include <AnimationGraph/AnimationNodeType.h>
#include <AnimationGraph/Nodes/AnimationStateAliasProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateAliasProperties.h>
#include <AnimationGraph/Nodes/AnimationStateTransitionProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateTransitionProperties.h>
#include <AnimationGraph/Nodes/AnimationTransitionMode.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <NodeGraph/GraphReadView.h>

// 상태 기계 화면의 시험이 함께 쓰는 문서와 창이다(Docs/Design/AnimationGraph 25장).
namespace rocks::editor::animation_graph_editor_test_support {

inline constexpr Guid MachineGraph{1, 1};

struct TransitionValues {
    int64 priority = 1;
    AnimationTransitionMode mode = AnimationTransitionMode::Standard;
    bool automatic = false;
    bool disabled = false;
};

inline Array<uint8> TransitionRecord(Allocator& allocator,
                                     const TransitionValues& values) noexcept {
    nodegraph::NodePropertyWriter writer(
        allocator, GeneratedType<AnimationStateTransitionProperties>::Schema());
    CHECK(writer.WriteInteger("priority", values.priority));
    CHECK(writer.WriteEnum("mode", values.mode));
    CHECK(writer.WriteBool("automatic", values.automatic));
    CHECK(writer.WriteBool("disabled", values.disabled));
    auto bytes = writer.Finish();
    CHECK(bytes);
    return bytes ? Move(bytes.Value()) : Array<uint8>(allocator);
}

inline Array<uint8> AliasRecord(Allocator& allocator, Span<const Guid> states) noexcept {
    nodegraph::NodePropertyWriter writer(allocator,
                                         GeneratedType<AnimationStateAliasProperties>::Schema());
    CHECK(writer.WriteGuidArray("states", states));
    auto bytes = writer.Finish();
    CHECK(bytes);
    return bytes ? Move(bytes.Value()) : Array<uint8>(allocator);
}

// 종류가 key인 노드의 이름만 적은 속성이다.
inline Array<uint8> NameRecord(AnimationGraphEditorNodes& nodes, Allocator& allocator,
                               StringView key, StringView name) noexcept {
    const AnimationGraphCatalog& catalog = nodes.Documents().Catalog();
    const AnimationNodeType* const type = catalog.Find(catalog.FindName(key));
    CHECK(type != nullptr && type->properties != nullptr);
    if (type == nullptr || type->properties == nullptr) {
        return Array<uint8>(allocator);
    }

    nodegraph::NodePropertyWriter writer(allocator, type->properties());
    CHECK(writer.WriteText("name", name));
    auto bytes = writer.Finish();
    CHECK(bytes);
    return bytes ? Move(bytes.Value()) : Array<uint8>(allocator);
}

// 그래프 하나인 문서와 presenter다.
struct PresenterScene {
    PresenterScene() noexcept : names(allocator), nodes(allocator), document(allocator) {
        nodegraph::Graph graph(allocator);
        graph.id = MachineGraph;
        ready = names.Initialize().IsOk() && nodes.Prepare(&names, nullptr).IsOk() &&
                document.graphs.TryPushBack(Move(graph)).IsOk();
        const auto domain = names.TryIntern(AnimationGraphDomainName);
        ready = ready && domain;
        document.domain = domain ? domain.Value() : Name{};
    }

    ~PresenterScene() noexcept {
        nodes.Release(nullptr);
    }

    // 노드의 id는 더한 차례다.
    Guid Add(StringView key, const Array<uint8>& properties) noexcept {
        nodegraph::GraphNode node(allocator);
        node.id = {2, document.graphs[0].nodes.Size() + 1};
        node.type = nodes.Documents().Catalog().FindName(key);
        CHECK(node.properties.bytes.TryAppend(properties.View()));
        const Guid id = node.id;
        CHECK(document.graphs[0].nodes.TryPushBack(Move(node)));
        return id;
    }

    Guid AddTransition(const TransitionValues& values) noexcept {
        return Add(AnimationStateTransitionNodeKey, TransitionRecord(allocator, values));
    }

    nodegraph::GraphReadView View() noexcept {
        return nodegraph::GraphReadView(document, nodes.Documents().Registry());
    }

    const nodegraph::GraphNode& Node(Guid id) noexcept {
        return document.graphs[0].nodes[static_cast<usize>(id.low - 1)];
    }

    // 전이의 종류의 모양에서 presenter가 고친 것이다.
    GraphNodePresentation Look(const AnimationGraphPresenter& presenter, Guid id) noexcept {
        GraphNodePresentation look;
        look.icon = icons::AnimationTransition;
        presenter.PresentNode(View(), Node(id), look);
        return look;
    }

    SystemAllocator allocator;
    NamePool names;
    AnimationGraphEditorNodes nodes;
    nodegraph::GraphDocument document;
    bool ready = false;
};

// 상태 기계의 그래프를 연 창이다.
struct MachineWindowBench : CallBench {
    bool OpenMachine() noexcept {
        return OpenMembers() && AddFromMenu("State Machine", {-300, 0}) &&
               DoubleClick(FindNode(AnimationStateMachineNodeKey));
    }

    // 메뉴로 만든 노드는 골라진 채다. 실패하면 빈 id다.
    Guid Add(StringView displayName, Vec2 at) noexcept {
        return AddFromMenu(displayName, at) && Canvas().Selection().Count() == 1
                   ? *Canvas().Selection().begin()
                   : Guid{};
    }

    bool SetProperties(Guid node, const Array<uint8>& bytes) noexcept {
        nodegraph::GraphCommandList list(screen.allocator);
        return list.SetNodeProperties(Canvas().Graph(), node, bytes.View()) && Execute(list);
    }

    // 이름이 있는 노드의 이름을 바꾼다. 다른 속성은 기본값이 된다.
    bool SetName(Guid node, StringView key, StringView name) noexcept {
        return SetProperties(node, NameRecord(registration.Nodes(), screen.allocator, key, name));
    }

    // 메뉴로 만든 상태에 이름을 준다.
    Guid AddState(StringView name, Vec2 at) noexcept {
        const Guid state = Add("State", at);
        return SetName(state, AnimationStateNodeKey, name) ? state : Guid{};
    }

    // from에서 to로 가는 전이를 만든다. 실패하면 빈 id다.
    Guid Go(Guid from, Guid to) noexcept {
        Array<Guid> before(screen.allocator);
        CollectTransitions(before);
        Array<Guid> after(screen.allocator);
        if (!Connect(from, "Out", to, "In")) {
            return {};
        }

        CollectTransitions(after);
        for (const Guid& each : after) {
            if (!before.Contains(each)) {
                return each;
            }
        }

        return {};
    }

    void CollectTransitions(Array<Guid>& out) noexcept {
        const Name type =
            registration.Nodes().Documents().Catalog().FindName(AnimationStateTransitionNodeKey);
        CHECK(ReadShown([&](const nodegraph::Graph& graph) noexcept {
            for (const nodegraph::GraphNode& node : graph.nodes) {
                if (node.type == type) {
                    CHECK(out.TryPushBack(Guid(node.id)));
                }
            }
        }));
    }
};

} // namespace rocks::editor::animation_graph_editor_test_support

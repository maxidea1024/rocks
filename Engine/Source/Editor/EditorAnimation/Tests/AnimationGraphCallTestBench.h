#pragma once

#include "AnimationGraphMembersTestBench.h"

#include <AnimationGraph/Nodes/AnimationCallGraphProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationCallGraphProperties.h>
#include <NodeGraph/GraphReadView.h>

// 다른 그래프를 부르는 노드의 시험이 함께 쓰는 장면이다(Docs/Design/AnimationGraph 24.8절).
namespace rocks::editor::animation_graph_editor_test_support {

inline constexpr StringView CalledPath = "/Game/Called";
inline constexpr Vec2 NodeSpot{-300, 0};

struct CallBench : MembersBench {
    bool Select(Guid node) noexcept {
        Canvas().CloseContextMenu();
        Canvas().SetSelection(Span<const Guid>(&node, 1));
        return Frame() && Canvas().IsSelected(node);
    }

    // node의 지금 핀 이름이 pin인 입력이 있는지다.
    bool HasInput(Guid node, StringView pin) noexcept {
        auto name = assets.env.names.TryIntern(pin);
        bool found = false;
        auto read = Canvas().Model()->Read();
        CHECK(name && read);
        if (name && read) {
            const nodegraph::GraphReadView view = read.Value().View();
            const nodegraph::Graph* const graph = view.FindGraph(Canvas().Graph());
            const nodegraph::GraphNode* const place =
                graph != nullptr ? view.FindNode(*graph, node) : nullptr;
            nodegraph::PinList pins(screen.allocator);
            CHECK(place != nullptr && view.CollectPins(*graph, *place, pins));
            for (const nodegraph::PinDescriptor& each : pins.View()) {
                found = found || (each.key == name.Value() &&
                                  each.direction == nodegraph::PinDirection::Input);
            }
        }

        return found;
    }

    // 파라미터 Speed와 Angle, 입력 pose Base가 있는 그래프를 저장하고, 그것을 부르는 노드를 새
    // 그래프에 둔다. 노드에는 아직 핀이 없다.
    bool OpenCaller() noexcept {
        if (!OpenMembers(CalledPath) || AddParameter("Speed") == 0 || AddParameter("Angle") == 0 ||
            AddInputPose("Base") == 0 || !Save() || !Frame()) {
            return false;
        }

        called = graphAsset;
        CloseContent();
        if (!OpenMembers() || !AddFromMenu("Call Graph", NodeSpot)) {
            return false;
        }

        call = FindNode(AnimationCallGraphNodeKey);
        return SetCalled(called) && Settle();
    }

    // input이 있으면 그 이름의 입력 pose 핀도 적는다.
    bool SetCalled(AssetId graph, StringView input = {}) noexcept {
        nodegraph::NodePropertyWriter writer(screen.allocator,
                                             GeneratedType<AnimationCallGraphProperties>::Schema());
        if (!writer.WriteText("name", "Upper") || !writer.WriteGuid("graph", graph.value) ||
            (!input.IsEmpty() &&
             !writer.WriteTextArray("inputs", Span<const StringView>(&input, 1)))) {
            return false;
        }

        auto bytes = writer.Finish();
        nodegraph::GraphCommandList list(screen.allocator);
        return bytes && list.SetNodeProperties(Canvas().Graph(), call, bytes.Value().View()) &&
               Execute(list);
    }

    // OpenCaller의 두 그래프에서 불린 쪽의 창으로 바꾼다. 부르는 그래프는 저장한다.
    bool OpenCalled() noexcept {
        if (!OpenCaller() || !Save() || !Frame()) {
            return false;
        }

        CloseContent();
        graphAsset = called;
        return Open() && Attach();
    }

    // 불린 그래프의 파라미터를 끝에서 count개 뺀다. 그 그래프의 창에서 고친 것처럼 알린다.
    bool DropParameters(usize count) noexcept {
        const auto object = OpenAssetObject(assets.Packages(), called);
        return object &&
               assets.Change<AnimationGraph>(
                   object.Value(),
                   [&](AnimationGraph& graph) noexcept {
                       bool dropped = graph.parameters.Size() >= count;
                       for (usize index = 0; dropped && index < count; ++index) {
                           dropped =
                               graph.parameters.TryRemoveAt(graph.parameters.Size() - 1).IsOk();
                       }

                       return dropped;
                   }) &&
               assets.Packages().MarkDirty(called);
    }

    AssetId called{};
    Guid call{};
};

} // namespace rocks::editor::animation_graph_editor_test_support

#pragma once

#include "../../../Runtime/NodeGraph/Tests/NodeGraphMachineTestSupport.h"
#include "GraphCanvasTestBench.h"

#include <GraphView/GraphNavigator.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>

// 하위 그래프가 여러 단계인 표본(NodeGraphMachineTestSupport.h)을 보이는 캔버스와 이동이다
// (Docs/Design/NodeGraph 11.4.20절): 주 그래프 → 기계 → 상태 A → 접은 그래프, 기계 → 전이 조건.
namespace rocks::editor::test {

struct NavigationBench {
    NavigationBench() noexcept : machine(bench.env), navigator(bench.env.allocator) {
        ok = machine.ready && nodegraph_test::AddMachine(bench.env, bench.sample) && bench.Make() &&
             navigator.Start(bench.canvas);
    }

    ~NavigationBench() noexcept {
        navigator.Stop();
    }

    NavigationBench(const NavigationBench&) = delete;
    NavigationBench& operator=(const NavigationBench&) = delete;

    GraphCanvas& Canvas() noexcept {
        return *bench.canvas;
    }

    bool IsAt(Guid graph) const noexcept {
        return bench.canvas->Graph() == graph;
    }

    bool Execute(nodegraph::GraphCommandList& commands) noexcept {
        return bench.model->Execute(commands, Text::FromValue("Edit")).IsSuccess() && bench.Paint();
    }

    bool RemoveNode(Guid graph, Guid node) noexcept {
        nodegraph::GraphCommandList commands(bench.env.allocator);
        return commands.RemoveNodes(graph, Span<const Guid>(&node, 1)) && Execute(commands);
    }

    bool Rename(Guid graph, StringView title) noexcept {
        nodegraph::GraphCommandList commands(bench.env.allocator);
        return commands.RenameGraph(graph, title) && Execute(commands);
    }

    bool Key(input::Key key, bool repeats = false) noexcept {
        return bench.canvas
            ->SendKey(0, input::InputEvent::KeyDown(key, repeats), ui::KeyChord{.key = key})
            .IsHandled();
    }

    CanvasBench bench;
    nodegraph_test::MachineEnv machine;
    GraphNavigator navigator;
    bool ok = false;
};

// 메뉴 판에서 index번째 항목이다. 없으면 null이다.
inline ui::MenuRow* MenuRowAt(ui::Element* content, usize index) noexcept {
    ui::MenuPanel* panel = content != nullptr ? ui::ElementCast<ui::MenuPanel>(content) : nullptr;
    for (usize child = 0; panel != nullptr && child < panel->ChildCount(); ++child) {
        ui::MenuRow* row = ui::ElementCast<ui::MenuRow>(panel->ChildAt(child));
        if (row != nullptr && index-- == 0) {
            return row;
        }
    }

    return nullptr;
}

} // namespace rocks::editor::test

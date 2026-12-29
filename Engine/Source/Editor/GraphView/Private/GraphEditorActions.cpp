#include <GraphView/GraphEditorActions.h>

#include "GraphViewLog.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <GraphView/GraphActiveCanvas.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphViewModel.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks::editor {

namespace {

bool IsHomeType(Name type, Span<const Name> homeTypes) noexcept {
    for (const Name home : homeTypes) {
        if (type == home) {
            return true;
        }
    }

    return false;
}

// find는 부를 때마다 캔버스를 약하게 준다.
template <class Find>
ui::CommandAction MakeWireShapeAction(const Find& find, GraphWireShape shape) noexcept {
    return {.execute = Delegate<void()>::CreateLambda([find, shape]() noexcept {
                if (const SharedPtr<GraphCanvas> canvas = LockOpenGraphCanvas(find())) {
                    canvas->SetWireShape(shape);
                }
            }),
            .canExecute = Delegate<bool()>::CreateLambda(
                [find]() noexcept { return static_cast<bool>(LockOpenGraphCanvas(find())); }),
            .isChecked = Delegate<bool()>::CreateLambda([find, shape]() noexcept {
                const SharedPtr<GraphCanvas> canvas = find().Lock();
                return canvas && canvas->WireShape() == shape;
            })};
}

} // namespace

SharedPtr<GraphCanvas> LockOpenGraphCanvas(const WeakPtr<GraphCanvas>& canvas) noexcept {
    SharedPtr<GraphCanvas> locked = canvas.Lock();
    if (!locked || !locked->Model()) {
        return {};
    }

    return locked;
}

ui::CommandAction GraphWireShapeAction(WeakPtr<GraphCanvas> canvas, GraphWireShape shape) noexcept {
    return MakeWireShapeAction([canvas]() noexcept { return canvas; }, shape);
}

ui::CommandAction GraphWireShapeAction(SharedPtr<GraphActiveCanvas> active,
                                       GraphWireShape shape) noexcept {
    return MakeWireShapeAction([active]() noexcept { return active->canvas; }, shape);
}

bool GoToGraphHome(GraphCanvas& canvas, Span<const Name> homeTypes) noexcept {
    if (!canvas.Model()) {
        Log::Warning(LogGraphView, "The graph editor has no open graph to go home in");
        return false;
    }

    Optional<Guid> home;
    bool graphFound = false;
    {
        auto read = canvas.Model()->Read();
        if (!read) {
            Log::Warning(LogGraphView,
                         "The graph editor could not read its graph to go home ({Error})",
                         ErrorCodeName(read.Error()));
            return false;
        }

        const Guid current = canvas.Graph();
        for (const nodegraph::Graph& graph : read.Value().Document().graphs) {
            if (graph.id != current) {
                continue;
            }

            graphFound = true;
            for (const nodegraph::GraphNode& node : graph.nodes) {
                if (IsHomeType(node.type, homeTypes)) {
                    home = node.id;
                    break;
                }
            }

            break;
        }
    }

    if (!graphFound) {
        Log::Error(LogGraphView, "The graph editor canvas graph is not in its document");
        return false;
    }

    if (home) {
        return canvas.JumpToNode(*home);
    }

    const Vec2 size = canvas.GetGeometry().size;
    if (size.x <= 0.0f || size.y <= 0.0f) {
        Log::Warning(LogGraphView, "The graph editor is not arranged yet; the view stays");
        return false;
    }

    GraphViewTransform view = canvas.View();
    view.SetCenter(Vec2(0.0f, 0.0f), size);
    canvas.SetView(view);
    return true;
}

} // namespace rocks::editor

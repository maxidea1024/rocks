#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorCommands.h"

#include <EditorMaterial/MaterialEditorIds.h>

#include "EditorMaterialLog.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Optional.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphViewModel.h>
#include <NodeGraph/GraphDocument.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace {

// 캔버스가 살아 있고 모델이 있으면 그 캔버스다(창 release 뒤나 창이 닫힌 뒤면 null).
SharedPtr<GraphCanvas> LockMaterialEditorCanvas(const WeakPtr<GraphCanvas>& weak) noexcept {
    SharedPtr<GraphCanvas> canvas = weak.Lock();
    if (!canvas || !canvas->Model()) {
        return {};
    }

    return canvas;
}

// 연결선 모양 명령이다(Curve·Line 라디오 — 체크는 캔버스가 살아 있는 동안 지금 모양).
ui::CommandAction MaterialEditorWireShapeAction(const WeakPtr<GraphCanvas>& canvas,
                                                GraphWireShape shape) noexcept {
    return {.execute = Delegate<void()>::CreateLambda([canvas, shape]() noexcept {
                if (SharedPtr<GraphCanvas> locked = LockMaterialEditorCanvas(canvas)) {
                    locked->SetWireShape(shape);
                }
            }),
            .canExecute = Delegate<bool()>::CreateLambda([canvas]() noexcept {
                return static_cast<bool>(LockMaterialEditorCanvas(canvas));
            }),
            .isChecked = Delegate<bool()>::CreateLambda([canvas, shape]() noexcept {
                SharedPtr<GraphCanvas> locked = canvas.Lock();
                return locked && locked->WireShape() == shape;
            })};
}

} // namespace

Result<SharedPtr<ui::CommandList>> MakeMaterialEditorCommandList(Allocator& allocator,
                                                                 SharedPtr<ui::CommandSet> set,
                                                                 const ui::BindingManager& bindings,
                                                                 WeakPtr<GraphCanvas> canvas,
                                                                 Name outputType) noexcept {
    if (!set || !outputType.IsValid() || outputType.IsNone()) {
        return Result<SharedPtr<ui::CommandList>>::Failure(ErrorCode::InvalidArgument);
    }

    auto made = SharedPtr<ui::CommandList>::TryMake(allocator, allocator, *set, bindings);
    if (!made) {
        return Result<SharedPtr<ui::CommandList>>::Failure(made.Error());
    }

    // Home의 canExecute가 셋 공유 소유를 쥔다(목록이 부서질 때 함께 놓는다 — 목록은 셋을 참조로
    // 쥔다).
    ui::CommandList& list = *made.Value();
    Result<void> mapped =
        list.Map(MaterialEditorHomeCommand,
                 {.execute = Delegate<void()>::CreateLambda([canvas, outputType]() noexcept {
                      if (SharedPtr<GraphCanvas> locked = LockMaterialEditorCanvas(canvas)) {
                          (void)GoMaterialEditorHome(*locked, outputType);
                      }
                  }),
                  .canExecute = Delegate<bool()>::CreateLambda([canvas, set]() noexcept {
                      return static_cast<bool>(LockMaterialEditorCanvas(canvas));
                  })});
    if (mapped) {
        mapped = list.Map(MaterialEditorCurveWiresCommand,
                          MaterialEditorWireShapeAction(canvas, GraphWireShape::Curve));
    }

    if (mapped) {
        mapped = list.Map(MaterialEditorLineWiresCommand,
                          MaterialEditorWireShapeAction(canvas, GraphWireShape::Line));
    }

    if (!mapped) {
        return Result<SharedPtr<ui::CommandList>>::Failure(mapped.Error());
    }

    return Result<SharedPtr<ui::CommandList>>::Success(Move(made.Value()));
}

bool GoMaterialEditorHome(GraphCanvas& canvas, Name outputType) noexcept {
    if (!canvas.Model()) {
        Log::Warning(LogEditorMaterial, "The material editor has no open graph to go home in");
        return false;
    }

    // 캔버스 그래프에서 결과 노드를 찾는다(UE RecenterEditor — 주 그래프 root 노드).
    Optional<Guid> result;
    bool graphFound = false;
    {
        auto read = canvas.Model()->Read();
        if (!read) {
            Log::Warning(LogEditorMaterial,
                         "The material editor could not read its graph to go home ({Error})",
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
                if (node.type == outputType) {
                    result = node.id;
                    break;
                }
            }

            break;
        }
    }

    if (!graphFound) {
        Log::Error(LogEditorMaterial, "The material editor canvas graph is not in its document");
        return false;
    }

    if (result) {
        // UE JumpToNode와 같이 그 노드 하나를 고르고 가운데에 둔다(배율 그대로).
        return canvas.JumpToNode(*result);
    }

    // 결과 노드가 없으면 보기 가운데를 원점으로 옮긴다(결과 노드 없음 Warning은 ME1c2c).
    const Vec2 size = canvas.GetGeometry().size;
    if (size.x <= 0.0f || size.y <= 0.0f) {
        Log::Warning(LogEditorMaterial,
                     "The material editor graph is not arranged yet; the view stays");
        return false;
    }

    GraphViewTransform view = canvas.View();
    view.SetCenter(Vec2(0.0f, 0.0f), size);
    canvas.SetView(view);
    return true;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

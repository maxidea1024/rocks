#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorCommands.h"

#include "Apply/MaterialApplyFlow.h"
#include "EditorMaterialLog.h"

#include <EditorMaterial/MaterialEditorIds.h>

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphEditorActions.h>
#include <GraphView/GraphFindResults.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace {

// Search 명령이다. 탭이 닫혔거나 다른 탭 뒤에 있으면 앞으로 가져온다.
ui::CommandAction MaterialSearchAction(const MaterialEditorCommandTargets& targets) noexcept {
    return {.execute = Delegate<void()>::CreateLambda(
                [docks = targets.docks, find = targets.find]() noexcept {
                    const SharedPtr<ui::DockManager> area = docks.Lock();
                    const SharedPtr<GraphFindResults> results = find.Lock();
                    if (!area || !results) {
                        return;
                    }

                    if (auto opened = area->InvokeTab(MaterialEditorFindResultsTab); !opened) {
                        Log::Error(LogEditorMaterial,
                                   "The Find Results tab could not be opened ({Error})",
                                   ErrorCodeName(opened.Error()));
                        return;
                    }

                    results->FocusSearch();
                }),
            .canExecute = Delegate<bool()>::CreateLambda(
                [canvas = targets.canvas, docks = targets.docks, find = targets.find]() noexcept {
                    return LockOpenGraphCanvas(canvas) && docks.Lock() && find.Lock();
                })};
}

// Stats 탭 토글이다. 다른 탭 뒤에 있어도 열린 탭이므로 닫는다(UE).
ui::CommandAction MaterialStatsAction(const WeakPtr<ui::DockManager>& docks) noexcept {
    return {.execute = Delegate<void()>::CreateLambda([docks]() noexcept {
                const SharedPtr<ui::DockManager> area = docks.Lock();
                if (!area) {
                    return;
                }

                const bool open = area->IsOpenInGroup(MaterialEditorStatsTab);
                const Result<void> toggled = open ? area->CloseInGroup(MaterialEditorStatsTab)
                                                  : area->InvokeTab(MaterialEditorStatsTab);
                if (!toggled) {
                    Log::Error(LogEditorMaterial, "The Stats tab could not be {Action} ({Error})",
                               open ? "closed" : "opened", ErrorCodeName(toggled.Error()));
                }
            }),
            .canExecute = Delegate<bool()>::CreateLambda(
                [docks]() noexcept { return static_cast<bool>(docks.Lock()); }),
            .isChecked = Delegate<bool()>::CreateLambda([docks]() noexcept {
                const SharedPtr<ui::DockManager> area = docks.Lock();
                return area && area->IsOpenInGroup(MaterialEditorStatsTab);
            })};
}

ui::CommandAction MaterialApplyAction(const WeakPtr<MaterialApplyFlow>& weak) noexcept {
    return {.execute = Delegate<void()>::CreateLambda([weak]() noexcept {
                if (const SharedPtr<MaterialApplyFlow> flow = weak.Lock()) {
                    flow->Apply();
                }
            }),
            .canExecute = Delegate<bool()>::CreateLambda([weak]() noexcept {
                const SharedPtr<MaterialApplyFlow> flow = weak.Lock();
                return flow && flow->HasUnapplied();
            })};
}

ui::CommandAction MaterialLivePreviewAction(const WeakPtr<MaterialApplyFlow>& weak) noexcept {
    return {.execute = Delegate<void()>::CreateLambda([weak]() noexcept {
                if (const SharedPtr<MaterialApplyFlow> flow = weak.Lock()) {
                    flow->SetLive(!flow->IsLive());
                }
            }),
            .canExecute = Delegate<bool()>::CreateLambda([weak]() noexcept {
                const SharedPtr<MaterialApplyFlow> flow = weak.Lock();
                return flow && flow->IsStarted();
            }),
            .isChecked = Delegate<bool()>::CreateLambda([weak]() noexcept {
                const SharedPtr<MaterialApplyFlow> flow = weak.Lock();
                return flow && flow->IsLive();
            })};
}

} // namespace

Result<SharedPtr<ui::CommandList>> MakeMaterialEditorCommandList(
    Allocator& allocator, SharedPtr<ui::CommandSet> set, const ui::BindingManager& bindings,
    const MaterialEditorCommandTargets& targets, Name outputType) noexcept {
    if (!set || !outputType.IsValid() || outputType.IsNone()) {
        return Result<SharedPtr<ui::CommandList>>::Failure(ErrorCode::InvalidArgument);
    }

    auto made = SharedPtr<ui::CommandList>::TryMake(allocator, allocator, *set, bindings);
    if (!made) {
        return Result<SharedPtr<ui::CommandList>>::Failure(made.Error());
    }

    const WeakPtr<GraphCanvas>& canvas = targets.canvas;
    // Home의 canExecute가 셋 공유 소유를 쥔다(목록이 부서질 때 함께 놓는다 — 목록은 셋을 참조로
    // 쥔다).
    ui::CommandList& list = *made.Value();
    Result<void> mapped =
        list.Map(MaterialEditorHomeCommand,
                 {.execute = Delegate<void()>::CreateLambda([canvas, outputType]() noexcept {
                      if (SharedPtr<GraphCanvas> locked = LockOpenGraphCanvas(canvas)) {
                          (void)GoMaterialEditorHome(*locked, outputType);
                      }
                  }),
                  .canExecute = Delegate<bool()>::CreateLambda([canvas, set]() noexcept {
                      return static_cast<bool>(LockOpenGraphCanvas(canvas));
                  })});
    if (mapped) {
        mapped = list.Map(MaterialEditorCurveWiresCommand,
                          GraphWireShapeAction(canvas, GraphWireShape::Curve));
    }

    if (mapped) {
        mapped = list.Map(MaterialEditorLineWiresCommand,
                          GraphWireShapeAction(canvas, GraphWireShape::Line));
    }

    if (mapped) {
        mapped = list.Map(MaterialEditorSearchCommand, MaterialSearchAction(targets));
    }

    if (mapped) {
        mapped = list.Map(MaterialEditorStatsCommand, MaterialStatsAction(targets.docks));
    }

    if (mapped) {
        mapped = list.Map(MaterialEditorApplyCommand, MaterialApplyAction(targets.apply));
    }

    if (mapped) {
        mapped =
            list.Map(MaterialEditorLivePreviewCommand, MaterialLivePreviewAction(targets.apply));
    }

    if (!mapped) {
        return Result<SharedPtr<ui::CommandList>>::Failure(mapped.Error());
    }

    return Result<SharedPtr<ui::CommandList>>::Success(Move(made.Value()));
}

bool GoMaterialEditorHome(GraphCanvas& canvas, Name outputType) noexcept {
    const Name homeTypes[] = {outputType};
    return GoToGraphHome(canvas, homeTypes);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

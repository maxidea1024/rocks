#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorCommands.h"

#include <EditorMaterial/MaterialEditorIds.h>

#include <Core/Delegate.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphEditorActions.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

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

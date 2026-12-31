#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TextureGraphEditorCommands.h"

#include "TextureGraphPreviews.h"

#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <EditorTextureGraph/TextureGraphEditorIds.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphEditorActions.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

Result<SharedPtr<ui::CommandList>>
MakeTextureGraphEditorCommandList(Allocator& allocator,
                                  TextureGraphEditorCommandArgs&& args) noexcept {
    using Made = Result<SharedPtr<ui::CommandList>>;
    if (!args.set || args.bindings == nullptr || !args.exportTextures.IsBound()) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    // 목록은 셋을 참조로만 쥐므로 명령이 재료를 통째로 살려 둔다.
    const ui::BindingManager& bindings = *args.bindings;
    auto shared = SharedPtr<TextureGraphEditorCommandArgs>::TryMake(allocator, Move(args));
    if (!shared) {
        return Made::Failure(shared.Error());
    }

    const SharedPtr<TextureGraphEditorCommandArgs> kept = shared.Value();
    auto list = SharedPtr<ui::CommandList>::TryMake(allocator, allocator, *kept->set, bindings);
    if (!list) {
        return Made::Failure(list.Error());
    }

    const auto isOpen = [kept]() noexcept {
        return static_cast<bool>(LockOpenGraphCanvas(kept->canvas));
    };
    Result<void> mapped =
        list.Value()->Map(TextureGraphEditorExportCommand,
                          {.execute = Delegate<void()>::CreateLambda(
                               [kept]() noexcept { kept->exportTextures.Execute(); }),
                           .canExecute = Delegate<bool()>::CreateLambda(isOpen)});
    if (mapped) {
        mapped = list.Value()->Map(
            TextureGraphEditorHomeCommand,
            {.execute = Delegate<void()>::CreateLambda([kept]() noexcept {
                 if (const SharedPtr<GraphCanvas> canvas = LockOpenGraphCanvas(kept->canvas)) {
                     (void)GoToGraphHome(*canvas, Span<const Name>(&kept->outputType, 1));
                 }
             }),
             .canExecute = Delegate<bool()>::CreateLambda(isOpen)});
    }

    if (mapped) {
        mapped = list.Value()->Map(TextureGraphEditorCurveWiresCommand,
                                   GraphWireShapeAction(kept->canvas, GraphWireShape::Curve));
    }

    if (mapped) {
        mapped = list.Value()->Map(TextureGraphEditorLineWiresCommand,
                                   GraphWireShapeAction(kept->canvas, GraphWireShape::Line));
    }

    if (mapped) {
        mapped = list.Value()->Map(
            TextureGraphEditorTilePreviewCommand,
            {.execute = Delegate<void()>::CreateLambda([kept]() noexcept {
                 if (const SharedPtr<TextureGraphPreviews> previews = kept->previews.Lock()) {
                     previews->SetTiled(!previews->IsTiled());
                 }
             }),
             .canExecute = Delegate<bool()>::CreateLambda(isOpen),
             .isChecked = Delegate<bool()>::CreateLambda([kept]() noexcept {
                 const SharedPtr<TextureGraphPreviews> previews = kept->previews.Lock();
                 return previews && previews->IsTiled();
             })});
    }

    return mapped ? Made::Success(Move(list.Value())) : Made::Failure(mapped.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

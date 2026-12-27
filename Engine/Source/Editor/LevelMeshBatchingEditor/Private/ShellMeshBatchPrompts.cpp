#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ShellMeshBatchPrompts.h"

#include <Core/Move.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>

namespace rocks::editor {

ShellMeshBatchPrompts::ShellMeshBatchPrompts(ShellExtensions& extensions) noexcept
    : extensions_(extensions) {
}

Result<void> ShellMeshBatchPrompts::AskPath(const ui::Element& from,
                                            const ShellPathDialogArgs& args,
                                            PathDialogCallback&& done) noexcept {
    const PanelServices* services = extensions_.Services();
    if (services == nullptr || services->assetBrowsing == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return services->assetBrowsing->OpenPathDialog(from, args, Move(done));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

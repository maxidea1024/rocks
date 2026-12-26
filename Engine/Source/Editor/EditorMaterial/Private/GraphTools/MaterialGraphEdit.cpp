#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialGraphEdit.h"

#include "../EditorMaterialLog.h"

#include <Core/Diagnostics/Log.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphViewModel.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphCommand.h>

namespace rocks::editor {

SharedPtr<GraphViewModel> EditableMaterialGraph(const WeakPtr<GraphCanvas>& canvas) noexcept {
    const SharedPtr<GraphCanvas> shown = canvas.Lock();
    if (!shown || !shown->Model() || shown->Model()->IsReadOnly()) {
        return {};
    }

    return shown->Model();
}

bool RunMaterialGraphEdit(GraphViewModel& model, const nodegraph::GraphCommandList& list,
                          const Text& title, StringView what) noexcept {
    const GraphEditResult done = model.Execute(list, title);
    if (!done.IsSuccess()) {
        Log::Error(LogEditorMaterial,
                   "The material editor could not {Action} ({Error}, issue {Issue}, {Reason} in "
                   "command {Command})",
                   what, ErrorCodeName(done.error), static_cast<uint32>(done.issue),
                   StringView(nodegraph::GraphCommandReasonName(done.failure.reason)),
                   done.failure.command);
    }

    return done.IsSuccess();
}

bool FinishMaterialGraphEdit(GraphViewModel& model, const Result<void>& built,
                             const nodegraph::GraphCommandList& list, const TextLiteral& title,
                             StringView what) noexcept {
    if (!built) {
        Log::Error(LogEditorMaterial, "The material graph could not {What} ({Error})", what,
                   ErrorCodeName(built.Error()));
        return false;
    }

    return list.Size() == 0 || RunMaterialGraphEdit(model, list, Text(title), what);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

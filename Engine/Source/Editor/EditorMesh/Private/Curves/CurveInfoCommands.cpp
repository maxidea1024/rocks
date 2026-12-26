#include "CurveInfoCommands.h"

#include <EditorMesh/MeshEditorIds.h>
#include <Input/InputTypes.h>
#include <UiCore/KeyChord.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

Result<void> DefineCurveInfoCommands(ui::CommandSet& set, TextLiteral category) noexcept {
    // UE CurveViewerCommands의 글과 키다.
    return set.Find(SkeletalMeshFindCurveUsesCommand) != nullptr
               ? Result<void>::Success()
               : set.Add(SkeletalMeshFindCurveUsesCommand,
                         Loc("AnimCurves.Commands.FindUses", "Find Curve Uses"),
                         Loc("AnimCurves.Commands.FindUsesToolTip",
                             "Open the find/replace tab to find all uses of this curve"),
                         {.primary = {.key = input::Key::F3}, .secondary = {}}, category);
}

} // namespace rocks::editor

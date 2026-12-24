#include "SkeletonSelfCheck.h"

#include "../EditorMeshLog.h"
#include "MeshSkeletonTools.h"
#include "SkeletonTree.h"
#include "SkeletonTreePanel.h"

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>

namespace rocks::editor {

namespace skeleton_self_check_file {

namespace {

constexpr StringView SkeletonTreeCaptureName = "SkeletalMeshSkeletonTree.ppm";

bool Expect(bool condition, StringView what, bool& passed) noexcept {
    if (!condition) {
        Log::Error(LogEditorMesh, "Skeleton self check failed: {Check}", what);
        passed = false;
    }

    return condition;
}

} // namespace

} // namespace skeleton_self_check_file

using namespace skeleton_self_check_file;

bool CheckSkeletonTree(MeshSkeletonTools& tools, const PanelSelfCheckContext& context) noexcept {
    if (!context.drawFrames.IsBound() || !context.capture.IsBound()) {
        return true;
    }

    bool passed = true;
    const SkeletonTreePanel* const panel = tools.Tab() ? tools.Tab()->Panel() : nullptr;
    if (!Expect(tools.State() && panel != nullptr && panel->Tree() != nullptr,
                "the tab has its tree", passed)) {
        return false;
    }

    SkeletonState& state = *tools.State();
    const Span<const SkeletonItem> items = state.Model().Items();
    if (!Expect(!items.IsEmpty() && context.drawFrames.Execute() &&
                    panel->Tree()->FindRow(0) != nullptr,
                "the first bone has a row", passed)) {
        return false;
    }

    Expect(state.Selection().SelectOne(items[0].ref).IsOk() && context.drawFrames.Execute() &&
               panel->Tree()->State().Selection().IsSelected(items[0].ref),
           "the first bone is selected", passed);
    Expect(context.capture.Execute(SkeletonTreeCaptureName), "the capture is written", passed);
    state.Selection().Clear();
    return Expect(context.drawFrames.Execute(), "the tree draws without a selection", passed) &&
           passed;
}

} // namespace rocks::editor

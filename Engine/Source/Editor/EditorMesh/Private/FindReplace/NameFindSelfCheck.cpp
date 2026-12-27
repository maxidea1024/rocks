#include "NameFindSelfCheck.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Curves/MeshCurveTools.h"
#include "../EditorMeshLog.h"
#include "NameFindList.h"
#include "NameFindPanel.h"
#include "NameFindTab.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMesh/MeshEditorIds.h>
#include <ToolElements/Docking/DockManager.h>

namespace rocks::editor {

namespace name_find_self_check_file {

namespace {

constexpr StringView CaptureName = "SkeletalMeshFindReplace.ppm";
constexpr StringView AddedCurves[] = {"SelfCheckSmile_L", "SelfCheckSmile_R"};

bool Expect(bool condition, StringView what, bool& passed) noexcept {
    if (!condition) {
        Log::Error(LogEditorMesh, "Find/Replace self check failed: {Check}", what);
        passed = false;
    }

    return condition;
}

bool AddCurves(const MeshCurveTools& tools) noexcept {
    bool added = tools.Edits() && tools.Edits()->CanEdit();
    for (const StringView name : AddedCurves) {
        added = added && tools.Edits()->Add(name).IsOk();
    }

    return added;
}

} // namespace

} // namespace name_find_self_check_file

using namespace name_find_self_check_file;

bool CheckNameFind(const NameFindSelfCheckArgs& args,
                   const PanelSelfCheckContext& context) noexcept {
    if (!context.drawFrames.IsBound() || !context.capture.IsBound()) {
        return true;
    }

    bool passed = true;
    const usize records = args.history.UndoCount();
    if (Expect(AddCurves(args.curves), "the mesh gets two curves", passed) &&
        Expect(args.docks.OpenTab(SkeletalMeshEditorFindReplaceTab).IsOk() &&
                   context.drawFrames.Execute() && args.tab.Panel() != nullptr,
               "the tab opens", passed)) {
        NameFindPanel& panel = *args.tab.Panel();
        Expect(panel.Find(AnimationNameKind::Curve, "selfchecksmile").IsOk() &&
                   context.drawFrames.Execute() && args.tab.State()->Results().Size() == 1 &&
                   args.tab.State()->Results()[0].names.Size() == 2 &&
                   panel.List()->RootCount() == 1,
               "the unsaved curves are found", passed);
        Expect(context.capture.Execute(CaptureName), "the capture of the tab is written", passed);
    }

    bool undone = true;
    while (undone && args.history.UndoCount() > records) {
        undone = args.history.Undo().IsOk();
    }

    Expect(undone && context.drawFrames.Execute() &&
               (args.tab.Panel() == nullptr || args.tab.State()->Results().IsEmpty()),
           "the curves are undone and not found", passed);
    Expect(!args.docks.IsOpen(SkeletalMeshEditorFindReplaceTab) ||
               (args.docks.CloseTab(SkeletalMeshEditorFindReplaceTab).IsOk() &&
                context.drawFrames.Execute()),
           "the tab closes", passed);
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

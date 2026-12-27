#include "CurveInfoSelfCheck.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../EditorMeshLog.h"
#include "../Skeleton/SkeletonDetailsTab.h"
#include "CurveDetailsPanel.h"
#include "CurveInfoList.h"
#include "CurveInfoPanel.h"
#include "CurveInfoRow.h"
#include "MeshCurveTools.h"

#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMesh/MeshEditorIds.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>

namespace rocks::editor {

namespace curve_info_self_check_file {

namespace {

constexpr StringView CaptureName = "SkeletalMeshAnimCurves.ppm";
constexpr StringView AddedCurves[] = {"Blink", "Emissive", "Smile"};
constexpr uint8 ShownMaxLod = 1;

bool Expect(bool condition, StringView what, bool& passed) noexcept {
    if (!condition) {
        Log::Error(LogEditorMesh, "Curve self check failed: {Check}", what);
        passed = false;
    }

    return condition;
}

// 커브 셋을 더하고, 끝의 것에 표시 둘과 연결 본 둘, Max LOD를 넣는다. 더한 것을 고른 채로 둔다.
bool AddCurves(const MeshCurveTools& tools) noexcept {
    CurveInfoEdits& edits = *tools.Edits();
    const CurveInfoState& state = *tools.State();
    bool added = edits.CanEdit();
    for (const StringView name : AddedCurves) {
        added = added && edits.Add(name).IsOk();
    }

    if (!added || state.Selected().Size() != 1) {
        return false;
    }

    const Name last = state.Selected()[0];
    const Span<const Name> curve(&last, 1);
    return edits.SetFlag(last, CurveInfoFlag::MorphTarget, true).IsOk() &&
           edits.SetFlag(last, CurveInfoFlag::Material, true).IsOk() &&
           edits.AddBone(curve).IsOk() && edits.AddBone(curve).IsOk() &&
           edits.SetMaxLod(curve, ShownMaxLod).IsOk();
}

} // namespace

} // namespace curve_info_self_check_file

using namespace curve_info_self_check_file;

bool CheckCurveInfos(const CurveInfoSelfCheckArgs& args,
                     const PanelSelfCheckContext& context) noexcept {
    if (!context.drawFrames.IsBound() || !context.capture.IsBound()) {
        return true;
    }

    bool passed = true;
    const usize records = args.history.UndoCount();
    if (Expect(args.tools.State() && AddCurves(args.tools), "the mesh gets three curves", passed) &&
        Expect(args.docks.ActivateTab(SkeletalMeshEditorAnimCurvesTab).IsOk() &&
                   args.docks.ActivateTab(SkeletalMeshEditorDetailsTab).IsOk() &&
                   context.drawFrames.Execute() && args.tools.Tab()->Panel() != nullptr &&
                   args.details.CurvePanel() != nullptr,
               "the tab and the details open", passed)) {
        const CurveInfoList& list = *args.tools.Tab()->Panel()->List();
        const CurveDetailsPanel& details = *args.details.CurvePanel();
        const Name shown = args.tools.State()->Selected()[0];
        Expect(list.RootCount() >= 3 && list.FindRow(shown) != nullptr, "the curves have rows",
               passed);
        if (Expect(args.details.ShowsCurves() && details.IsGridShown() &&
                       details.Rows()->Curves().Size() == 1,
                   "the details show the selected curve", passed)) {
            Expect(details.Grid()
                           ->SetExpanded(CurveInfoRows::KeyOf(CurveInfoField::Bones), true)
                           .IsOk() &&
                       context.drawFrames.Execute() && details.Rows()->BoneButton(1),
                   "the connected bones have rows", passed);
        }

        Expect(context.capture.Execute(CaptureName), "the capture of the tab is written", passed);
    }

    // 메시와 앞의 탭을 되돌린다. 없어진 커브는 고른 것에서 빠진다.
    bool undone = true;
    while (undone && args.history.UndoCount() > records) {
        undone = args.history.Undo().IsOk();
    }

    Expect(undone && args.tools.State()->Selected().IsEmpty() &&
               args.docks.ActivateTab(SkeletalMeshEditorSkeletonTreeTab).IsOk() &&
               args.docks.ActivateTab(SkeletalMeshEditorAssetDetailsTab).IsOk() &&
               context.drawFrames.Execute(),
           "the curves are undone", passed);
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

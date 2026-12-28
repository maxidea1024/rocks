#include "SkeletonSelfCheck.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../EditorMeshLog.h"
#include "../MeshEditorWindow.h"
#include "../Preview/MeshPreview.h"
#include "../Viewport/ViewportSelfCheck.h"
#include "BoneDrawSize.h"
#include "MeshSkeletonTools.h"
#include "SkeletonBoneDetailsPanel.h"
#include "SkeletonBonePose.h"
#include "SkeletonBlendHeader.h"
#include "SkeletonEditing.h"
#include "SkeletalMeshViewTool.h"
#include "SkeletonDetailsPanel.h"
#include "SkeletonTree.h"
#include "SkeletonTreePanel.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/Rotator.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMesh/MeshEditorIds.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/ToolBars/ToolBarComboButton.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::editor {

namespace skeleton_self_check_file {

namespace {

constexpr StringView SkeletonTreeCaptureName = "SkeletalMeshSkeletonTree.ppm";
constexpr StringView BonePickerCaptureName = "SkeletalMeshVirtualBonePicker.ppm";
constexpr StringView BoneReductionCaptureName = "SkeletalMeshBoneReductionMenu.ppm";
constexpr StringView RemoveChildrenLabel = "Remove Children...";
constexpr StringView RetargetingCaptureName = "SkeletalMeshRetargeting.ppm";
constexpr StringView BlendProfileCaptureName = "SkeletalMeshBlendProfile.ppm";
constexpr StringView BlendNameCaptureName = "SkeletalMeshBlendProfileName.ppm";
constexpr StringView SelfCheckProfileName = "RocksSelfCheck";
constexpr StringView BonesCaptureName = "SkeletalMeshViewportBones.ppm";
constexpr StringView BonesMenuCaptureName = "SkeletalMeshViewportBonesMenu.ppm";
constexpr StringView BonePoseCaptureName = "SkeletalMeshBonePose.ppm";
constexpr StringView SocketCaptureName = "SkeletalMeshSocketGizmo.ppm";
constexpr StringView BonesMenuLabel = "Bones";
constexpr StringView AddVirtualBoneLabel = "Add Virtual Bone";

bool Expect(bool condition, StringView what, bool& passed) noexcept {
    if (!condition) {
        Log::Error(LogEditorMesh, "Skeleton self check failed: {Check}", what);
        passed = false;
    }

    return condition;
}

// 자세가 있는 본을 모두 고른다.
Result<void> SelectAllJoints(const SkeletonPose& pose, SkeletonSelection& selection) noexcept {
    Array<SkeletonItemRef> refs(pose.GetAllocator());
    for (const SkeletonJoint& joint : pose.Joints()) {
        if (joint.evaluated && !joint.ref.name.IsNone()) {
            if (auto added = refs.TryPushBack(joint.ref); !added) {
                return added;
            }
        }
    }

    selection.Select(Move(refs));
    return Result<void>::Success();
}

// panel에서 글이 label인 항목이다.
ui::MenuRow* FindRow(ui::Element* panel, StringView label) noexcept {
    for (usize index = 0; panel != nullptr && index < panel->ChildCount(); ++index) {
        auto* const row = ui::ElementCast<ui::MenuRow>(panel->ChildAt(index));
        if (row != nullptr && row->LabelText() == label) {
            return row;
        }
    }

    return nullptr;
}

// 고른 본의 "+" 메뉴에서 타깃 본 고르개를 열어 찍는다.
void CaptureBonePicker(const SkeletonTreePanel& panel, const PanelSelfCheckContext& context,
                       bool& passed) noexcept {
    ui::MenuAnchor& add = *panel.NewButton();
    if (!Expect(add.OpenFocused().IsOk() && context.drawFrames.Execute() && add.IsOpen(),
                "the menu of the add button opens", passed)) {
        return;
    }

    ui::MenuRow* const row = FindRow(add.MenuContent(), AddVirtualBoneLabel);
    if (Expect(row != nullptr, "the menu adds virtual bones", passed)) {
        if (row->IsEnabled()) {
            Expect(row->OpenSubMenuFocused(0).IsOk() && context.drawFrames.Execute() &&
                       row->IsOpen() && context.capture.Execute(BonePickerCaptureName),
                   "the capture of the bone picker is written", passed);
        } else {
            Log::Info(LogEditorMesh, "Skeleton self check: the skeleton is read-only; the bone "
                                     "picker is not checked");
        }
    }

    add.Close();
}

// 고른 본의 문맥 메뉴에서 LOD에서 자식을 빼는 하위 메뉴를 열어 찍는다.
void CaptureBoneReductionMenu(const SkeletonTree& tree, const PanelSelfCheckContext& context,
                              bool& passed) noexcept {
    ui::MenuAnchor& anchor = *tree.ContextMenu();
    if (!Expect(anchor.OpenAt(Vec2{40.0f, 20.0f}).IsOk() && context.drawFrames.Execute() &&
                    anchor.IsOpen(),
                "the context menu of the tree opens", passed)) {
        return;
    }

    ui::MenuRow* const row = FindRow(anchor.MenuContent(), RemoveChildrenLabel);
    if (Expect(row != nullptr, "the context menu removes bones from LODs", passed)) {
        if (row->IsEnabled()) {
            Expect(row->OpenSubMenuFocused(0).IsOk() && context.drawFrames.Execute() &&
                       row->IsOpen() && context.capture.Execute(BoneReductionCaptureName),
                   "the capture of the bone reduction menu is written", passed);
        } else {
            Log::Info(LogEditorMesh, "Skeleton self check: the mesh is read-only or has one bone; "
                                     "the bone reduction menu is not captured");
        }
    }

    anchor.Close();
}

// 지금 열린 Show 메뉴의 Bones 항목이다. 메뉴가 닫혀 있으면 null이다.
ui::MenuRow* FindBonesRow(MeshEditorWindow& window) noexcept {
    ui::ToolBarComboButton* const show = FindViewportShowCombo(*window.Viewport());
    return show != nullptr && show->IsOpen() ? FindRow(show->MenuContent(), BonesMenuLabel)
                                             : nullptr;
}

// Show 메뉴에서 Bones 하위 메뉴를 열어 찍는다. 툴바는 viewport 안에 있다. 앞의 검사가 툴바를 다시
// 짓게 했으면 다음 프레임에 단추가 바뀌므로, 먼저 그리고 그린 뒤에는 단추와 항목을 다시 찾는다.
void CaptureBonesMenu(MeshEditorWindow& window, const PanelSelfCheckContext& context,
                      bool& passed) noexcept {
    const bool drawn = DrawViewportScene(context);
    ui::ToolBarComboButton* const show = FindViewportShowCombo(*window.Viewport());
    ui::MenuRow* const closed =
        drawn && show != nullptr && show->Open().IsOk() && context.drawFrames.Execute()
            ? FindBonesRow(window)
            : nullptr;
    if (Expect(closed != nullptr, "the Show menu opens", passed)) {
        const bool opened = closed->OpenSubMenuFocused(0).IsOk() && context.drawFrames.Execute();
        const ui::MenuRow* const bones = opened ? FindBonesRow(window) : nullptr;
        Expect(bones != nullptr && bones->IsOpen() && context.capture.Execute(BonesMenuCaptureName),
               "the capture of the Bones menu is written", passed);
    }

    if (ui::ToolBarComboButton* const opened = FindViewportShowCombo(*window.Viewport())) {
        opened->Close();
    }
}

} // namespace

} // namespace skeleton_self_check_file

using namespace skeleton_self_check_file;

bool CheckSkeletonTree(MeshEditorWindow& window, const PanelSelfCheckContext& context) noexcept {
    if (!context.drawFrames.IsBound() || !context.capture.IsBound()) {
        return true;
    }

    bool passed = true;
    const MeshSkeletonTools* const tools = window.Skeleton();
    const SkeletonTreePanel* const panel =
        tools != nullptr && tools->Tab() ? tools->Tab()->Panel() : nullptr;
    if (!Expect(panel != nullptr && panel->Tree() != nullptr && tools->State(),
                "the tab has its tree", passed)) {
        return false;
    }

    SkeletonState& state = *tools->State();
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
    CaptureBonePicker(*panel, context, passed);
    CaptureBoneReductionMenu(*panel->Tree(), context, passed);
    state.Selection().Clear();
    return Expect(context.drawFrames.Execute(), "the tree draws without a selection", passed) &&
           passed;
}

bool CheckSkeletalMeshView(MeshEditorWindow& window,
                           const PanelSelfCheckContext& context) noexcept {
    if (!context.drawFrames.IsBound() || !context.capture.IsBound()) {
        return true;
    }

    bool passed = true;
    SkeletalMeshViewTool* const tool = window.SkeletalViewTool();
    if (!Expect(tool != nullptr && window.Skeleton() != nullptr && window.Preview() != nullptr,
                "the window has a viewport tool", passed) ||
        !Expect(DrawViewportScene(context) && !tool->Pose().Joints().IsEmpty(),
                "the viewport reads the pose of the mesh", passed)) {
        return false;
    }

    const EditorPreviewViewport& viewport = *window.Preview()->Viewport();
    SkeletonSelection& selection = window.Skeleton()->State()->Selection();
    tool->SetBoneNamesShown(true);
    tool->SetSocketsShown(true);
    Expect(SelectAllJoints(tool->Pose(), selection).IsOk() && !selection.Items().IsEmpty() &&
               DrawViewportScene(context) && !tool->Overlay()->Names().IsEmpty() &&
               context.capture.Execute(BonesCaptureName),
           "the capture of the bones is written", passed);
    tool->SetSocketsShown(false);
    tool->SetBoneNamesShown(false);

    // 하나를 고르고 그 구를 누른다. 어느 보기든 고른 본은 그린다. 빈 곳을 누른 것이면 고른 것이
    // 없어진다. 사용자가 본을 그리지 않는 보기를 저장해 두었으면 누를 것이 없다.
    const SkeletonItemRef bone = tool->Pose().Joints()[0].ref;
    const Transform place = tool->Pose().Transforms()[0];
    const Vec3d edge =
        place.translation + place.rotation.RotateVector(Vec3d::UnitX()) * tool->BoneSize().Value();
    if (tool->Options().boneDrawMode == BoneDrawMode::None) {
        Log::Info(LogEditorMesh, "Skeleton self check: the saved settings hide the bones; the "
                                 "click on a bone is not checked");
    } else {
        Expect(selection.SelectOne(bone).IsOk() && DrawViewportScene(context) &&
                   ClickViewportAt(viewport, edge, context) && selection.Items().Size() == 1 &&
                   selection.IsSelected(bone),
               "a click selects the bone", passed);
    }

    selection.Clear();
    CaptureBonesMenu(window, context, passed);
    return Expect(DrawViewportScene(context) && tool->Overlay()->Names().IsEmpty(),
                  "the viewport draws without a selection", passed) &&
           passed;
}

bool CheckSkeletonBonePose(MeshEditorWindow& window, TransactionHistory& history,
                           const PanelSelfCheckContext& context) noexcept {
    if (!context.drawFrames.IsBound() || !context.capture.IsBound()) {
        return true;
    }

    bool passed = true;
    SkeletalMeshViewTool* const tool = window.SkeletalViewTool();
    const MeshSkeletonTools* const tools = window.Skeleton();
    const SharedPtr<ui::DockManager> docks = window.Docks();
    if (!Expect(tool != nullptr && tools != nullptr && docks && tools->State() &&
                    tools->BonePose() && !tools->State()->Model().Items().IsEmpty(),
                "the window has the bone tools", passed)) {
        return false;
    }

    SkeletonSelection& selection = tools->State()->Selection();
    SkeletonBonePose& bones = *tools->BonePose();
    const SkeletonItemRef bone = tools->State()->Model().Items()[0].ref;
    const usize records = history.UndoCount();
    const auto isTurned = [tool, &bone]() noexcept {
        const uint32 joint = tool->Pose().Find(bone);
        return joint != NoSkeletonJoint &&
               AngularDistance(tool->Pose().Transforms()[joint].rotation,
                               tool->Pose().Bases()[joint].rotation) > 0.5;
    };
    const PreviewBoneOffset turn{
        .bone = bone.name,
        .offset = Transform(Rotator<double>(0.0, 0.0, 60.0).ToQuaternion(), Vec3d(), Vec3d::One())};
    Expect(selection.SelectOne(bone).IsOk() && bones.Set("Rotate Bone", {&turn, 1}).IsOk() &&
               docks->ActivateTab(SkeletalMeshEditorDetailsTab).IsOk() &&
               DrawViewportScene(context) && tool->Gizmo().Frame().HasValue() && isTurned(),
           "the preview shows a turned bone with a gizmo", passed);
    const SkeletonBoneDetailsPanel* const details = tools->DetailsTab()->BonePanel();
    Expect(details != nullptr && details->GetVisibility() == ui::Visibility::Visible,
           "the details show the bone", passed);
    Expect(context.capture.Execute(BonePoseCaptureName), "the capture of the bone is written",
           passed);

    // 돌린 본과 앞으로 가져온 탭을 되돌린다.
    Expect(history.UndoCount() == records + 1 && history.Undo().IsOk() && bones.Offsets().IsEmpty(),
           "the bone is undone", passed);
    Expect(DrawViewportScene(context) && !isTurned(), "the preview shows the bone turned back",
           passed);
    selection.Clear();
    return Expect(docks->ActivateTab(SkeletalMeshEditorAssetDetailsTab).IsOk() &&
                      DrawViewportScene(context) && !tool->Gizmo().Frame().HasValue(),
                  "the viewport draws without the bone", passed) &&
           passed;
}

bool CheckSkeletonSocket(MeshEditorWindow& window, TransactionHistory& history,
                         const PanelSelfCheckContext& context) noexcept {
    if (!context.drawFrames.IsBound() || !context.capture.IsBound()) {
        return true;
    }

    bool passed = true;
    SkeletalMeshViewTool* const tool = window.SkeletalViewTool();
    const MeshSkeletonTools* const tools = window.Skeleton();
    const SharedPtr<ui::DockManager> docks = window.Docks();
    if (!Expect(tool != nullptr && tools != nullptr && docks && tools->State() &&
                    !tools->State()->Model().Items().IsEmpty(),
                "the window has the socket tools", passed)) {
        return false;
    }

    SkeletonSelection& selection = tools->State()->Selection();
    SkeletonEditing& editing = *tools->Editing();
    const usize records = history.UndoCount();
    Expect(selection.SelectOne(tools->State()->Model().Items()[0].ref).IsOk(),
           "the first bone is selected", passed);
    if (!editing.CanAdd()) {
        Log::Info(LogEditorMesh, "Skeleton self check: the skeleton is read-only; the socket gizmo "
                                 "is not checked");
        selection.Clear();
        return passed;
    }

    Expect(editing.Add().IsOk() && docks->ActivateTab(SkeletalMeshEditorDetailsTab).IsOk() &&
               DrawViewportScene(context) && tool->Gizmo().Frame().HasValue(),
           "a new socket has a gizmo", passed);
    const SkeletonDetailsPanel* const details = tools->DetailsTab()->Panel();
    Expect(details != nullptr && details->IsGridShown(), "the details show the socket", passed);
    Expect(context.capture.Execute(SocketCaptureName), "the capture of the socket is written",
           passed);

    // 더한 소켓과 앞으로 가져온 탭을 되돌린다.
    Expect(history.UndoCount() == records + 1 && history.Undo().IsOk(), "the socket is undone",
           passed);
    selection.Clear();
    return Expect(docks->ActivateTab(SkeletalMeshEditorAssetDetailsTab).IsOk() &&
                      DrawViewportScene(context) && !tool->Gizmo().Frame().HasValue(),
                  "the viewport draws without the socket", passed) &&
           passed;
}

namespace {

// 첫 항목에서 가상 본을 이을 수 있는 가장 뒤의 스켈레톤 본이다. 메시의 본이 앞이라 뒤의 본은 깊거나
// 스켈레톤에만 있는 본이다. 이미 이어진 본은 건너뛴다. 없으면 비어 있다.
Optional<Name> FindFreeVirtualBoneTarget(Span<const SkeletonItem> items) noexcept {
    for (usize i = items.Size(); i > 1; --i) {
        const SkeletonItem& bone = items[i - 1];
        if (!bone.retargetMode.HasValue()) {
            continue;
        }

        bool linked = false;
        for (const SkeletonItem& item : items) {
            linked = linked || (item.ref.kind == SkeletonItemKind::VirtualBone &&
                                item.parent == 0 && item.target == bone.ref.name);
        }

        if (!linked) {
            return bone.ref.name;
        }
    }

    return {};
}

} // namespace

bool CheckSkeletonRetargeting(MeshEditorWindow& window, TransactionHistory& history,
                              const PanelSelfCheckContext& context) noexcept {
    if (!context.drawFrames.IsBound() || !context.capture.IsBound()) {
        return true;
    }

    bool passed = true;
    const MeshSkeletonTools* const tools = window.Skeleton();
    const SkeletonTreePanel* const panel =
        tools != nullptr && tools->Tab() ? tools->Tab()->Panel() : nullptr;
    if (!Expect(panel != nullptr && panel->Tree() != nullptr && tools->State() &&
                    !tools->State()->Model().Items().IsEmpty(),
                "the tab has its bones", passed)) {
        return false;
    }

    SkeletonState& state = *tools->State();
    SkeletonTree& tree = *panel->Tree();
    const Span<const SkeletonItem> items = state.Model().Items();
    const Optional<Name> target = FindFreeVirtualBoneTarget(items);
    const usize records = history.UndoCount();
    Expect(state.Selection().SelectOne(items[0].ref).IsOk(), "the first bone is selected", passed);
    const bool adds = target.HasValue() && tools->Editing()->CanAddVirtualBones();
    if (adds) {
        Expect(tools->Editing()->AddVirtualBones(target.Value()).IsOk(), "a virtual bone is added",
               passed);
    } else {
        Log::Info(LogEditorMesh, "Skeleton self check: no virtual bone can be added; only the "
                                 "retargeting column is checked");
    }

    tree.SetRetargetingShown(true);
    Expect(context.drawFrames.Execute() && tree.IsRetargetingShown() &&
               context.capture.Execute(RetargetingCaptureName),
           "the capture of the retargeting column is written", passed);

    if (adds) {
        Expect(history.UndoCount() == records + 1 && history.Undo().IsOk(),
               "the virtual bone is undone", passed);
    }

    tree.SetRetargetingShown(false);
    state.Selection().Clear();
    return Expect(context.drawFrames.Execute() && !tree.IsRetargetingShown(),
                  "the tree draws without the column", passed) &&
           passed;
}

bool CheckSkeletonBlendProfiles(MeshEditorWindow& window, TransactionHistory& history,
                                const PanelSelfCheckContext& context) noexcept {
    if (!context.drawFrames.IsBound() || !context.capture.IsBound()) {
        return true;
    }

    bool passed = true;
    const MeshSkeletonTools* const tools = window.Skeleton();
    const SkeletonTreePanel* const panel =
        tools != nullptr && tools->Tab() ? tools->Tab()->Panel() : nullptr;
    if (!Expect(panel != nullptr && panel->Tree() != nullptr && tools->State() &&
                    !tools->State()->Model().Items().IsEmpty(),
                "the tab has its bones", passed)) {
        return false;
    }

    if (!tools->Editing()->CanEdit(SkeletonItemKind::Bone)) {
        Log::Info(LogEditorMesh, "Skeleton self check: the skeleton is read-only; the blend "
                                 "profile column is not checked");
        return true;
    }

    SkeletonTree& tree = *panel->Tree();
    // 항목의 배열은 편집이 다시 만든다.
    const SkeletonItemRef bone = tools->State()->Model().Items()[0].ref;
    const usize records = history.UndoCount();
    const auto made = tools->Editing()->CreateBlendProfile(SelfCheckProfileName,
                                                           BoneBlendProfileMode::WeightFactor);
    if (!Expect(made.IsOk(), "a blend profile is created", passed)) {
        return false;
    }

    tree.PickBlendProfile(made.Value());
    Expect(tree.SetBlendScale(made.Value(), bone, 2.5f, false), "a blend scale is set", passed);
    Expect(context.drawFrames.Execute() && tree.IsBlendColumnShown(), "the column is shown",
           passed);
    ui::MenuAnchor* const menu = tree.Header()->ColumnMenuButton(SkeletonBlendColumn);
    if (Expect(menu != nullptr && menu->OpenFocused().IsOk(), "the menu of the column opens",
               passed)) {
        Expect(context.drawFrames.Execute() && menu->IsOpen() &&
                   context.capture.Execute(BlendProfileCaptureName),
               "the capture of the blend profile column is written", passed);
        menu->Close();
    }

    tree.BeginRenameBlendProfile();
    Expect(context.drawFrames.Execute() && tree.BlendHeader()->IsEditing() &&
               context.capture.Execute(BlendNameCaptureName),
           "the capture of the profile name editor is written", passed);
    tree.BlendHeader()->Cancel();

    tree.PickBlendProfile({});
    while (history.UndoCount() > records) {
        if (!Expect(history.Undo().IsOk(), "the blend profile is undone", passed)) {
            break;
        }
    }

    Expect(tree.Header()->SetColumnVisible(SkeletonBlendColumn, false).IsOk(),
           "the column is hidden", passed);
    return Expect(context.drawFrames.Execute() && !tree.IsBlendColumnShown(),
                  "the tree draws without the column", passed) &&
           passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

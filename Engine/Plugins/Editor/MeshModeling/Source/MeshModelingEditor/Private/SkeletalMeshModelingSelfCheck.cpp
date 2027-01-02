#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletalMeshModelingSelfCheck.h"

#include "EditedMeshPreview.h"
#include "MeshModelingEditorLog.h"
#include "SkeletalMeshModeling.h"
#include "Toolbox/EditSkinWeightsLayout.h"
#include "Toolbox/MeshToolOverlay.h"
#include "Toolbox/MeshToolbox.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <DynamicMesh/DynamicMesh.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMesh/MeshEditorHost.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>
#include <Inspector/InspectorView.h>
#include <MeshModelingTools/MeshToolSession.h>
#include <MeshModelingTools/Tools/EditSkinWeightsActions.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.generated.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.h>
#include <Platform/Clock.h>
#include <SkeletonView/SkeletonModel.h>
#include <SkeletonView/SkeletonSelection.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiFramework/Layout/WrapStack.h>

namespace rocks::editor {

namespace skeletal_mesh_modeling_self_check_file {

constexpr StringView ToolboxCaptureName = "SkeletalMeshToolbox.ppm";
constexpr StringView ToolCaptureName = "SkeletalMeshToolActive.ppm";
constexpr StringView AcceptedCaptureName = "SkeletalMeshToolAccepted.ppm";
constexpr StringView UndoneCaptureName = "SkeletalMeshToolUndone.ppm";

constexpr StringView CheckedGroup = "Deform";
constexpr StringView CheckedTool = "Smooth";
constexpr StringView SkinCaptureName = "SkeletalMeshBindSkin.ppm";
constexpr StringView SkinGroup = "Skin";
constexpr StringView SkinTool = "BindSkin";
constexpr StringView PaintCaptureName = "SkeletalMeshEditSkinWeights.ppm";
constexpr StringView VerticesCaptureName = "SkeletalMeshSelectedVertices.ppm";
constexpr StringView FacesCaptureName = "SkeletalMeshSelectedFaces.ppm";
constexpr StringView PaintTool = "EditSkinWeights";
// 도구의 계산은 작업 스레드에서 돈다. 이 시간이 지나도 결과가 없으면 실패다.
constexpr double ResultSeconds = 60.0;

bool Expect(bool condition, StringView what, bool& passed) noexcept {
    if (!condition) {
        Log::Error(LogMeshModelingEditor, "Mesh tool self check failed: {Check}", what);
        passed = false;
    }

    return condition;
}

// 바뀐 장면은 다음 프레임에 실리고, 그 그림은 한 번 더 그린 뒤에 보인다.
bool DrawSettled(const PanelSelfCheckContext& context) noexcept {
    return context.drawFrames.Execute() && context.drawFrames.Execute() &&
           context.drawFrames.Execute();
}

// 켜진 도구의 결과가 나올 때까지 프레임을 그린다.
bool WaitForResult(const MeshToolSession& session, const PanelSelfCheckContext& context) noexcept {
    const double frequency = static_cast<double>(platform::MonotonicTickFrequency());
    const uint64 start = platform::MonotonicTicks();
    while (session.IsActive() && !session.CanAccept()) {
        const double elapsed = static_cast<double>(platform::MonotonicTicks() - start) / frequency;
        if (elapsed > ResultSeconds || !context.drawFrames.Execute()) {
            return false;
        }
    }

    return session.IsActive();
}

// 켜진 도구의 계산이 끝날 때까지 프레임을 그린다.
bool WaitForIdle(const MeshToolSession& session, const PanelSelfCheckContext& context) noexcept {
    const double frequency = static_cast<double>(platform::MonotonicTickFrequency());
    const uint64 start = platform::MonotonicTicks();
    while (session.IsActive() && session.NeedsTick()) {
        const double elapsed = static_cast<double>(platform::MonotonicTicks() - start) / frequency;
        if (elapsed > ResultSeconds || !context.drawFrames.Execute()) {
            return false;
        }
    }

    return session.IsActive();
}

// 두 메시의 정점이 모두 같은 자리인가다.
bool HasSamePositions(const DynamicMesh& left, const DynamicMesh& right) noexcept {
    if (left.VertexIdLimit() != right.VertexIdLimit()) {
        return false;
    }

    for (uint32 vertex = 0; vertex < left.VertexIdLimit(); ++vertex) {
        if (left.IsVertex(vertex) != right.IsVertex(vertex) ||
            (left.IsVertex(vertex) && !(left.Position(vertex) == right.Position(vertex)))) {
            return false;
        }
    }

    return true;
}

// 기록이 count개가 될 때까지 되돌린다.
bool UndoTo(TransactionHistory& history, usize count) noexcept {
    while (history.UndoCount() > count && history.Undo().IsOk()) {
    }

    return history.UndoCount() == count;
}

// 도구를 켜고, 수락하고, 에셋에 적용한다. 되돌리기는 부른 쪽이 한다.
void CheckTool(SkeletalMeshModeling& modeling, const DynamicMesh& original,
               const PanelSelfCheckContext& context, bool& passed) noexcept {
    SkeletalMeshEditing& editing = modeling.Editing();
    TransactionHistory& history = modeling.Host().Document().History();
    const usize records = history.UndoCount();
    modeling.StartTool(CheckedTool);
    if (!Expect(WaitForResult(editing.Session(), context) && DrawSettled(context),
                "the tool shows its result", passed)) {
        return;
    }

    Expect(modeling.Overlay()->IsShown(), "the viewport shows the accept buttons", passed);
    Expect(!HasSamePositions(editing.ShownMesh(), original), "the tool moves the vertices", passed);
    Expect(modeling.Preview().IsShown(), "the viewport draws the result of the tool", passed);
    Expect(context.capture.Execute(ToolCaptureName), "the capture of the tool is written", passed);

    modeling.AcceptTool(false);
    if (!Expect(!editing.Session().IsActive() && DrawSettled(context) &&
                    editing.UnappliedCount() == 1 && history.UndoCount() == records + 1,
                "accepting leaves one unapplied change and one undo step", passed)) {
        return;
    }

    Expect(!modeling.Overlay()->IsShown() && modeling.CanApply(),
           "the accepted change can be applied", passed);
    Expect(context.capture.Execute(AcceptedCaptureName),
           "the capture of the accepted change is written", passed);

    modeling.ApplyChanges();
    Expect(editing.UnappliedCount() == 0 && history.UndoCount() == records + 2 &&
               DrawSettled(context),
           "applying the change is one undo step", passed);
}

// 본의 가중치를 색으로 보이는 도구를 켰다 취소한다.
void CheckBindSkin(SkeletalMeshModeling& modeling, const PanelSelfCheckContext& context,
                   bool& passed) noexcept {
    SkeletalMeshEditing& editing = modeling.Editing();
    SkeletonSelection& selection = modeling.Host().BoneSelection();
    SystemAllocator allocator;
    Array<SkeletonItemRef> picked(allocator);
    const Span<const SkeletonItem> bones = modeling.Host().Skeleton().Items();
    if (!Expect(!bones.IsEmpty() && picked.TryAppend(selection.Items()).IsOk(),
                "the mesh has bones", passed)) {
        return;
    }

    modeling.SelectGroup(SkinGroup);
    Expect(selection.SelectOne(bones[bones.Size() / 2].ref).IsOk(), "a bone is picked", passed);
    modeling.StartTool(SkinTool);
    // 이 도구는 확인하기 전에는 수락할 수 없다. 계산이 끝나면 Tick이 필요 없다.
    if (Expect(WaitForIdle(editing.Session(), context) && DrawSettled(context),
               "the skin tool finishes its weights", passed)) {
        Expect(modeling.Preview().IsShown() && !editing.VertexColors().IsEmpty() &&
                   !editing.Session().CanAccept(),
               "the viewport shows the weights of the bone", passed);
        Expect(context.capture.Execute(SkinCaptureName),
               "the capture of the skin weights is written", passed);
    }

    if (editing.Session().IsActive()) {
        modeling.CancelTool();
    }

    selection.Select(Move(picked));
    Expect(DrawSettled(context) && editing.VertexColors().IsEmpty() &&
               !editing.Session().IsActive(),
           "cancelling the skin tool removes its colors", passed);
}

// 카메라에 가장 가까운 정점이다. 가리는 것이 없으므로 그 자리를 누르면 맞는다.
Optional<Vec3d> NearestShownVertex(const SkeletalMeshEditing& editing,
                                   const EditorViewportProjection& projection) noexcept {
    SystemAllocator allocator;
    Array<Vec3d> positions(allocator);
    Array<uint32> moved(allocator);
    Optional<Vec3d> nearest;
    if (!editing.ReadShownPositions(0, positions, moved)) {
        return nearest;
    }

    double least = 0.0;
    for (const uint32 vertex : moved) {
        const Vec3d& place = positions[vertex];
        const double distance = (place - projection.ViewLocation()).LengthSquared();
        if (projection.WorldToPixel(place) && (!nearest || distance < least)) {
            nearest = place;
            least = distance;
        }
    }

    return nearest;
}

// 정점을 골라 둘레로 넓히고 면으로 바꾸며, 고른 것과 패널을 찍는다(Docs/Design/MeshModeling
// 7.11절).
void CheckSelectedWeights(SkeletalMeshModeling& modeling, const EditorViewportPointer& pointer,
                          const PanelSelfCheckContext& context, bool& passed) noexcept {
    MeshToolSession& session = modeling.Editing().Session();
    const SkinWeightPanelLink& panel = modeling.Toolbox()->SkinWeights()->PanelLink();
    panel.SetEnum("editingMode", TypeIdOf<EditSkinWeightsEditingMode>(),
                  static_cast<uint64>(EditSkinWeightsEditingMode::Mesh));
    EditSkinWeightsActions* const actions = panel.Actions();
    if (!Expect(actions != nullptr, "the tool takes the commands of the panel", passed)) {
        return;
    }

    actions->SetElement(EditSkinWeightsElement::Vertices, false);
    Expect(session.OnPress(pointer), "the press selects a vertex", passed);
    session.OnRelease(pointer);
    Expect(actions->HasSelection() && !session.CanAccept(), "a vertex is selected", passed);
    actions->Run(EditSkinWeightsCommand::GrowSelection);
    actions->Run(EditSkinWeightsCommand::GrowSelection);
    // 접힌 묶음을 펴야 행이 보인다.
    Expect(DrawSettled(context) && modeling.Toolbox()->Settings()->Grid()->ExpandAll().IsOk() &&
               DrawSettled(context),
           "the rows of the selection are shown", passed);
    Expect(context.capture.Execute(VerticesCaptureName),
           "the capture of the selected vertices is written", passed);
    actions->SetElement(EditSkinWeightsElement::Faces, true);
    Expect(actions->HasSelection() && DrawSettled(context),
           "the vertices become the faces between them", passed);
    Expect(context.capture.Execute(FacesCaptureName),
           "the capture of the selected faces is written", passed);
}

// 고른 본의 가중치를 한 번 칠하고 되돌린 뒤 취소한다.
void CheckEditSkinWeights(SkeletalMeshModeling& modeling, const PanelSelfCheckContext& context,
                          bool& passed) noexcept {
    SkeletalMeshEditing& editing = modeling.Editing();
    SkeletonSelection& selection = modeling.Host().BoneSelection();
    TransactionHistory& history = modeling.Host().Document().History();
    SystemAllocator allocator;
    Array<SkeletonItemRef> picked(allocator);
    const Span<const SkeletonItem> bones = modeling.Host().Skeleton().Items();
    if (bones.IsEmpty() || !picked.TryAppend(selection.Items())) {
        return;
    }

    const usize records = history.UndoCount();
    modeling.SelectGroup(SkinGroup);
    Expect(selection.SelectOne(bones[bones.Size() / 2].ref).IsOk(), "a bone is picked", passed);
    modeling.StartTool(PaintTool);
    const EditorViewportView& view = modeling.Host().Viewport().View();
    if (Expect(editing.Session().IsActive() && DrawSettled(context) &&
                   !editing.VertexColors().IsEmpty() && !editing.Session().CanAccept(),
               "the brush shows the weights of the bone", passed)) {
        const auto projection =
            EditorViewportProjection::Make(view.Navigation().Camera(), view.PixelSize());
        const Optional<Vec3d> place =
            projection ? NearestShownVertex(editing, *projection) : Optional<Vec3d>();
        const Optional<Vec2d> pixel = place ? projection->WorldToPixel(*place) : Optional<Vec2d>();
        if (Expect(pixel.HasValue(), "a vertex of the mesh is in the view", passed)) {
            const usize before = history.UndoCount();
            EditorViewportPointer pointer;
            pointer.pixel = *pixel;
            Expect(editing.Session().OnPress(pointer), "the brush takes the press", passed);
            editing.Session().OnRelease(pointer);
            Expect(DrawSettled(context) && editing.Session().CanAccept() &&
                       history.UndoCount() == before + 1,
                   "a stroke is one undo step", passed);
            Expect(context.capture.Execute(PaintCaptureName),
                   "the capture of the painted weights is written", passed);
            Expect(history.Undo().IsOk() && DrawSettled(context) && !editing.Session().CanAccept(),
                   "undo returns the weights", passed);
            CheckSelectedWeights(modeling, pointer, context, passed);
        }
    }

    if (editing.Session().IsActive()) {
        modeling.CancelTool();
    }

    selection.Select(Move(picked));
    Expect(UndoTo(history, records) && DrawSettled(context) && editing.VertexColors().IsEmpty() &&
               !editing.Session().IsActive(),
           "cancelling the brush leaves the mesh", passed);
}

} // namespace skeletal_mesh_modeling_self_check_file

using namespace skeletal_mesh_modeling_self_check_file;

bool CheckSkeletalMeshModeling(SkeletalMeshModeling& modeling,
                               const PanelSelfCheckContext& context) noexcept {
    if (!context.drawFrames.IsBound() || !context.capture.IsBound()) {
        return true;
    }

    bool passed = true;
    SkeletalMeshEditing& editing = modeling.Editing();
    SystemAllocator allocator;
    String group(allocator);
    if (!Expect(group.TryAssign(modeling.Group()).IsOk(), "the selected group is kept", passed)) {
        return false;
    }

    const bool wasOn = editing.IsEnabled();
    const bool applies = editing.Session().AppliesOnAccept();
    modeling.SetToolsOn(true);
    modeling.SelectGroup(CheckedGroup);
    DynamicMesh original(allocator);
    if (Expect(DrawSettled(context) && editing.IsReady() && !editing.Session().IsActive() &&
                   original.CopyFrom(editing.Mesh()).IsOk(),
               "the editing tools have a copy of the mesh", passed)) {
        Expect(modeling.CanStartTool(CheckedTool) && modeling.Toolbox()->Tools() != nullptr &&
                   modeling.Toolbox()->Tools()->ChildCount() != 0,
               "the toolbox shows the tools of the group", passed);
        Expect(context.capture.Execute(ToolboxCaptureName), "the capture of the toolbox is written",
               passed);

        TransactionHistory& history = modeling.Host().Document().History();
        const usize records = history.UndoCount();
        CheckTool(modeling, original, context, passed);
        // 도중에 실패했어도 도구와 메시를 되돌린다.
        if (editing.Session().IsActive()) {
            modeling.CancelTool();
        }

        Expect(UndoTo(history, records) && DrawSettled(context) && !editing.Session().IsActive() &&
                   editing.UnappliedCount() == 0 && HasSamePositions(editing.Mesh(), original),
               "undo returns the mesh", passed);
        Expect(context.capture.Execute(UndoneCaptureName),
               "the capture of the undone change is written", passed);
        CheckBindSkin(modeling, context, passed);
        CheckEditSkinWeights(modeling, context, passed);
    }

    editing.Session().SetAppliesOnAccept(applies);
    modeling.SelectGroup(group.View());
    modeling.SetToolsOn(wasOn);
    Expect(context.drawFrames.Execute() && editing.IsEnabled() == wasOn,
           "the editing tools return to their state", passed);
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

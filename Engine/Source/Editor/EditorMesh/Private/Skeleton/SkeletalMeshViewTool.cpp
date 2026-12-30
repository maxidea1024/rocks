#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletalMeshViewTool.h"

#include "../EditorMeshLog.h"
#include "../Preview/MeshPreviewState.h"
#include "SkeletonState.h"
#include "SkeletonViewOptions.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/Shapes.h>
#include <Core/Move.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportGizmoGuideView.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>
#include <Object/ObjectRegistry.h>
#include <SkeletonView/SkeletonDraw.h>
#include <SkeletonView/SkeletonSelection.h>
#include <SkeletonView/SkeletonViewHit.h>
#include <SkeletonView/SkeletonViewLayer.h>
#include <SkeletonView/SkeletonViewPick.h>
#include <SkeletonView/SkeletonViewSettings.h>
#include <UiCore/KeyEvent.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace skeletal_mesh_view_tool_file {

namespace {

Optional<EditorViewportProjection> ProjectionOf(const EditorPreviewViewport& viewport) noexcept {
    const EditorViewportView& view = viewport.View();
    return EditorViewportProjection::Make(view.Navigation().Camera(), view.PixelSize());
}

} // namespace

} // namespace skeletal_mesh_view_tool_file

using namespace skeletal_mesh_view_tool_file;

SkeletalMeshViewTool::SkeletalMeshViewTool(Allocator& allocator) noexcept
    : allocator_(allocator), pose_(allocator), painter_(allocator) {
}

SkeletalMeshViewTool::~SkeletalMeshViewTool() noexcept {
    Release();
}

Result<void> SkeletalMeshViewTool::Start(StartArgs&& args) noexcept {
    if (args_.viewport != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.document == nullptr || args.commands == nullptr || args.mesh.IsNull() ||
        args.viewport == nullptr || !args.shaper || !args.state || !args.editing || !args.options ||
        !args.source || args.preview == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto overlay = SharedPtr<SkeletalMeshOverlay>::TryMake(allocator_, allocator_, args.shaper);
    if (!overlay) {
        return Result<void>::Failure(overlay.Error());
    }

    if (auto made = overlay.Value()->Initialize(); !made) {
        return made;
    }

    auto guide =
        SharedPtr<EditorViewportGizmoGuideView>::TryMake(allocator_, allocator_, args.shaper);
    if (!guide) {
        return Result<void>::Failure(guide.Error());
    }

    if (auto made = guide.Value()->Initialize(); !made) {
        return made;
    }

    // 여기서부터 실패하면 Release가 건 것을 푼다.
    args_ = Move(args);
    overlay_ = Move(overlay.Value());
    guide_ = Move(guide.Value());
    gizmo_.Start({.editing = args_.editing.Get(),
                  .state = args_.state.Get(),
                  .bones = args_.bones.Get(),
                  .pose = &pose_,
                  .viewport = args_.viewport,
                  .guide = guide_.Get()});
    names_ = args_.document->History().Registry().Names();
    Result<void> ready = boneSize_.Start(
        {.document = args_.document,
         .commands = args_.commands,
         .mesh = args_.mesh,
         .packages = args_.packages,
         .onChanged = Delegate<void()>::CreateRaw(this, &SkeletalMeshViewTool::Redraw)});
    if (ready) {
        auto heard =
            args_.state->OnModelChanged().TryAddRaw(this, &SkeletalMeshViewTool::OnModelChanged);
        if (heard) {
            modelChanged_ = heard.Value();
        } else {
            ready = Result<void>::Failure(heard.Error());
        }
    }

    if (ready) {
        auto heard = args_.state->OnAssetsRead().TryAddRaw(&gizmo_, &SkeletonGizmo::OnAssetsRead);
        if (heard) {
            assetsRead_ = heard.Value();
        } else {
            ready = Result<void>::Failure(heard.Error());
        }
    }

    if (ready) {
        auto heard = args_.state->Selection().OnChanged().TryAddRaw(
            this, &SkeletalMeshViewTool::OnSelectionChanged);
        if (heard) {
            selectionChanged_ = heard.Value();
        } else {
            ready = Result<void>::Failure(heard.Error());
        }
    }

    if (ready) {
        auto heard = args_.state->OnPreviewChanged().TryAddRaw(this, &SkeletalMeshViewTool::Redraw);
        if (heard) {
            previewChanged_ = heard.Value();
        } else {
            ready = Result<void>::Failure(heard.Error());
        }
    }

    if (ready && args_.bones) {
        auto heard = args_.bones->OnChanged().TryAddRaw(this, &SkeletalMeshViewTool::Redraw);
        if (heard) {
            bonesChanged_ = heard.Value();
        } else {
            ready = Result<void>::Failure(heard.Error());
        }
    }

    if (ready) {
        ready = MountOverlay();
    }

    if (!ready) {
        Release();
        return ready;
    }

    args_.viewport->SetTool(this);
    return Result<void>::Success();
}

void SkeletalMeshViewTool::Release() noexcept {
    if (args_.viewport == nullptr) {
        return;
    }

    // 끄는 중이면 지금 값으로 끝난다.
    gizmo_.Release();
    args_.viewport->SetTool(nullptr);
    (void)args_.viewport->SetOverlay({});
    if (args_.bones) {
        (void)args_.bones->OnChanged().Remove(bonesChanged_);
    }

    (void)args_.state->OnPreviewChanged().Remove(previewChanged_);
    (void)args_.state->Selection().OnChanged().Remove(selectionChanged_);
    (void)args_.state->OnAssetsRead().Remove(assetsRead_);
    (void)args_.state->OnModelChanged().Remove(modelChanged_);
    bonesChanged_ = {};
    previewChanged_ = {};
    selectionChanged_ = {};
    assetsRead_ = {};
    modelChanged_ = {};
    gizmoHoldsLeft_ = false;
    boneSize_.Release();
    overlay_->ClearAll();
    overlay_->HideClothValue();
    pose_.Clear();
    painter_.Clear();
    picker_.Forget();
    readFailed_ = false;
    names_ = nullptr;
    args_ = {};
}

Result<void> SkeletalMeshViewTool::MountOverlay() noexcept {
    auto layers = SharedPtr<ui::Overlay>::TryMake(allocator_, allocator_);
    if (!layers) {
        return Result<void>::Failure(layers.Error());
    }

    layers.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    Result<void> added = layers.Value()->TryAddSlot(SharedPtr<ui::Element>(overlay_), 0);
    if (added) {
        added = layers.Value()->TryAddSlot(SharedPtr<ui::Element>(guide_), 1);
    }

    return added ? args_.viewport->SetOverlay(SharedPtr<ui::Element>(layers.Value())) : Move(added);
}

void SkeletalMeshViewTool::Redraw() noexcept {
    args_.viewport->View().RequestRedraw();
}

void SkeletalMeshViewTool::OnModelChanged() noexcept {
    // 그린 소켓의 번호가 다른 것을 가리킬 수 있다.
    picker_.Forget();
    gizmo_.OnTargetChanged();
    Redraw();
}

void SkeletalMeshViewTool::OnSelectionChanged() noexcept {
    gizmo_.OnTargetChanged();
    Redraw();
}

// ---- 보기 값 ----

void SkeletalMeshViewTool::SetSocketsShown(bool shown) noexcept {
    if (socketsShown_ != shown && args_.viewport != nullptr) {
        socketsShown_ = shown;
        Redraw();
    }
}

void SkeletalMeshViewTool::SetBoneNamesShown(bool shown) noexcept {
    if (boneNamesShown_ != shown && args_.viewport != nullptr) {
        boneNamesShown_ = shown;
        Redraw();
    }
}

SkeletonViewSettings SkeletalMeshViewTool::Options() const noexcept {
    return args_.options ? args_.options->Value() : SkeletonViewSettings{};
}

bool SkeletalMeshViewTool::CanEditOptions() const noexcept {
    return args_.options && args_.options->CanEdit();
}

void SkeletalMeshViewTool::SetBoneDrawMode(BoneDrawMode mode) noexcept {
    if (args_.options && args_.options->SetBoneDrawMode(mode)) {
        Redraw();
    }
}

void SkeletalMeshViewTool::SetLocalAxesMode(LocalAxesMode mode) noexcept {
    if (args_.options && args_.options->SetLocalAxesMode(mode)) {
        Redraw();
    }
}

void SkeletalMeshViewTool::ToggleMultiColorBones() noexcept {
    if (args_.options && args_.options->Toggle(SkeletonViewFlag::MultiColorBones)) {
        Redraw();
    }
}

// ---- 그리기 ----

void SkeletalMeshViewTool::ReadPose() noexcept {
    const auto read = args_.source->Read(pose_);
    if (!read && !readFailed_) {
        Log::Warning(LogEditorMesh, "The bones of the previewed mesh could not be read ({Error})",
                     ErrorCodeName(read.Error()));
    }

    readFailed_ = !read.IsOk();
}

void SkeletalMeshViewTool::ClearView() noexcept {
    overlay_->ClearAll();
    gizmo_.Hide();
}

Result<void> SkeletalMeshViewTool::DrawElements(const render::ViewDesc& view,
                                                SceneViewElements& out) noexcept {
    if (args_.viewport == nullptr) {
        return Result<void>::Success();
    }

    if (IsPainting()) {
        ClearView();
        auto drawn = args_.paint->DrawElements(view, out);
        overlay_->ShowClothValue(args_.paint->HoverValue());
        return drawn;
    }

    overlay_->HideClothValue();
    ReadPose();
    const Optional<EditorViewportProjection> projection = ProjectionOf(*args_.viewport);
    if (!pose_.Key().HasValue() || !projection.HasValue()) {
        ClearView();
        return Result<void>::Success();
    }

    const SkeletonViewSettings options = Options();
    const SkeletonViewFrame frame = FrameOf(options);
    const auto skipped = painter_.Draw(frame, out);
    Result<void> drawn = skipped ? Result<void>::Success() : Result<void>::Failure(skipped.Error());
    if (drawn && (skipped.Value() & SkeletonViewLayerBit(SkeletonViewLayer::Sockets)) == 0) {
        drawn = DrawDuplicated(out);
    }

    if (drawn) {
        drawn = gizmo_.Append(projection.Value(), out);
    }

    if (!drawn) {
        ClearView();
        return drawn;
    }

    overlay_->SetSkipped(skipped.Value() | UpdateNames(frame, projection.Value()));
    return Result<void>::Success();
}

SkeletonViewFrame
SkeletalMeshViewTool::FrameOf(const SkeletonViewSettings& options) const noexcept {
    return {.pose = pose_,
            .model = args_.state->Model(),
            .selection = args_.state->Selection(),
            .options = options,
            .filter = args_.state->SocketFilter(),
            .boneSize = boneSize_.Value(),
            .areSocketsShown = socketsShown_,
            .areNamesShown = boneNamesShown_};
}

Result<void> SkeletalMeshViewTool::DrawDuplicated(SceneViewElements& out) noexcept {
    const SkeletonState& state = *args_.state;
    const Optional<SkeletonSocketPreview>& preview = state.Preview();
    if (!socketsShown_ || !preview.HasValue() || !preview.Value().duplicate) {
        return Result<void>::Success();
    }

    // 선의 수는 CountSkeletonSocketLines가 함께 셌다.
    return DrawSkeletonSocketAt(state.Model(), pose_, state.Model().Find(preview.Value().socket),
                                state.PreviewStart(), state.SocketFilter(), out);
}

uint32 SkeletalMeshViewTool::UpdateNames(const SkeletonViewFrame& frame,
                                         const EditorViewportProjection& projection) noexcept {
    if (names_ == nullptr) {
        return 0;
    }

    const auto skipped = painter_.CollectNames(frame, projection);
    if (!skipped) {
        Log::Warning(LogEditorMesh, "The names in the viewport could not be shown ({Error})",
                     ErrorCodeName(skipped.Error()));
    }

    overlay_->SetNames(painter_.Names(), *names_, args_.viewport->View().DpiScale());
    return skipped ? skipped.Value() : 0;
}

// ---- 고르기 ----

void SkeletalMeshViewTool::OnClick(const EditorViewportClick& click) noexcept {
    (void)click;
    picker_.Forget();
    if (!IsPainting()) {
        picker_.Remember(pose_);
    }
}

bool SkeletalMeshViewTool::OnPick(const EditorPreviewPick& pick) noexcept {
    if (args_.viewport == nullptr) {
        return true;
    }

    const SkeletonViewPick answer = picker_.Answer(pick, pose_, args_.state->Model());
    if (answer.hit == SkeletonViewHit::Item && !answer.toggles) {
        args_.preview->ClearHighlight();
    }

    if (auto picked = SkeletonViewPicker::Apply(answer, args_.state->Selection()); !picked) {
        WarnPick(picked.Error());
    }

    // 빈 곳은 섹션이 받는다. Ctrl로 빗나간 것은 고른 것을 그대로 둔다.
    return answer.hit != SkeletonViewHit::Nothing || answer.toggles;
}

void SkeletalMeshViewTool::OnMarquee(const EditorViewportMarquee& marquee) noexcept {
    if (IsPainting()) {
        args_.paint->OnMarquee(marquee);
        return;
    }

    const Optional<EditorViewportProjection> projection = ProjectionOf(*args_.viewport);
    if (!projection.HasValue()) {
        return;
    }

    const SkeletonViewSettings options = Options();
    auto picked =
        SkeletonViewPicker::JointsIn(allocator_, marquee, FrameOf(options), projection.Value());
    if (!picked) {
        WarnPick(picked.Error());
        return;
    }

    // 닿은 본이 없으면 그대로 둔다(UE FrustumSelect).
    if (!picked.Value().IsEmpty()) {
        args_.preview->ClearHighlight();
        args_.state->Selection().Select(Move(picked.Value()));
    }
}

void SkeletalMeshViewTool::WarnPick(ErrorCode error) const noexcept {
    Log::Warning(LogEditorMesh, "The bones could not be selected ({Error})", ErrorCodeName(error));
}

bool SkeletalMeshViewTool::Focus() noexcept {
    if (args_.viewport == nullptr || IsPainting()) {
        return false;
    }

    // 숨은 탭에서는 마지막에 그린 자세가 오래되었을 수 있다.
    ReadPose();
    const SkeletonViewSettings options = Options();
    const Optional<Box<double>> box = SelectedSkeletonBounds(FrameOf(options));
    if (!box.HasValue()) {
        return false;
    }

    if (auto framed =
            args_.viewport->View().FrameBox(box.Value().Center(), box.Value().HalfExtents());
        !framed) {
        Log::Warning(LogEditorMesh, "The preview could not frame the selected bones ({Error})",
                     ErrorCodeName(framed.Error()));
    }

    return true;
}

// ---- 칠하기 도구와 gizmo로 넘기는 입력 ----

bool SkeletalMeshViewTool::BlocksPicking() const noexcept {
    return IsPainting();
}

bool SkeletalMeshViewTool::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // 칠하지 않을 때도 준다. H의 뗌과 수정키를 기억하는 도구다.
    if (args_.paint != nullptr && args_.paint->OnKeyEvent(key)) {
        return true;
    }

    if (gizmo_.IsDragging() && key.input.type == input::InputEventType::KeyDown) {
        // Delete나 실행 취소가 끌기에 섞이지 않게 삼킨다.
        return true;
    }

    return !IsPainting() && args_.socketCommands && args_.socketCommands->ProcessKey(key);
}

EditorViewportGizmoModes* SkeletalMeshViewTool::GizmoModes() noexcept {
    return IsPainting() ? nullptr : &gizmo_;
}

bool SkeletalMeshViewTool::OnPress(const EditorViewportPointer& pointer) noexcept {
    gizmoHoldsLeft_ = !IsPainting() && gizmo_.OnPress(pointer);
    if (gizmoHoldsLeft_) {
        return true;
    }

    return args_.paint != nullptr && args_.paint->OnPress(pointer);
}

void SkeletalMeshViewTool::OnDrag(const EditorViewportPointer& pointer) noexcept {
    if (gizmoHoldsLeft_) {
        gizmo_.OnDrag(pointer);
        return;
    }

    args_.paint->OnDrag(pointer);
}

void SkeletalMeshViewTool::OnRelease(const EditorViewportPointer& pointer) noexcept {
    if (gizmoHoldsLeft_) {
        gizmoHoldsLeft_ = false;
        gizmo_.OnRelease(pointer);
        return;
    }

    args_.paint->OnRelease(pointer);
}

void SkeletalMeshViewTool::OnPressLost() noexcept {
    if (gizmoHoldsLeft_) {
        gizmoHoldsLeft_ = false;
        gizmo_.OnPressLost();
        return;
    }

    args_.paint->OnPressLost();
}

void SkeletalMeshViewTool::OnOtherButtonDown(EditorViewportButton button) noexcept {
    if (!gizmoHoldsLeft_) {
        args_.paint->OnOtherButtonDown(button);
    }
}

void SkeletalMeshViewTool::OnHover(const Optional<EditorViewportPointer>& pointer) noexcept {
    if (args_.paint != nullptr) {
        args_.paint->OnHover(pointer);
    }

    gizmo_.OnHover(IsPainting() ? Optional<EditorViewportPointer>() : pointer);
}

void SkeletalMeshViewTool::OnViewFocusLost() noexcept {
    if (args_.paint != nullptr) {
        args_.paint->OnViewFocusLost();
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

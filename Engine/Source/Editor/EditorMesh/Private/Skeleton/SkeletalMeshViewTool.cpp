#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletalMeshViewTool.h"

#include "../EditorMeshLog.h"
#include "../Preview/MeshPreviewState.h"
#include "../Viewport/PickedElement.h"
#include "SkeletonDraw.h"
#include "SkeletonSelection.h"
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
#include <UiCore/KeyEvent.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace skeletal_mesh_view_tool_file {

namespace {

// 고른 본과 소켓을 맞출 때의 여유다(cm — UE FocusViewportOnSelection의 반지름).
constexpr double FocusMargin = 30.0;

Optional<EditorViewportProjection> ProjectionOf(const EditorPreviewViewport& viewport) noexcept {
    const EditorViewportView& view = viewport.View();
    return EditorViewportProjection::Make(view.Navigation().Camera(), view.PixelSize());
}

constexpr uint32 LayerBit(SkeletalMeshLayer layer) noexcept {
    return 1u << static_cast<uint32>(layer);
}

} // namespace

} // namespace skeletal_mesh_view_tool_file

using namespace skeletal_mesh_view_tool_file;

SkeletalMeshViewTool::SkeletalMeshViewTool(Allocator& allocator) noexcept
    : allocator_(allocator), pose_(allocator), selected_(allocator), drawn_(allocator),
      labels_(allocator) {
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
    selected_.Clear();
    drawn_.Clear();
    labels_.Clear();
    click_ = {};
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
    click_ = {};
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

    uint32 skipped = 0;
    Result<void> drawn = DrawSkeleton(Options(), skipped, out);
    if (drawn) {
        drawn = gizmo_.Append(projection.Value(), out);
    }

    if (!drawn) {
        ClearView();
        return drawn;
    }

    UpdateNames(projection.Value(), skipped);
    overlay_->SetSkipped(skipped);
    return Result<void>::Success();
}

Result<void> SkeletalMeshViewTool::DrawSkeleton(const SkeletonViewSettings& options,
                                                uint32& skipped, SceneViewElements& out) noexcept {
    const SkeletonSelection& selection = args_.state->Selection();
    Result<void> drawn = MarkSelectedJoints(pose_, selection, selected_);
    if (drawn) {
        drawn = FindDrawnJoints(pose_, selected_.View(), options.boneDrawMode, drawn_);
    }

    if (!drawn) {
        return drawn;
    }

    usize lines = SkeletalMeshMaxLines;
    if (socketsShown_) {
        const usize needed = CountSkeletonSocketLines(args_.state->Model());
        if (needed <= lines) {
            lines -= needed;
            drawn = DrawSockets(options, out);
        } else {
            skipped |= LayerBit(SkeletalMeshLayer::Sockets);
        }
    }

    if (!drawn) {
        return drawn;
    }

    if (CountSkeletonJointLines(drawn_.View()) > lines) {
        skipped |= LayerBit(SkeletalMeshLayer::Bones);
        return Result<void>::Success();
    }

    return DrawSkeletonJoints(pose_, selected_.View(), drawn_.View(),
                              {.mode = options.boneDrawMode,
                               .multiColor = options.multiColorBones,
                               .size = boneSize_.Value()},
                              out);
}

Result<void> SkeletalMeshViewTool::DrawSockets(const SkeletonViewSettings& options,
                                               SceneViewElements& out) noexcept {
    const SkeletonState& state = *args_.state;
    Result<void> drawn = DrawSkeletonSockets(state.Model(), pose_, state.Selection(),
                                             state.SocketFilter(), options.localAxesMode, out);
    const Optional<SkeletonSocketPreview>& preview = state.Preview();
    if (!drawn || !preview.HasValue() || !preview.Value().duplicate) {
        return drawn;
    }

    // 복제본을 옮기는 동안 원래 소켓은 제자리에 있다.
    return DrawSkeletonSocketAt(state.Model(), pose_, state.Model().Find(preview.Value().socket),
                                state.PreviewStart(), state.SocketFilter(), out);
}

void SkeletalMeshViewTool::UpdateNames(const EditorViewportProjection& projection,
                                       uint32& skipped) noexcept {
    if (names_ == nullptr) {
        return;
    }

    if (auto collected = CollectNames(projection, skipped); !collected) {
        Log::Warning(LogEditorMesh, "The names in the viewport could not be shown ({Error})",
                     ErrorCodeName(collected.Error()));
        labels_.Clear();
    }

    overlay_->SetNames(labels_.View(), *names_, args_.viewport->View().DpiScale());
}

Result<void> SkeletalMeshViewTool::CollectNames(const EditorViewportProjection& projection,
                                                uint32& skipped) noexcept {
    labels_.Clear();
    const auto add = [this, &projection](Name name, const Optional<uint32>& number,
                                         const Vec3d& place) noexcept {
        const Optional<Vec2d> pixel = projection.WorldToPixel(place);
        return pixel.HasValue()
                   ? labels_.TryPushBack({.name = name, .number = number, .pixel = pixel.Value()})
                   : Result<void>::Success();
    };
    const Span<const SkeletonJoint> joints = pose_.Joints();
    bool numbered = boneNamesShown_;
    if (numbered) {
        usize count = 0;
        for (const bool drawn : drawn_) {
            count += drawn ? 1 : 0;
        }

        if (count > SkeletalMeshMaxBoneNames) {
            skipped |= LayerBit(SkeletalMeshLayer::BoneNames);
            numbered = false;
        }
    }

    for (uint32 joint = 0; numbered && joint < joints.Size(); ++joint) {
        if (drawn_[joint] && !joints[joint].ref.name.IsNone()) {
            if (auto added =
                    add(joints[joint].ref.name, joint, pose_.Transforms()[joint].translation);
                !added) {
                return added;
            }
        }
    }

    const usize numberedCount = labels_.Size();
    for (const SkeletonItemRef& ref : args_.state->Selection().Items()) {
        const Optional<Vec3d> place = PlaceOf(ref);
        const uint32 joint = pose_.Find(ref);
        // 위에서 번호와 함께 쓴 본이다.
        const bool written = numbered && joint != NoSkeletonJoint && drawn_[joint];
        if (!place.HasValue() || written) {
            continue;
        }

        if (labels_.Size() >= SkeletalMeshMaxBoneNames) {
            // 일부만 쓰면 무엇이 빠졌는지 알 수 없으므로 고른 이름을 모두 뺀다.
            skipped |= LayerBit(SkeletalMeshLayer::BoneNames);
            return labels_.TryRemoveAt(numberedCount, labels_.Size() - numberedCount);
        }

        if (auto added = add(ref.name, {}, place.Value()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Optional<Vec3d> SkeletalMeshViewTool::PlaceOf(const SkeletonItemRef& ref) const noexcept {
    if (!ref.IsSocket()) {
        const uint32 joint = pose_.Find(ref);
        return joint != NoSkeletonJoint && pose_.Joints()[joint].evaluated
                   ? Optional<Vec3d>(pose_.Transforms()[joint].translation)
                   : Optional<Vec3d>();
    }

    const SkeletonModel& model = args_.state->Model();
    const uint32 item = model.Find(ref);
    if (item == NoSkeletonItem) {
        return {};
    }

    const Optional<Transform> place =
        SkeletonSocketPose(model, pose_, item, args_.state->SocketFilter());
    return place.HasValue() ? Optional<Vec3d>(place.Value().translation) : Optional<Vec3d>();
}

// ---- 고르기 ----

void SkeletalMeshViewTool::OnClick(const EditorViewportClick& click) noexcept {
    (void)click;
    click_ = {};
    if (!IsPainting()) {
        click_ = PendingClick{.mesh = pose_.Key()};
    }
}

Optional<SkeletonItemRef> SkeletalMeshViewTool::ItemOf(uint32 element) const noexcept {
    if (element >= FirstSkeletonSocketElement) {
        const Span<const SkeletonItem> items = args_.state->Model().Items();
        const uint32 item = element - FirstSkeletonSocketElement;
        return item < items.Size() ? Optional<SkeletonItemRef>(items[item].ref)
                                   : Optional<SkeletonItemRef>();
    }

    const Span<const SkeletonJoint> joints = pose_.Joints();
    const uint32 joint = element - SkeletonJointElement(0);
    return joint < joints.Size() && !joints[joint].ref.name.IsNone()
               ? Optional<SkeletonItemRef>(joints[joint].ref)
               : Optional<SkeletonItemRef>();
}

bool SkeletalMeshViewTool::OnPick(const EditorPreviewPick& pick) noexcept {
    const Optional<PendingClick> click = click_;
    click_ = {};
    // 답이 오는 사이 그리는 메시나 스켈레톤이 바뀌었으면 번호가 다른 것을 가리킨다.
    if (args_.viewport == nullptr || !click.HasValue() || click.Value().mesh != pose_.Key()) {
        return true;
    }

    SkeletonSelection& selection = args_.state->Selection();
    const bool toggles =
        pick.click.button == EditorViewportButton::Left && pick.click.pointer.modifiers.control;
    const uint32 element = NearestPickedElement(pick.result, pick.point);
    if (element == 0) {
        // Ctrl은 더하고 빼기만 하므로 빗나가도 고른 것을 지우지 않는다.
        if (!toggles) {
            selection.Clear();
        }

        return toggles;
    }

    const Optional<SkeletonItemRef> item = ItemOf(element);
    if (!item.HasValue()) {
        return true;
    }

    if (!toggles) {
        args_.preview->ClearHighlight();
    }

    if (auto picked = toggles ? selection.Toggle(item.Value()) : selection.SelectOne(item.Value());
        !picked) {
        WarnPick(picked.Error());
    }

    return true;
}

void SkeletalMeshViewTool::OnMarquee(const EditorViewportMarquee& marquee) noexcept {
    if (IsPainting()) {
        args_.paint->OnMarquee(marquee);
        return;
    }

    const Optional<EditorViewportProjection> projection = ProjectionOf(*args_.viewport);
    if (!projection.HasValue() || !pose_.Key().HasValue() ||
        Options().boneDrawMode == BoneDrawMode::None) {
        return;
    }

    const Span<const SkeletonJoint> joints = pose_.Joints();
    Array<Optional<Vec2d>> pixels(allocator_);
    Array<bool> found(allocator_);
    SkeletonSelection& selection = args_.state->Selection();
    Array<SkeletonItemRef> next(allocator_);
    Result<void> picked = pixels.TryReserve(joints.Size());
    for (const Transform& joint : pose_.Transforms()) {
        if (picked) {
            picked = pixels.TryPushBack(projection.Value().WorldToPixel(joint.translation));
        }
    }

    if (picked) {
        picked = FindJointsInBox(pose_, pixels.View(), marquee.start, marquee.end, found);
    }

    for (usize joint = 0; joint < joints.Size(); ++joint) {
        if (picked && found[joint] && !joints[joint].ref.name.IsNone()) {
            picked = next.TryPushBack(joints[joint].ref);
        }
    }

    if (!picked) {
        WarnPick(picked.Error());
        return;
    }

    // 닿은 본이 없으면 그대로 둔다(UE FrustumSelect).
    if (!next.IsEmpty()) {
        args_.preview->ClearHighlight();
        selection.Select(Move(next));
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
    Optional<Box<double>> box;
    for (const SkeletonItemRef& ref : args_.state->Selection().Items()) {
        const Optional<Vec3d> place = PlaceOf(ref);
        if (place.HasValue()) {
            const Vec3d margin(FocusMargin, FocusMargin, FocusMargin);
            const Box<double> part{place.Value() - margin, place.Value() + margin};
            box = box.HasValue() ? box.Value().Union(part) : part;
        }
    }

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

bool SkeletalMeshViewTool::OnKey(const ui::KeyEvent& key) noexcept {
    // 칠하지 않을 때도 준다. H의 뗌과 수정키를 기억하는 도구다.
    if (args_.paint != nullptr && args_.paint->OnKey(key)) {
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

bool SkeletalMeshViewTool::OnLeftDown(const EditorViewportPointer& pointer) noexcept {
    gizmoHoldsLeft_ = !IsPainting() && gizmo_.OnLeftDown(pointer);
    if (gizmoHoldsLeft_) {
        return true;
    }

    return args_.paint != nullptr && args_.paint->OnLeftDown(pointer);
}

void SkeletalMeshViewTool::OnLeftDrag(const EditorViewportPointer& pointer) noexcept {
    if (gizmoHoldsLeft_) {
        gizmo_.OnLeftDrag(pointer);
        return;
    }

    args_.paint->OnLeftDrag(pointer);
}

void SkeletalMeshViewTool::OnLeftUp(const EditorViewportPointer& pointer) noexcept {
    if (gizmoHoldsLeft_) {
        gizmoHoldsLeft_ = false;
        gizmo_.OnLeftUp(pointer);
        return;
    }

    args_.paint->OnLeftUp(pointer);
}

void SkeletalMeshViewTool::OnLeftLost() noexcept {
    if (gizmoHoldsLeft_) {
        gizmoHoldsLeft_ = false;
        gizmo_.OnLeftLost();
        return;
    }

    args_.paint->OnLeftLost();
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

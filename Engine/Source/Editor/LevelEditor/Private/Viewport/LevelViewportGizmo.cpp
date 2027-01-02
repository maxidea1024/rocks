#include "LevelViewportGizmo.h"

#include "../LevelEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorWorldSource.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorViewportGizmoGuide.h>
#include <EditorViewport/EditorViewportGizmoGuideView.h>
#include <EditorViewport/EditorViewportGizmoTarget.h>
#include <EditorViewport/EditorViewportSnapping.h>
#include <EditorViewport/EditorViewportView.h>
#include <EditorViewport/Modes/EditorMode.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

// Transaction 제목이다(UE "Move Actors"·"Rotate Actors"·"Scale Actors" — 42.8절 5).
constexpr StringView MoveActorsTitle = "Move Actors";
constexpr StringView RotateActorsTitle = "Rotate Actors";
constexpr StringView ScaleActorsTitle = "Scale Actors";
// 복제 끌기의 제목이다(UE "Duplicate and Transform").
constexpr StringView DuplicateActorsDragTitle = "Duplicate and Transform";
// 크기 성분의 최소 절댓값이다(42.8절 4 — UE는 MinimumScale 속성만 있고 자르지 않는다. Rocks는 0
// 크기가 자식 틀 역행렬을 깨므로 자른다. 0을 지나 음수로 가는 거울은 UE처럼 둔다).
constexpr double GizmoMinimumScale = 0.0001;
// 시작 크기가 0이라고 보는 절댓값이다(UE FMath::IsNearlyZero 기본 UE_SMALL_NUMBER).
constexpr double GizmoZeroScale = 1.0e-8;
// Actor 스냅 거리 비 1의 화면 거리(물리 픽셀)다(UE GetActorSnapDistance).
constexpr double ActorSnapPixels = 100.0;
// 축 수다(x·y·z).
constexpr usize AxisCount = 3;
// quaternion 성분 수다(x·y·z·w).
constexpr usize QuaternionCount = 4;

constexpr StringView TranslationPaths[AxisCount] = {
    "relativeTransform.translation.x",
    "relativeTransform.translation.y",
    "relativeTransform.translation.z",
};
constexpr StringView RotationPaths[QuaternionCount] = {
    "relativeTransform.rotation.x",
    "relativeTransform.rotation.y",
    "relativeTransform.rotation.z",
    "relativeTransform.rotation.w",
};
constexpr StringView ScalePaths[AxisCount] = {
    "relativeTransform.scale.x",
    "relativeTransform.scale.y",
    "relativeTransform.scale.z",
};

StringView TitleOf(EditorViewportGizmoMode mode) noexcept {
    switch (mode) {
    case EditorViewportGizmoMode::Rotate:
        return RotateActorsTitle;
    case EditorViewportGizmoMode::Scale:
        return ScaleActorsTitle;
    case EditorViewportGizmoMode::Translate:
    // 잡은 부위의 모드라 Select는 오지 않는다(Select에는 부위가 없다).
    case EditorViewportGizmoMode::Select:
        break;
    }

    return MoveActorsTitle;
}

double& AxisOf(Vec3d& value, usize axis) noexcept {
    return axis == 0 ? value.x : (axis == 1 ? value.y : value.z);
}

double AxisOf(const Vec3d& value, usize axis) noexcept {
    return axis == 0 ? value.x : (axis == 1 ? value.y : value.z);
}

// 크기 성분을 최소 절댓값으로 자른다(부호는 값의 것 — 정확히 0이면 시작 값의 것, 그것도 0이면 양).
double ClampScale(double value, double start) noexcept {
    if (math::Abs(value) >= GizmoMinimumScale) {
        return value;
    }

    return value < 0.0 || (value == 0.0 && start < 0.0) ? -GizmoMinimumScale : GizmoMinimumScale;
}

// 변화가 항등인지다(움직이지 않은 끌기는 기록 없이 취소한다).
bool IsIdentityDelta(const EditorViewportGizmoDelta& delta) noexcept {
    return delta.translation == Vec3d::Zero() && delta.rotation.x == 0.0 &&
           delta.rotation.y == 0.0 && delta.rotation.z == 0.0 &&
           delta.scale == Vec3d(1.0, 1.0, 1.0);
}

// component를 끌 수 있는지다. 게임 World에서는 Movable인 것만, 편집 World에서는 모두 끌 수 있다.
bool CanMoveComponent(World& world, ObjectHandle component) noexcept {
    if (world.IsPendingDestroy(component)) {
        return false;
    }

    const bool anyMobility = world.Kind() != WorldKind::Game && world.Kind() != WorldKind::Tryout;
    const auto movable =
        world.With<SceneComponent>(component, [anyMobility](SceneComponent& scene) noexcept {
            return anyMobility || scene.Mobility() == ComponentMobility::Movable;
        });
    return movable && movable.Value();
}

} // namespace

LevelViewportGizmo::LevelViewportGizmo(Allocator& allocator, EditorWorldSource& source,
                                       EditorViewportView& viewport) noexcept
    : allocator_(allocator), worldSource_(source), viewport_(viewport), sceneSnap_(allocator),
      vertexSnap_(allocator), targets_(allocator), selected_(allocator), roots_(allocator) {
}

LevelViewportGizmo::~LevelViewportGizmo() noexcept {
    Disconnect();
}

Result<void> LevelViewportGizmo::Connect() noexcept {
    Disconnect();
    Release();
    WorldDocument* document = worldSource_.Document();
    if (document == nullptr) {
        return Result<void>::Success();
    }

    if (auto added = document->Selection().AddListener(*this); !added) {
        return added;
    }

    listened_ = document;
    viewport_.RequestRedraw();
    return Result<void>::Success();
}

void LevelViewportGizmo::Disconnect() noexcept {
    FinishDrag();
    if (listened_ != nullptr) {
        listened_->Selection().RemoveListener(*this);
        listened_ = nullptr;
    }

    hovered_ = EditorViewportGizmoPart::None;
    UpdateGuide();
}

void LevelViewportGizmo::Release() noexcept {
    if (listened_ != nullptr) {
        listened_->Selection().RemoveListener(*this);
        listened_ = nullptr;
    }

    dragTarget_ = nullptr;
    drag_.End();
    vertexSnap_.Clear();
    snappedTranslation_ = Vec3d();
    targets_.Clear();
    rootsRead_ = false;
    transaction_ = 0;
    duplicatePending_ = false;
    written_ = false;
    failed_ = false;
    hovered_ = EditorViewportGizmoPart::None;
    UpdateGuide();
}

void LevelViewportGizmo::SetMode(EditorViewportGizmoMode mode) noexcept {
    if (drag_.IsActive() || mode == mode_) {
        return;
    }

    mode_ = mode;
    hovered_ = EditorViewportGizmoPart::None;
    UpdateGuide();
    viewport_.RequestRedraw();
}

void LevelViewportGizmo::SkipModes(bool skips) noexcept {
    if (skips == skipsModes_) {
        return;
    }

    if (skips) {
        const bool isTaken = returnMode_.HasValue() && mode_ == takenMode_;
        if (isTaken) {
            ReturnMode();
            retakeMode_ = takenMode_;
        }

        skipsModes_ = true;
    } else {
        skipsModes_ = false;
        if (const Optional<EditorViewportGizmoMode> mode = retakeMode_) {
            retakeMode_.Reset();
            TakeMode(*mode);
        }
    }

    hovered_ = EditorViewportGizmoPart::None;
    UpdateGuide();
    viewport_.RequestRedraw();
}

void LevelViewportGizmo::TakeMode(EditorViewportGizmoMode mode) noexcept {
    if (skipsModes_) {
        retakeMode_ = mode;
        return;
    }

    if (drag_.IsActive()) {
        return;
    }

    // 바꾼 채로 또 바꾸면 기억할 것은 처음 것이다. 사용자가 그사이 바꿨으면 그것이 새 처음이다.
    if (!returnMode_ || mode_ != takenMode_) {
        returnMode_ = mode_;
    }

    takenMode_ = mode;
    SetMode(mode);
}

void LevelViewportGizmo::ReturnMode() noexcept {
    if (skipsModes_) {
        ForgetTakenMode();
        return;
    }

    if (drag_.IsActive() || !returnMode_) {
        return;
    }

    const EditorViewportGizmoMode mode = *returnMode_;
    returnMode_.Reset();
    SetMode(mode);
}

void LevelViewportGizmo::CycleMode() noexcept {
    switch (mode_) {
    case EditorViewportGizmoMode::Translate:
        SetMode(EditorViewportGizmoMode::Rotate);
        return;
    case EditorViewportGizmoMode::Rotate:
        SetMode(EditorViewportGizmoMode::Scale);
        return;
    case EditorViewportGizmoMode::Scale:
        SetMode(EditorViewportGizmoMode::Translate);
        return;
    case EditorViewportGizmoMode::Select:
        // gizmo가 없으면 순환하지 않는다(UE OnCycleWidgetMode — WM_None이면 그대로).
        return;
    }
}

void LevelViewportGizmo::SetSpace(EditorViewportGizmoSpace space) noexcept {
    if (drag_.IsActive() || space == space_) {
        return;
    }

    space_ = space;
    viewport_.RequestRedraw();
}

void LevelViewportGizmo::CycleSpace() noexcept {
    switch (space_) {
    case EditorViewportGizmoSpace::World:
        SetSpace(EditorViewportGizmoSpace::Local);
        return;
    case EditorViewportGizmoSpace::Local:
        SetSpace(EditorViewportGizmoSpace::Parent);
        return;
    case EditorViewportGizmoSpace::Parent:
        SetSpace(EditorViewportGizmoSpace::World);
        return;
    }
}

Result<void> LevelViewportGizmo::Append(SceneViewElements& out) noexcept {
    const Optional<EditorViewportProjection> projection = Projection();
    if (World* const world = worldSource_.GetWorld(); world != nullptr && projection) {
        if (auto points = vertexSnap_.Append(*world, *projection, out); !points) {
            return points;
        }
    }

    const Optional<EditorViewportGizmoFrame> frame = Frame();
    if (!projection || !frame) {
        UpdateGuide();
        return Result<void>::Success();
    }

    // 끄는 중에도 카메라는 바뀐다(휠) — 그릴 때마다 가이드를 맞춘다.
    const EditorViewportGizmoState state = DrawState(*frame);
    UpdateGuide(*projection, state);
    return AppendEditorViewportGizmo(*projection, state, out);
}

EditorViewportGizmoState
LevelViewportGizmo::DrawState(const EditorViewportGizmoFrame& frame) const noexcept {
    EditorViewportGizmoState state = MakeState(frame, viewport_.DpiScale());
    state.hovered = drag_.IsActive() ? EditorViewportGizmoPart::None : hovered_;
    state.active = drag_.Part();
    state.scaleDrag = drag_.Info().scalePixels;
    return state;
}

EditorMode* LevelViewportGizmo::ActiveMode() const noexcept {
    return modes_ != nullptr && !skipsModes_ ? modes_->Active() : nullptr;
}

EditorViewportGizmoTarget* LevelViewportGizmo::ModeTarget() const noexcept {
    EditorMode* mode = ActiveMode();
    return mode != nullptr ? mode->GizmoTarget() : nullptr;
}

bool LevelViewportGizmo::UsesSelection() const noexcept {
    const EditorMode* mode = ActiveMode();
    return mode == nullptr || mode->UsesTransformGizmo();
}

EditorViewportGizmoState LevelViewportGizmo::MakeState(const EditorViewportGizmoFrame& frame,
                                                       float dpiScale) const noexcept {
    EditorViewportGizmoState state;
    state.mode = mode_;
    state.frame = frame;
    state.dpiScale = dpiScale;
    state.axisScale = snapping_ != nullptr ? snapping_->GizmoScale() : 1.0f;
    const EditorViewportGizmoTarget* target = drag_.IsActive() ? dragTarget_ : ModeTarget();
    if (target == nullptr) {
        return state;
    }

    state.mode = target->ModeFor(mode_);
    constexpr uint32 PartEnd = static_cast<uint32>(EditorViewportGizmoPart::ScaleUniform) + 1;
    for (uint32 index = static_cast<uint32>(EditorViewportGizmoPart::None) + 1; index < PartEnd;
         ++index) {
        const auto part = static_cast<EditorViewportGizmoPart>(index);
        if (!target->AllowsPart(part)) {
            state.hiddenParts |= EditorViewportGizmoPartBit(part);
        }
    }

    return state;
}

void LevelViewportGizmo::UpdateGuide() noexcept {
    if (guide_ == nullptr) {
        return;
    }

    // 보일 것이 없으면 선택·World를 읽지 않는다(레벨이 닫히는 중에도 부른다).
    if (!drag_.IsActive() && hovered_ == EditorViewportGizmoPart::None) {
        guide_->SetGuide({}, viewport_.DpiScale());
        return;
    }

    const Optional<EditorViewportProjection> projection = Projection();
    const Optional<EditorViewportGizmoFrame> frame = Frame();
    if (!projection || !frame) {
        guide_->SetGuide({}, viewport_.DpiScale());
        return;
    }

    UpdateGuide(*projection, DrawState(*frame));
}

void LevelViewportGizmo::UpdateGuide(const EditorViewportProjection& projection,
                                     const EditorViewportGizmoState& state) noexcept {
    if (guide_ != nullptr) {
        guide_->SetGuide(MakeEditorViewportGizmoGuide(projection, state, drag_.Info()),
                         state.dpiScale);
    }
}

bool LevelViewportGizmo::OnPress(const EditorViewportPointer& pointer) noexcept {
    if (pointer.button != EditorViewportButton::Left || drag_.IsActive()) {
        return false;
    }

    // 선택의 Alt 누름은 복제 끌기다(61장 STD440). 받지 않으면 카메라 궤도이고, Ctrl+Alt는 사각형
    // 선택이다. 모드의 대상은 스스로 정한다.
    EditorViewportGizmoTarget* target = ModeTarget();
    const bool duplicates = target == nullptr && pointer.modifiers.alt;
    if (target == nullptr && listened_ == nullptr) {
        return false;
    }

    if (duplicates && pointer.modifiers.control) {
        return false;
    }

    const Optional<EditorViewportProjection> projection = Projection();
    const Optional<EditorViewportGizmoFrame> frame = Frame();
    if (!projection || !frame) {
        return false;
    }

    const EditorViewportGizmoState state = MakeState(*frame, pointer.dpiScale);
    const EditorViewportGizmoPart part =
        HitTestEditorViewportGizmo(*projection, state, pointer.pixel);
    if (part == EditorViewportGizmoPart::None) {
        return false;
    }

    if (target != nullptr) {
        return BeginTarget(*target, *projection, state, part, pointer);
    }

    const EditorViewportGizmoMode partMode = EditorViewportGizmoModeOf(part);
    if (duplicates) {
        DuplicateSources sources(allocator_);
        if (partMode != EditorViewportGizmoMode::Translate || !ReadDuplicateSources(sources)) {
            return false;
        }
    }

    if (!CollectTargets()) {
        return false;
    }

    CommandHeader header;
    header.document = listened_->Id();
    const CommandResult begun = worldSource_.Commands().BeginTransaction(
        header, duplicates ? DuplicateActorsDragTitle : TitleOf(partMode));
    if (!begun.IsSuccess()) {
        Log::Warning(LogLevelEditor, "The gizmo could not start an edit ({Status}, {Issue})",
                     CommandStatusName(begun.status), CommandIssueName(begun.issue));
        targets_.Clear();
        return false;
    }

    transaction_ = begun.transactionId;
    if (!drag_.Begin(*projection, state, part, pointer.pixel)) {
        // 틀이 이 view에서 잡을 수 없다(원점이 눈 뒤 등) — 기록 없이 닫는다.
        header.transactionId = transaction_;
        (void)worldSource_.Commands().CancelTransaction(header);
        transaction_ = 0;
        targets_.Clear();
        return false;
    }

    pivot_ = frame->origin;
    pressPixel_ = pointer.pixel;
    duplicatePending_ = duplicates;
    altHeld_ = pointer.modifiers.alt;
    written_ = false;
    failed_ = false;
    UpdateGuide();
    viewport_.RequestRedraw();
    return true;
}

bool LevelViewportGizmo::BeginTarget(EditorViewportGizmoTarget& target,
                                     const EditorViewportProjection& projection,
                                     const EditorViewportGizmoState& state,
                                     EditorViewportGizmoPart part,
                                     const EditorViewportPointer& pointer) noexcept {
    // 이 view에서 잡을 수 있는지 먼저 본다. 대상은 시작한 끌기만 안다.
    if (!drag_.Begin(projection, state, part, pointer.pixel)) {
        return false;
    }

    if (!target.Begin(part, pointer.modifiers)) {
        drag_.End();
        return false;
    }

    dragTarget_ = &target;
    pivot_ = state.frame.origin;
    written_ = false;
    failed_ = false;
    UpdateGuide();
    viewport_.RequestRedraw();
    return true;
}

void LevelViewportGizmo::StepDrag(const Vec2d& pixel) noexcept {
    // 쓰기가 한 번 실패하면 남은 걸음은 버리고 놓을 때 모두 되돌린다(일부만 쓴 값을 남기지 않는다).
    if (failed_) {
        return;
    }

    if (duplicatePending_) {
        // 문턱 안에서는 원래 것도 움직이지 않는다(61장 STD441).
        if ((pixel - pressPixel_).Length() <= EditorViewportDragThreshold) {
            return;
        }

        duplicatePending_ = false;
        if (!DuplicateForDrag()) {
            failed_ = true;
            return;
        }
    }

    World* const world = worldSource_.GetWorld();
    if (world != nullptr) {
        DropLostTargets(*world);
    }

    EditorViewportSnap snap = snapping_ != nullptr ? snapping_->Current() : EditorViewportSnap{};
    // 모드의 대상은 레벨의 것을 고른 것이 아니라 장면에 맞추지 않는다.
    const bool toVertices =
        world != nullptr && dragTarget_ == nullptr && snapping_ != nullptr &&
        snapping_->IsOn(EditorViewportSnapKind::Vertex) &&
        EditorViewportGizmoModeOf(drag_.Part()) == EditorViewportGizmoMode::Translate;
    if (toVertices) {
        // 정점은 격자에 있지 않다(UE IsSnapToGridEnabled).
        snap.location = 0.0;
    }

    // 축 사이의 비를 지키지 않으면 결과 크기를 축마다 맞춘다.
    const double scaleGrid = snap.preserveNonUniformScale ? 0.0 : snap.scale;
    EditorViewportGizmoDelta delta = drag_.Update(pixel, snap);
    const Optional<EditorViewportProjection> projection = Projection();
    Optional<SurfaceSearch> surface;
    if (!toVertices) {
        vertexSnap_.End();
    }

    if (toVertices && projection) {
        delta.translation = SnapToVertices(*world, delta.translation, *projection);
    } else if (world != nullptr && projection && dragTarget_ == nullptr && snapping_ != nullptr &&
               EditorViewportGizmoModeOf(drag_.Part()) == EditorViewportGizmoMode::Translate &&
               (!IsIdentityDelta(delta) || written_)) {
        // 누르기만 한 것은 옮기지 않는다.
        delta.translation = SnapToScene(*world, delta.translation, *projection, surface);
    }

    snappedTranslation_ = delta.translation;

    if (!ApplyDelta(delta, scaleGrid, surface ? &*surface : nullptr)) {
        failed_ = true;
    }

    ReportFading();
    UpdateGuide();
    viewport_.RequestRedraw();
}

void LevelViewportGizmo::OnDrag(const EditorViewportPointer& pointer) noexcept {
    if (!drag_.IsActive()) {
        return;
    }

    const bool pressedAlt = pointer.modifiers.alt && !altHeld_;
    altHeld_ = pointer.modifiers.alt;
    if (pressedAlt && !pointer.modifiers.control) {
        DropDuplicate();
    }

    StepDrag(pointer.pixel);
}

bool LevelViewportGizmo::OnAltPressed(bool control) noexcept {
    if (!drag_.IsActive() || dragTarget_ != nullptr) {
        return false;
    }

    // 다음 걸음이 같은 누름을 다시 세지 않는다.
    altHeld_ = true;
    if (!control) {
        DropDuplicate();
        viewport_.RequestRedraw();
    }

    return true;
}

void LevelViewportGizmo::OnRelease(const EditorViewportPointer& pointer) noexcept {
    if (!drag_.IsActive()) {
        return;
    }

    StepDrag(pointer.pixel);
    FinishDrag();
    UpdateHover(pointer);
}

bool LevelViewportGizmo::CancelTargetDrag() noexcept {
    if (dragTarget_ == nullptr) {
        return false;
    }

    failed_ = true;
    FinishDrag();
    return true;
}

void LevelViewportGizmo::OnPressLost() noexcept {
    // capture를 잃으면 뗌과 같다(지금 값으로 끝낸다 — 42.8절 5).
    FinishDrag();
    SetHovered(EditorViewportGizmoPart::None);
}

void LevelViewportGizmo::OnHover(const Optional<EditorViewportPointer>& pointer) noexcept {
    if (drag_.IsActive()) {
        return;
    }

    if (!pointer) {
        SetHovered(EditorViewportGizmoPart::None);
        return;
    }

    UpdateHover(*pointer);
}

void LevelViewportGizmo::OnSelectionChanged(const SelectionSet&, const SelectionEvent&) noexcept {
    // pivot은 다음 그리기 때 다시 읽는다(42.8절 5). hover는 다음 움직임이 다시 정한다.
    if (!drag_.IsActive()) {
        hovered_ = EditorViewportGizmoPart::None;
        UpdateGuide();
    }

    viewport_.RequestRedraw();
}

Optional<EditorViewportProjection> LevelViewportGizmo::Projection() const noexcept {
    return EditorViewportProjection::Make(viewport_.Navigation().Camera(), viewport_.PixelSize());
}

Span<const ObjectHandle> LevelViewportGizmo::Roots() noexcept {
    World* world = worldSource_.GetWorld();
    if (world == nullptr || listened_ == nullptr) {
        return {};
    }

    // 그릴 때마다 부르므로 선택과 문서가 그대로면 읽어 둔 것을 쓴다.
    const uint64 serial = listened_->Selection().Serial();
    const uint64 revision = listened_->Revision();
    if (rootsRead_ && rootsSerial_ == serial && rootsRevision_ == revision) {
        return roots_.View();
    }

    // 실패도 이 선택의 답이다(같은 Warning을 프레임마다 되풀이하지 않는다).
    rootsRead_ = true;
    rootsSerial_ = serial;
    rootsRevision_ = revision;
    roots_.Clear();
    Result<void> read = selected_.Read(*world, listened_->Selection().Elements());
    if (read) {
        read = selected_.ManipulationRoots(*world, roots_);
        usize kept = 0;
        for (const ObjectHandle root : roots_) {
            if (CanMoveComponent(*world, root)) {
                roots_[kept++] = root;
            }
        }

        // 줄이기는 실패하지 않는다.
        (void)roots_.TryResize(kept);
    }

    if (!read) {
        Log::Warning(LogLevelEditor, "The gizmo could not read the selection ({Error})",
                     ErrorCodeName(read.Error()));
    }

    return roots_.View();
}

Optional<EditorViewportGizmoFrame> LevelViewportGizmo::Frame() noexcept {
    // 크기 모드는 고른 좌표계와 상관없이 Local이다(고른 값은 남는다 — UE GetCoordSystem).
    EditorViewportGizmoTarget* target = drag_.IsActive() ? dragTarget_ : ModeTarget();
    const EditorViewportGizmoMode mode = target != nullptr ? target->ModeFor(mode_) : mode_;
    const EditorViewportGizmoSpace space =
        mode == EditorViewportGizmoMode::Scale ? EditorViewportGizmoSpace::Local : space_;
    if (target != nullptr) {
        return target->Frame(space);
    }

    World* world = worldSource_.GetWorld();
    if (world == nullptr || listened_ == nullptr || !UsesSelection()) {
        return {};
    }

    // 마지막으로 고른 끌 수 있는 것이다(UE GetLastSelectedEditorManipulableElement).
    const Span<const ObjectHandle> roots = Roots();
    for (usize index = roots.Size(); index > 0; --index) {
        const ObjectHandle root = roots[index - 1];
        // 문서를 거치지 않은 파괴는 revision을 올리지 않는다.
        if (world->IsPendingDestroy(root)) {
            continue;
        }

        auto frame = world->With<SceneComponent>(root, [space](SceneComponent& scene) noexcept {
            EditorViewportGizmoFrame value;
            value.origin = scene.WorldLocation();
            if (space != EditorViewportGizmoSpace::World) {
                Quatd rotation = scene.WorldQuaternion();
                if (space == EditorViewportGizmoSpace::Parent) {
                    // world = 부모 × 상대이므로 상대의 역을 뒤에 곱하면 부모 회전이다(UE
                    // GetParentSpaceCoordinateSystem). 부모가 없거나 절대 회전이면 단위(World
                    // 축)다.
                    rotation = rotation * scene.RelativeTransform().rotation.Conjugate();
                }

                value.axisX = rotation.GetAxisX();
                value.axisY = rotation.GetAxisY();
                value.axisZ = rotation.GetAxisZ();
            }

            return value;
        });
        if (frame) {
            return frame.Value();
        }
    }

    return {};
}

bool LevelViewportGizmo::CollectTargets() noexcept {
    targets_.Clear();
    World* world = worldSource_.GetWorld();
    if (world == nullptr || listened_ == nullptr) {
        return false;
    }

    for (const ObjectHandle root : Roots()) {
        if (world->IsPendingDestroy(root)) {
            continue;
        }

        auto read = world->With<SceneComponent>(root, [root](SceneComponent& scene) noexcept {
            LevelViewportGizmoTarget value;
            value.component = root;
            value.startRelative = scene.RelativeTransform();
            value.startWorldLocation = scene.WorldLocation();
            value.startWorldRotation = scene.WorldQuaternion();
            return value;
        });
        if (!read) {
            // 선택 목록과 World가 어긋났다(같은 프레임에 지워짐 등) — 그것은 빠진다.
            Log::Warning(LogLevelEditor,
                         "The gizmo skips a selected component that cannot be read ({Error})",
                         ErrorCodeName(read.Error()));
            continue;
        }

        // world 값을 상대 값으로 바꿀 수 없는 것(부모 틀 역행렬이 없음 — 크기 0 축 등)는 시작
        // 때 뺀다. 넣어 두면 첫 걸음에서 실패해 함께 고른 것까지 모두 멈춘다.
        const LevelViewportGizmoTarget& start = read.Value();
        auto convertible =
            world->With<SceneComponent>(root, [&start](SceneComponent& scene) noexcept {
                return scene.TryRelativeTransformForWorld(start.startWorldLocation,
                                                          start.startWorldRotation);
            });
        if (!convertible) {
            const auto error = convertible.Error();
            Log::Warning(LogLevelEditor,
                         "The gizmo skips a component it cannot convert to its parent frame "
                         "({Error})",
                         ErrorCodeName(error));
            continue;
        }

        if (auto added = targets_.TryPushBack(read.Value()); !added) {
            Log::Warning(LogLevelEditor, "The gizmo could not list its targets ({Error})",
                         ErrorCodeName(added.Error()));
            targets_.Clear();
            return false;
        }
    }

    return !targets_.IsEmpty();
}

void LevelViewportGizmo::DropLostTargets(World& world) noexcept {
    usize kept = 0;
    for (const LevelViewportGizmoTarget& target : targets_) {
        if (CanMoveComponent(world, target.component)) {
            targets_[kept++] = target;
        }
    }

    // 줄이기는 실패하지 않는다.
    (void)targets_.TryResize(kept);
}

bool LevelViewportGizmo::IgnoreTargets(World& world) noexcept {
    Array<ObjectHandle> moved(allocator_);
    Result<void> ignored = moved.TryReserve(targets_.Size());
    for (const LevelViewportGizmoTarget& target : targets_) {
        if (ignored) {
            ignored = moved.TryPushBack(target.component);
        }
    }

    if (ignored) {
        ignored = sceneSnap_.Ignore(world, moved.View());
    }

    if (!ignored) {
        // 자기 자신에 맞추지 않게 이 걸음은 맞추지 않는다.
        Log::Warning(LogLevelEditor, "The dragged objects could not be snapped ({Error})",
                     ErrorCodeName(ignored.Error()));
    }

    return ignored.IsOk();
}

Vec3d LevelViewportGizmo::SnapToVertices(World& world, const Vec3d& translation,
                                         const EditorViewportProjection& projection) noexcept {
    if (!IgnoreTargets(world)) {
        return translation;
    }

    const EditorViewportGizmoDragInfo drag = drag_.Info();
    LevelVertexDrag step;
    step.part = drag.part;
    step.pixel = drag.pixel;
    step.current = drag.origin + snappedTranslation_;
    step.desired = drag.origin + translation;
    for (const LevelViewportGizmoTarget& target : targets_) {
        const auto actor = world.With<Component>(
            target.component, [](const Component& value) noexcept { return value.GetOwner(); });
        if (actor) {
            step.moved.Include(LevelSnapBoxOf(world, actor.Value()));
        }
    }

    const Vec3d snapped = vertexSnap_.Snap(world, projection, step, sceneSnap_) - drag.origin;
    drag_.ShowTranslation(snapped);
    return snapped;
}

void LevelViewportGizmo::SetSnapPointsFading(Delegate<void()>&& fading) noexcept {
    snapPointsFading_ = Move(fading);
}

void LevelViewportGizmo::ReportFading() noexcept {
    if (vertexSnap_.IsFading() && snapPointsFading_.IsBound()) {
        snapPointsFading_.Execute();
    }
}

void LevelViewportGizmo::AdvanceSnapPoints(double seconds) noexcept {
    vertexSnap_.Advance(seconds);
    viewport_.RequestRedraw();
}

Vec3d LevelViewportGizmo::SnapToScene(World& world, const Vec3d& translation,
                                      const EditorViewportProjection& projection,
                                      Optional<SurfaceSearch>& surface) noexcept {
    const EditorViewportSettings& values = snapping_->Values();
    // 이동 격자가 켜져 있으면 Actor에는 맞추지 않는다(UE).
    const bool toActors = snapping_->IsOn(EditorViewportSnapKind::Actor) &&
                          !snapping_->IsOn(EditorViewportSnapKind::Location);
    const EditorViewportGizmoPart part = drag_.Part();
    const bool singleAxis = part == EditorViewportGizmoPart::TranslateX ||
                            part == EditorViewportGizmoPart::TranslateY ||
                            part == EditorViewportGizmoPart::TranslateZ;
    const bool toSurface = snapping_->IsOn(EditorViewportSnapKind::Surface) && !singleAxis;
    if (!toActors && !toSurface) {
        return translation;
    }

    if (!IgnoreTargets(world)) {
        return translation;
    }

    const EditorViewportGizmoDragInfo drag = drag_.Info();
    Vec3d snapped = translation;
    if (toActors) {
        const double distance = static_cast<double>(values.actorSnapScale) * ActorSnapPixels;
        if (const Optional<Vec3d> found =
                sceneSnap_.SnapToActor(world, projection, drag, translation, distance)) {
            snapped = *found;
            drag_.ShowTranslation(snapped);
        }
    }

    if (toSurface) {
        SurfaceSearch search;
        search.projection = &projection;
        search.options.offset = math::Max(static_cast<double>(values.surfaceOffset), 0.0);
        search.options.alignRotation = values.rotateToSurface;
        if (part == EditorViewportGizmoPart::TranslateXY) {
            search.planeNormal = drag.axes[2];
        } else if (part == EditorViewportGizmoPart::TranslateXZ) {
            search.planeNormal = drag.axes[1];
        } else if (part == EditorViewportGizmoPart::TranslateYZ) {
            search.planeNormal = drag.axes[0];
        }

        surface = search;
    }

    return snapped;
}

Optional<LevelSurfacePlace> LevelViewportGizmo::FindSurface(World& world,
                                                            const LevelViewportGizmoTarget& target,
                                                            const Vec3d& location,
                                                            const SurfaceSearch& search) noexcept {
    const EditorViewportProjection& projection = *search.projection;
    const Optional<Vec2d> pixel = projection.WorldToPixel(location);
    if (!pixel || pixel->x < 0.0 || pixel->y < 0.0 ||
        pixel->x >= static_cast<double>(projection.PixelSize().x) ||
        pixel->y >= static_cast<double>(projection.PixelSize().y)) {
        return {};
    }

    const Optional<LevelSurfaceHit> hit =
        search.planeNormal ? sceneSnap_.TraceAlong(world, projection, location, *search.planeNormal)
                           : sceneSnap_.TraceView(world, projection, *pixel);
    return hit ? Optional<LevelSurfacePlace>(PlaceOnSurface(
                     world, target.component, *hit, target.startWorldRotation, search.options))
               : Optional<LevelSurfacePlace>();
}

bool LevelViewportGizmo::ApplyDelta(const EditorViewportGizmoDelta& delta, double scaleGrid,
                                    const SurfaceSearch* surface) noexcept {
    if (dragTarget_ != nullptr) {
        // 아직 움직이지 않은 걸음은 주지 않는다. 한 번 움직였으면 제자리로 돌아온 걸음도 준다.
        const bool moved = !IsIdentityDelta(delta);
        if (!moved && !written_) {
            return true;
        }

        written_ = true;
        return dragTarget_->Apply(delta);
    }

    World* world = worldSource_.GetWorld();
    if (world == nullptr) {
        return false;
    }

    const EditorViewportGizmoMode mode = EditorViewportGizmoModeOf(drag_.Part());
    for (LevelViewportGizmoTarget& target : targets_) {
        Vec3d worldLocation = target.startWorldLocation;
        Quatd worldRotation = target.startWorldRotation;
        Vec3d relativeScale = target.startRelative.scale;
        // 면을 따라 돌렸는지다. 면을 벗어난 걸음은 마지막으로 맞춘 회전을 둔다(UE).
        bool turned = false;
        switch (mode) {
        case EditorViewportGizmoMode::Translate:
            worldLocation = target.startWorldLocation + delta.translation;
            if (surface != nullptr) {
                if (const Optional<LevelSurfacePlace> place =
                        FindSurface(*world, target, worldLocation, *surface)) {
                    worldLocation = place->location;
                    worldRotation = place->rotation;
                    turned = surface->options.alignRotation;
                }
            }

            break;
        case EditorViewportGizmoMode::Rotate:
            // pivot 둘레로 위치와 회전을 함께 돌린다(UE GizmoManipulationDeltaUpdate). 돌지 않은
            // 걸음은 시작 그대로다(되풀이 반올림이 위치 쓰기를 부르지 않는다).
            if (delta.rotation != Quatd::Identity()) {
                worldLocation =
                    pivot_ + delta.rotation.RotateVector(target.startWorldLocation - pivot_);
                worldRotation = delta.rotation * target.startWorldRotation;
            }

            break;
        case EditorViewportGizmoMode::Scale: {
            // 상대 크기에 곱하고(UE PercentageBased — 시작 크기 0인 축이 있으면 그 actor는 UE처럼
            // 더하는 Offset 방식), 위치도 pivot에서 actor 회전 틀로 본 차이에 같은 비를 곱한다(UE
            // AActor::EditorApplyScale).
            const Vec3d& startScale = target.startRelative.scale;
            const bool zeroed = math::Abs(startScale.x) <= GizmoZeroScale ||
                                math::Abs(startScale.y) <= GizmoZeroScale ||
                                math::Abs(startScale.z) <= GizmoZeroScale;
            Vec3d ratio(1.0, 1.0, 1.0);
            for (usize axis = 0; axis < AxisCount; ++axis) {
                const double start = AxisOf(startScale, axis);
                const double factor = AxisOf(delta.scale, axis);
                // Offset: 크기를 키우는 끌기는 음수 크기에서는 더 음수로 간다(UE
                // ScaleSignModifier).
                const double sign = start < -GizmoZeroScale ? -1.0 : 1.0;
                const double wanted = zeroed ? start + (factor - 1.0) * sign : start * factor;
                // 잡지 않은 축은 그대로 둔다.
                const double scaled =
                    ClampScale(factor != 1.0 ? SnapToGrid(wanted, scaleGrid) : wanted, start);
                AxisOf(relativeScale, axis) = scaled;
                AxisOf(ratio, axis) = math::Abs(start) > GizmoZeroScale ? scaled / start : 1.0;
            }

            if (ratio != Vec3d(1.0, 1.0, 1.0)) {
                const Vec3d local =
                    target.startWorldRotation.UnrotateVector(target.startWorldLocation - pivot_);
                worldLocation =
                    pivot_ + target.startWorldRotation.RotateVector(
                                 Vec3d(local.x * ratio.x, local.y * ratio.y, local.z * ratio.z));
            }

            break;
        }
        case EditorViewportGizmoMode::Select:
            // 부위의 모드는 Select가 아니다(Select에는 부위가 없어 끌기가 시작되지 않는다).
            break;
        }

        // 부모 틀·socket·절대 성분은 SceneComponent가 SetWorldLocationAndRotation과 같은 식으로
        // 바꾼다(42.8절 4).
        auto relative = world->With<SceneComponent>(
            target.component, [&worldLocation, &worldRotation](SceneComponent& scene) noexcept {
                return scene.TryRelativeTransformForWorld(worldLocation, worldRotation);
            });
        if (!relative) {
            Log::Warning(LogLevelEditor,
                         "The gizmo could not convert a world transform to the parent frame "
                         "({Error}); the drag is cancelled",
                         ErrorCodeName(relative.Error()));
            return false;
        }

        if (mode == EditorViewportGizmoMode::Rotate || turned) {
            const Quatd& rotation = relative.Value().rotation;
            const double parts[QuaternionCount] = {rotation.x, rotation.y, rotation.z, rotation.w};
            for (usize index = 0; index < QuaternionCount; ++index) {
                if (!WriteComponent(target.component, RotationPaths[index], parts[index])) {
                    return false;
                }
            }
        } else if (mode == EditorViewportGizmoMode::Scale) {
            for (usize axis = 0; axis < AxisCount; ++axis) {
                if (!WriteComponent(target.component, ScalePaths[axis],
                                    AxisOf(relativeScale, axis))) {
                    return false;
                }
            }
        }

        // 자리가 시작 그대로면(혼자 돌리거나 키운 pivot actor) 위치를 쓰지 않는다 — 행렬 반올림이
        // 기록에 들어가지 않는다. 한 번 쓴 actor는 제자리로 돌아올 때도 쓴다.
        if (worldLocation == target.startWorldLocation && !target.locationWritten) {
            continue;
        }

        target.locationWritten = true;
        if (surface != nullptr && &target == &targets_[targets_.Size() - 1]) {
            // 기즈모는 마지막 대상에 있다. 값 글도 그것이 실제로 간 거리다.
            drag_.ShowTranslation(worldLocation - target.startWorldLocation);
        }

        for (usize axis = 0; axis < AxisCount; ++axis) {
            if (!WriteComponent(target.component, TranslationPaths[axis],
                                AxisOf(relative.Value().translation, axis))) {
                return false;
            }
        }
    }

    if (!targets_.IsEmpty() && !IsIdentityDelta(delta)) {
        written_ = true;
    }

    return true;
}

bool LevelViewportGizmo::WriteComponent(ObjectHandle component, StringView path,
                                        double value) noexcept {
    World* world = worldSource_.GetWorld();
    if (world == nullptr || listened_ == nullptr) {
        return false;
    }

    PropertyPathBuffer parsed;
    if (!ParsePropertyPath(world->Objects(), world->Access(), component, path, parsed)) {
        // SceneComponent에는 relativeTransform이 늘 있다 — 찾지 못하면 계약 위반이다.
        Log::Error(LogLevelEditor, "The gizmo target has no '{Field}' field", path);
        return false;
    }

    FieldValue field(allocator_);
    field.kind = ValueKind::Float64;
    field.float64 = value;
    CommandHeader header;
    header.document = listened_->Id();
    header.transactionId = transaction_;
    const ObjectHandle targets[] = {component};
    const CommandResult set =
        worldSource_.Commands().SetProperty(header, targets, parsed.View(), field);
    if (!set.IsSuccess()) {
        Log::Warning(LogLevelEditor,
                     "The gizmo could not write '{Field}' ({Status}, {Issue}); the drag is "
                     "cancelled",
                     path, CommandStatusName(set.status), CommandIssueName(set.issue));
        return false;
    }

    return true;
}

void LevelViewportGizmo::FinishDrag() noexcept {
    if (!drag_.IsActive()) {
        return;
    }

    drag_.End();
    vertexSnap_.End();
    ReportFading();
    snappedTranslation_ = Vec3d();
    targets_.Clear();
    if (EditorViewportGizmoTarget* target = dragTarget_; target != nullptr) {
        dragTarget_ = nullptr;
        if (written_ && !failed_) {
            target->End();
        } else {
            target->Cancel();
        }
    }

    if (transaction_ != 0 && listened_ != nullptr) {
        CommandHeader header;
        header.document = listened_->Id();
        header.transactionId = transaction_;
        // 움직이지 않았거나 쓰기가 실패했으면 기록 없이 닫는다(STD245 — 실패면 쓴 것까지 되돌린다).
        const CommandResult closed = written_ && !failed_
                                         ? worldSource_.Commands().EndTransaction(header)
                                         : worldSource_.Commands().CancelTransaction(header);
        if (!closed.IsSuccess()) {
            Log::Warning(LogLevelEditor, "The gizmo could not close its edit ({Status}, {Issue})",
                         CommandStatusName(closed.status), CommandIssueName(closed.issue));
        }
    }

    transaction_ = 0;
    duplicatePending_ = false;
    written_ = false;
    failed_ = false;
    UpdateGuide();
    viewport_.RequestRedraw();
}

void LevelViewportGizmo::SetHovered(EditorViewportGizmoPart part) noexcept {
    if (part == hovered_) {
        return;
    }

    hovered_ = part;
    UpdateGuide();
    viewport_.RequestRedraw();
}

void LevelViewportGizmo::UpdateHover(const EditorViewportPointer& pointer) noexcept {
    const Optional<EditorViewportProjection> projection = Projection();
    const Optional<EditorViewportGizmoFrame> frame = Frame();
    if (!projection || !frame) {
        SetHovered(EditorViewportGizmoPart::None);
        return;
    }

    const EditorViewportGizmoState state = MakeState(*frame, pointer.dpiScale);
    SetHovered(HitTestEditorViewportGizmo(*projection, state, pointer.pixel));
}

} // namespace rocks::editor

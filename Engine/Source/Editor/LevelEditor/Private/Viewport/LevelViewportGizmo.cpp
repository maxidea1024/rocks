#include "LevelViewportGizmo.h"

#include "../LevelEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorViewportGizmoGuide.h>
#include <EditorViewport/EditorViewportGizmoGuideView.h>
#include <EditorViewport/EditorViewportView.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

// Transaction 제목이다(UE "Move Actors"·"Rotate Actors"·"Scale Actors" — 42.8절 5).
constexpr StringView MoveActorsTitle = "Move Actors";
constexpr StringView RotateActorsTitle = "Rotate Actors";
constexpr StringView ScaleActorsTitle = "Scale Actors";
// 크기 성분의 최소 절댓값이다(42.8절 4 — UE는 MinimumScale 속성만 있고 자르지 않는다. Rocks는 0
// 크기가 자식 틀 역행렬을 깨므로 자른다. 0을 지나 음수로 가는 거울은 UE처럼 둔다).
constexpr double GizmoMinimumScale = 0.0001;
// 시작 크기가 0이라고 보는 절댓값이다(UE FMath::IsNearlyZero 기본 UE_SMALL_NUMBER).
constexpr double GizmoZeroScale = 1.0e-8;
// 조상을 따라 올라가는 최대 단계다(부착 고리를 끊는다 — 정상 World에는 고리가 없다).
constexpr uint32 MaxAttachDepth = 1024;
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

} // namespace

LevelViewportGizmo::LevelViewportGizmo(Allocator& allocator, EditorLevelSession& session,
                                       EditorViewportView& viewport) noexcept
    : allocator_(allocator), session_(session), viewport_(viewport), targets_(allocator) {
}

LevelViewportGizmo::~LevelViewportGizmo() noexcept {
    // 구독한 문서가 아직 세션의 문서일 때만 풀고 닫는다(레벨이 바뀌었으면 이미 부서졌다).
    if (listened_ != nullptr && listened_ == session_.Document()) {
        Disconnect();
    }
}

Result<void> LevelViewportGizmo::Connect() noexcept {
    // 앞 문서는 레벨이 바뀌며 이미 부서졌다(세션이 닫은 뒤 알린다) — 풀지 않고 잊는다. 그 문서의
    // Transaction도 문서와 함께 사라졌다.
    if (listened_ != nullptr && listened_ == session_.Document()) {
        Disconnect();
    }

    listened_ = nullptr;
    drag_.End();
    targets_.Clear();
    transaction_ = 0;
    written_ = false;
    failed_ = false;
    hovered_ = EditorViewportGizmoPart::None;
    UpdateGuide();
    WorldDocument* document = session_.Document();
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

void LevelViewportGizmo::SetMode(EditorViewportGizmoMode mode) noexcept {
    if (drag_.IsActive() || mode == mode_) {
        return;
    }

    mode_ = mode;
    hovered_ = EditorViewportGizmoPart::None;
    UpdateGuide();
    viewport_.RequestRedraw();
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
    EditorViewportGizmoState state;
    state.mode = mode_;
    state.frame = frame;
    state.hovered = drag_.IsActive() ? EditorViewportGizmoPart::None : hovered_;
    state.active = drag_.Part();
    state.scaleDrag = drag_.Info().scalePixels;
    state.dpiScale = viewport_.DpiScale();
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

bool LevelViewportGizmo::OnLeftDown(const EditorViewportPointer& pointer) noexcept {
    // Alt 누름은 카메라 궤도다(Alt 복제 끌기는 ST9c3 — 42.8절 5).
    if (pointer.modifiers.alt || drag_.IsActive() || listened_ == nullptr) {
        return false;
    }

    const Optional<EditorViewportProjection> projection = Projection();
    const Optional<EditorViewportGizmoFrame> frame = Frame();
    if (!projection || !frame) {
        return false;
    }

    EditorViewportGizmoState state;
    state.mode = mode_;
    state.frame = *frame;
    state.dpiScale = pointer.dpiScale;
    const EditorViewportGizmoPart part =
        HitTestEditorViewportGizmo(*projection, state, pointer.pixel);
    if (part == EditorViewportGizmoPart::None || !CollectTargets()) {
        return false;
    }

    CommandHeader header;
    header.document = listened_->Id();
    const CommandResult begun =
        session_.Commands().BeginTransaction(header, TitleOf(EditorViewportGizmoModeOf(part)));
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
        (void)session_.Commands().CancelTransaction(header);
        transaction_ = 0;
        targets_.Clear();
        return false;
    }

    pivot_ = frame->origin;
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

    if (!ApplyDelta(drag_.Update(pixel))) {
        failed_ = true;
    }

    UpdateGuide();
    viewport_.RequestRedraw();
}

void LevelViewportGizmo::OnLeftDrag(const EditorViewportPointer& pointer) noexcept {
    if (!drag_.IsActive()) {
        return;
    }

    StepDrag(pointer.pixel);
}

void LevelViewportGizmo::OnLeftUp(const EditorViewportPointer& pointer) noexcept {
    if (!drag_.IsActive()) {
        return;
    }

    StepDrag(pointer.pixel);
    FinishDrag();
    UpdateHover(pointer);
}

void LevelViewportGizmo::OnLeftLost() noexcept {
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

ObjectHandle LevelViewportGizmo::ManipulableRoot(ObjectHandle actor) const noexcept {
    World* world = session_.GetWorld();
    if (world == nullptr || world->IsPendingDestroy(actor)) {
        return ObjectHandle{};
    }

    auto root =
        world->With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    return root ? root.Value() : ObjectHandle{};
}

bool LevelViewportGizmo::HasSelectedAncestor(ObjectHandle actor) const noexcept {
    World* world = session_.GetWorld();
    if (world == nullptr || listened_ == nullptr) {
        return false;
    }

    const SelectionSet& selection = listened_->Selection();
    ObjectHandle component = ManipulableRoot(actor);
    for (uint32 depth = 0; depth < MaxAttachDepth && !component.IsNull(); ++depth) {
        auto parent = world->With<SceneComponent>(
            component, [](SceneComponent& scene) noexcept { return scene.Parent(); });
        if (!parent || parent.Value().IsNull()) {
            return false;
        }

        auto owner = world->With<SceneComponent>(
            parent.Value(), [](SceneComponent& scene) noexcept { return scene.GetOwner(); });
        if (owner && owner.Value() != actor && selection.Contains(owner.Value())) {
            return true;
        }

        component = parent.Value();
    }

    return false;
}

Optional<EditorViewportGizmoFrame> LevelViewportGizmo::Frame() const noexcept {
    World* world = session_.GetWorld();
    if (world == nullptr || listened_ == nullptr) {
        return {};
    }

    // 마지막으로 고른 끌 수 있는 actor다(UE GetLastSelectedEditorManipulableElement).
    const Span<const ObjectHandle> selected = listened_->Selection().Elements();
    for (usize index = selected.Size(); index > 0; --index) {
        const ObjectHandle actor = selected[index - 1];
        const ObjectHandle root = ManipulableRoot(actor);
        if (root.IsNull() || HasSelectedAncestor(actor)) {
            continue;
        }

        // 크기 모드는 고른 좌표계와 상관없이 Local이다(고른 값은 남는다 — UE GetCoordSystem).
        const EditorViewportGizmoSpace space =
            mode_ == EditorViewportGizmoMode::Scale ? EditorViewportGizmoSpace::Local : space_;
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
    World* world = session_.GetWorld();
    if (world == nullptr || listened_ == nullptr) {
        return false;
    }

    for (const ObjectHandle actor : listened_->Selection().Elements()) {
        const ObjectHandle root = ManipulableRoot(actor);
        if (root.IsNull() || HasSelectedAncestor(actor)) {
            continue;
        }

        auto read = world->With<SceneComponent>(root, [root](SceneComponent& scene) noexcept {
            LevelViewportGizmoTarget value;
            value.root = root;
            value.startRelative = scene.RelativeTransform();
            value.startWorldLocation = scene.WorldLocation();
            value.startWorldRotation = scene.WorldQuaternion();
            return value;
        });
        if (!read) {
            // 선택 목록과 World가 어긋났다(같은 프레임에 지워짐 등) — 그 actor는 빠진다.
            Log::Warning(LogLevelEditor,
                         "The gizmo skips an actor whose root cannot be read ({Error})",
                         ErrorCodeName(read.Error()));
            continue;
        }

        // world 값을 상대 값으로 바꿀 수 없는 actor(부모 틀 역행렬이 없음 — 크기 0 축 등)는 시작
        // 때 뺀다. 넣어 두면 첫 걸음에서 실패해 함께 고른 actor까지 모두 멈춘다.
        const LevelViewportGizmoTarget& start = read.Value();
        auto convertible =
            world->With<SceneComponent>(root, [&start](SceneComponent& scene) noexcept {
                return scene.TryRelativeTransformForWorld(start.startWorldLocation,
                                                          start.startWorldRotation);
            });
        if (!convertible) {
            const auto error = convertible.Error();
            Log::Warning(LogLevelEditor,
                         "The gizmo skips an actor it cannot convert to its parent frame ({Error})",
                         ErrorCodeName(error));
            continue;
        }

        if (auto added = targets_.TryPushBack(read.Value()); !added) {
            Log::Warning(LogLevelEditor, "The gizmo could not list the selected actors ({Error})",
                         ErrorCodeName(added.Error()));
            targets_.Clear();
            return false;
        }
    }

    return !targets_.IsEmpty();
}

bool LevelViewportGizmo::ApplyDelta(const EditorViewportGizmoDelta& delta) noexcept {
    World* world = session_.GetWorld();
    if (world == nullptr) {
        return false;
    }

    const EditorViewportGizmoMode mode = EditorViewportGizmoModeOf(drag_.Part());
    for (LevelViewportGizmoTarget& target : targets_) {
        Vec3d worldLocation = target.startWorldLocation;
        Quatd worldRotation = target.startWorldRotation;
        Vec3d relativeScale = target.startRelative.scale;
        switch (mode) {
        case EditorViewportGizmoMode::Translate:
            worldLocation = target.startWorldLocation + delta.translation;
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
                const double scaled = ClampScale(wanted, start);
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
            target.root, [&worldLocation, &worldRotation](SceneComponent& scene) noexcept {
                return scene.TryRelativeTransformForWorld(worldLocation, worldRotation);
            });
        if (!relative) {
            Log::Warning(LogLevelEditor,
                         "The gizmo could not convert a world transform to the parent frame "
                         "({Error}); the drag is cancelled",
                         ErrorCodeName(relative.Error()));
            return false;
        }

        if (mode == EditorViewportGizmoMode::Rotate) {
            const Quatd& rotation = relative.Value().rotation;
            const double parts[QuaternionCount] = {rotation.x, rotation.y, rotation.z, rotation.w};
            for (usize index = 0; index < QuaternionCount; ++index) {
                if (!WriteComponent(target.root, RotationPaths[index], parts[index])) {
                    return false;
                }
            }
        } else if (mode == EditorViewportGizmoMode::Scale) {
            for (usize axis = 0; axis < AxisCount; ++axis) {
                if (!WriteComponent(target.root, ScalePaths[axis], AxisOf(relativeScale, axis))) {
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
        for (usize axis = 0; axis < AxisCount; ++axis) {
            if (!WriteComponent(target.root, TranslationPaths[axis],
                                AxisOf(relative.Value().translation, axis))) {
                return false;
            }
        }
    }

    if (!IsIdentityDelta(delta)) {
        written_ = true;
    }

    return true;
}

bool LevelViewportGizmo::WriteComponent(ObjectHandle root, StringView path, double value) noexcept {
    World* world = session_.GetWorld();
    if (world == nullptr || listened_ == nullptr) {
        return false;
    }

    PropertyPathBuffer parsed;
    if (!ParsePropertyPath(world->Objects(), world->Access(), root, path, parsed)) {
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
    const ObjectHandle targets[] = {root};
    const CommandResult set =
        session_.Commands().SetProperty(header, targets, parsed.View(), field);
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
    targets_.Clear();
    if (transaction_ != 0 && listened_ != nullptr) {
        CommandHeader header;
        header.document = listened_->Id();
        header.transactionId = transaction_;
        // 움직이지 않았거나 쓰기가 실패했으면 기록 없이 닫는다(STD245 — 실패면 쓴 것까지 되돌린다).
        const CommandResult closed = written_ && !failed_
                                         ? session_.Commands().EndTransaction(header)
                                         : session_.Commands().CancelTransaction(header);
        if (!closed.IsSuccess()) {
            Log::Warning(LogLevelEditor, "The gizmo could not close its edit ({Status}, {Issue})",
                         CommandStatusName(closed.status), CommandIssueName(closed.issue));
        }
    }

    transaction_ = 0;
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

    EditorViewportGizmoState state;
    state.mode = mode_;
    state.frame = *frame;
    state.dpiScale = pointer.dpiScale;
    SetHovered(HitTestEditorViewportGizmo(*projection, state, pointer.pixel));
}

} // namespace rocks::editor

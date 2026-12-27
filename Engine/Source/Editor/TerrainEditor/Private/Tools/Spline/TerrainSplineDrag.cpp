// 지형 spline의 gizmo와 접선 끌기(Docs/Design/Terrain 8.12.5절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../TerrainEditorLog.h"
#include "../TerrainToolTarget.h"
#include "TerrainSplineDrag.h"
#include "TerrainSplineEditing.h"
#include "TerrainSplineNewPoint.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorViewport/EditorViewportNavigation.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <Terrain/Splines/TerrainSplineGeometry.h>
#include <Terrain/Splines/TerrainSplinePlace.h>
#include <Terrain/Splines/TerrainSplinePoint.generated.h>
#include <Terrain/Splines/TerrainSplinePoint.h>
#include <Terrain/Splines/TerrainSplinesComponent.generated.h>
#include <Terrain/Splines/TerrainSplinesComponent.h>
#include <Terrain/World/TerrainInfo.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr StringView SplineModifyPointTitle = "Modify Terrain Spline Control Point";
constexpr StringView SplineModifyTangentTitle = "Modify Terrain Spline Tangent";
constexpr StringView SplineDuplicateTitle = "Duplicate Terrain Spline Point";

// 회전을 이 각(라디안 — 5도)씩 나눠 더한다. 각도 값에 더하는 방식이라 한 번에 크게 돌리면
// 어긋난다.
constexpr double SplineTurnStep = math::Pi<double> / 36.0;

// spline 좌표의 축들이 world에서 향하는 방향이다(단위, 서로 수직).
struct SplineAxes {
    Vec3d x = Vec3d::UnitX();
    Vec3d y = Vec3d::UnitY();
    Vec3d z = Vec3d::UnitZ();

    static SplineAxes Of(const Mat4d& toWorld, const Vec3d& forward, const Vec3d& up) noexcept {
        SplineAxes axes;
        axes.x = toWorld.TransformVector(forward).NormalizedOr(Vec3d::UnitX());
        const Vec3d lifted = toWorld.TransformVector(up);
        axes.z = (lifted - axes.x * Dot(lifted, axes.x)).NormalizedOr(Vec3d::UnitZ());
        axes.y = Cross(axes.z, axes.x);
        return axes;
    }
};

} // namespace

TerrainSplineDrag::TerrainSplineDrag(TerrainToolTarget& target,
                                     TerrainSplineEditing& editing) noexcept
    : target_(target), editing_(editing) {
}

// --- 시작과 끝

ObjectHandle TerrainSplineDrag::Component() const noexcept {
    const TerrainInfo* info = target_.Info();
    return info != nullptr && !info->Owner().IsNull()
               ? TerrainSplinesComponent::Find(target_.GetWorld(), info->Owner())
               : ObjectHandle{};
}

bool TerrainSplineDrag::Start(Kind kind) noexcept {
    // 놓을 때 쓰지 못할 것이면 시작하지 않는다.
    if (IsDragging() || editing_.Selection().IsEmpty() || target_.History().IsOpen()) {
        return false;
    }

    edit_ = editing_.Open();
    const auto toLocal = edit_ ? edit_->ComponentToWorld().TryInverse()
                               : Result<Mat4d>::Failure(ErrorCode::NotFound);
    if (!toLocal || !editing_.ReadIndices(*edit_, chosen_)) {
        Reset();
        return false;
    }

    toLocal_ = toLocal.Value();
    for (const uint32 point : chosen_.points) {
        if (auto added = starts_.TryPushBack(edit_->Network().points[point]); !added) {
            Log::Error(LogTerrainEditor, "The terrain spline drag could not start: {Error}",
                       ErrorCodeName(added.Error()));
            Reset();
            return false;
        }
    }

    kind_ = kind;
    return true;
}

void TerrainSplineDrag::Reset() noexcept {
    kind_ = Kind::None;
    edit_.Reset();
    chosen_.points.Clear();
    chosen_.segments.Clear();
    starts_.Clear();
    turned_ = Quatd::Identity();
    plan_ = CopyPlan::Waiting;
    steps_ = 0;
    pull_.End();
}

void TerrainSplineDrag::End() noexcept {
    if (!IsDragging()) {
        return;
    }

    const Kind ending = kind_;
    const bool isCopied = ending == Kind::Copy && plan_ != CopyPlan::Waiting;
    HidePreview();
    // 쓰는 동안 오는 알림이 끄는 중으로 보지 않게 먼저 끝낸다.
    Optional<TerrainSplineEdit> edit = Move(edit_);
    TerrainSplineIndices chosen = Move(chosen_);
    Reset();
    if (isCopied) {
        const TerrainSplineOptions& options = editing_.Options();
        if (options.autoRotates) {
            edit->AutoRotate(chosen.points[0], options.rotatesForward);
        }

        (void)editing_.Commit(*edit, SplineDuplicateTitle, &chosen);
    } else if (ending != Kind::Copy) {
        (void)editing_.Commit(*edit, ending == Kind::Tangent ? SplineModifyTangentTitle
                                                             : SplineModifyPointTitle);
    }

    onMoved_.ExecuteIfBound();
}

void TerrainSplineDrag::Cancel() noexcept {
    if (!IsDragging()) {
        return;
    }

    HidePreview();
    Reset();
    onMoved_.ExecuteIfBound();
}

void TerrainSplineDrag::ShowPreview() noexcept {
    const Result<void> shown = target_.GetWorld().With<TerrainSplinesComponent>(
        Component(), [this](TerrainSplinesComponent& component) noexcept {
            return component.PreviewForTool(edit_->Network(), chosen_.points.View(),
                                            chosen_.segments.View());
        });
    if (!shown) {
        Log::Warning(LogTerrainEditor, "The terrain spline drag could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }

    onMoved_.ExecuteIfBound();
}

void TerrainSplineDrag::HidePreview() noexcept {
    // component가 그사이 없어졌으면 할 일이 없다.
    (void)target_.GetWorld().With<TerrainSplinesComponent>(
        Component(),
        [](TerrainSplinesComponent& component) noexcept { component.EndToolPreview(); });
}

// --- gizmo

Optional<editor::EditorViewportGizmoFrame>
TerrainSplineDrag::Frame(editor::EditorViewportGizmoSpace space) noexcept {
    TerrainSplinePointValues point;
    Mat4d toWorld = Mat4d::Identity();
    if (const TerrainSplineEdit* edited = Edited(); edited != nullptr) {
        if (chosen_.points.IsEmpty()) {
            return {};
        }

        point = edited->Network().points[chosen_.points[0]];
        toWorld = edited->ComponentToWorld();
    } else {
        const TerrainSplineSelection& selection = editing_.Selection();
        if (selection.points.IsEmpty() || !(selection.terrain == target_.TerrainGuid())) {
            return {};
        }

        World& world = target_.GetWorld();
        const auto values = world.With<TerrainSplinePoint>(
            selection.points[0], [](TerrainSplinePoint& at) noexcept { return at.Values(); });
        const auto matrix = world.With<TerrainSplinesComponent>(
            Component(),
            [](TerrainSplinesComponent& component) noexcept { return component.WorldMatrix(); });
        if (!values || !matrix) {
            return {}; // 방금 없어졌다. 다음 Tick이 선택에서 뺀다
        }

        point = values.Value();
        toWorld = matrix.Value();
    }

    if (!point.IsUsable()) {
        return {};
    }

    editor::EditorViewportGizmoFrame frame;
    frame.origin = toWorld.TransformPoint(point.location);
    if (space != editor::EditorViewportGizmoSpace::World) {
        const Quatd rotation = point.rotation.ToQuaternion();
        const SplineAxes axes = SplineAxes::Of(toWorld, rotation.GetAxisX(), rotation.GetAxisZ());
        frame.axisX = axes.x;
        frame.axisY = axes.y;
        frame.axisZ = axes.z;
    }

    return frame;
}

bool TerrainSplineDrag::AllowsPart(editor::EditorViewportGizmoPart part) const noexcept {
    return part < editor::EditorViewportGizmoPart::ScaleX;
}

bool TerrainSplineDrag::Begin(editor::EditorViewportGizmoPart part,
                              const editor::EditorViewportModifiers& modifiers) noexcept {
    const usize count = editing_.Selection().points.Size();
    const bool isCopying =
        modifiers.alt && count == 1 &&
        editor::EditorViewportGizmoModeOf(part) == editor::EditorViewportGizmoMode::Translate;
    return count > 0 && Start(isCopying ? Kind::Copy : Kind::Transform);
}

bool TerrainSplineDrag::Apply(const editor::EditorViewportGizmoDelta& delta) noexcept {
    if (kind_ == Kind::Copy) {
        return Copy(toLocal_.TransformVector(delta.translation));
    }

    if (kind_ != Kind::Transform) {
        return false;
    }

    Turn(delta.rotation);
    Shift(toLocal_.TransformVector(delta.translation));
    // 이웃을 가장 잘 보는 socket이 바뀌었을 수 있다. 메시가 없으면 접선의 부호만 다시 고른다(UE).
    for (const uint32 point : chosen_.points) {
        if (auto connected = edit_->SetConnections(point, true); !connected) {
            Log::Error(LogTerrainEditor,
                       "The connections of a dragged terrain spline point were not chosen again: "
                       "{Error}",
                       ErrorCodeName(connected.Error()));
        }
    }

    ShowPreview();
    return true;
}

void TerrainSplineDrag::Shift(const Vec3d& moved) noexcept {
    for (usize index = 0; index < chosen_.points.Size(); ++index) {
        TerrainSplinePointValues values = edit_->Network().points[chosen_.points[index]];
        values.location = starts_[index].location + moved;
        // 유한하지 않은 자리는 거부한다. 앞 걸음에 남는다.
        (void)edit_->SetPoint(chosen_.points[index], values);
    }
}

void TerrainSplineDrag::Turn(const Quatd& turned) noexcept {
    const Quatd step = turned * turned_.Conjugate();
    turned_ = turned;
    Vec3d worldAxis;
    double angle = 0.0;
    step.ToAxisAngle(worldAxis, angle);
    if (!(angle > 0.0) || !math::IsFinite(angle)) {
        return;
    }

    const SplineAxes axes =
        SplineAxes::Of(edit_->ComponentToWorld(), Vec3d::UnitX(), Vec3d::UnitZ());
    const Vec3d axis(Dot(worldAxis, axes.x), Dot(worldAxis, axes.y), Dot(worldAxis, axes.z));
    const int32 count = math::Max(math::CeilToInt32(angle / SplineTurnStep), 1);
    for (const uint32 point : chosen_.points) {
        TerrainSplinePointValues values = edit_->Network().points[point];
        Rotator<double>& rotation = values.rotation;
        for (int32 index = 0; index < count; ++index) {
            // 축을 점의 좌표로 돌려 각도 값에 더한다(UE).
            const Vec3d around = rotation.ToQuaternion().UnrotateVector(axis).NormalizedOr(axis);
            const auto added =
                Rotator<double>::TryFromQuaternion(Quatd::FromUnitAxisAngle(around, angle / count));
            if (!added) {
                break;
            }

            rotation.yaw = Rotator<double>::NormalizeAxis(rotation.yaw + added.Value().yaw);
            rotation.pitch =
                math::Clamp(rotation.pitch + Rotator<double>::NormalizeAxis(added.Value().pitch),
                            -MaxTilt, MaxTilt);
            rotation.roll =
                math::Clamp(rotation.roll + Rotator<double>::NormalizeAxis(added.Value().roll),
                            -MaxTilt, MaxTilt);
        }

        (void)edit_->SetPoint(point, values);
    }
}

// --- 복제

void TerrainSplineDrag::PlanCopy(const TerrainSplineEdit& edit, uint32 point,
                                 const Vec3d& moved) noexcept {
    // 이웃 쪽과 끈 쪽 사이 각의 코사인이 가장 큰 segment다.
    const TerrainSplineNetwork& network = edit.Network();
    const Vec3d along = moved.NormalizedOr(Vec3d::Zero());
    usize count = 0;
    double nearest = 0.0;
    for (uint32 segment = 0; segment < network.segments.Size(); ++segment) {
        const TerrainSplineSegmentValues& values = network.segments[segment];
        const bool isStart = values.startPoint == point;
        const uint32 other = isStart ? values.endPoint : values.startPoint;
        if ((!isStart && values.endPoint != point) || !edit.HasPoint(other)) {
            continue;
        }

        const Vec3d toOther = network.points[other].location - network.points[point].location;
        const double cosine = Dot(toOther.NormalizedOr(Vec3d::Zero()), along);
        if (count == 0 || cosine > nearest) {
            copySegment_ = segment;
            nearest = cosine;
        }

        ++count;
    }

    // 이어진 것이 하나면 그쪽으로 끌 때만 나눈다. 둘 이상이면 끝이 아니므로 늘 나눈다(UE).
    plan_ = count >= 2 || (count == 1 && nearest > 0.0) ? CopyPlan::Split : CopyPlan::Extend;
}

bool TerrainSplineDrag::Copy(const Vec3d& moved) noexcept {
    if (steps_ < CopyDelaySteps) {
        ++steps_;
        return true;
    }

    if (!moved.IsFinite() || (plan_ == CopyPlan::Waiting && moved == Vec3d::Zero())) {
        return true;
    }

    // 나누면 번호가 밀리므로 걸음마다 처음부터 한다.
    Optional<TerrainSplineEdit> edit = editing_.Open();
    TerrainSplineIndices chosen;
    if (!edit || !editing_.ReadIndices(*edit, chosen) || chosen.points.Size() != 1) {
        return false;
    }

    const uint32 original = chosen.points[0];
    if (plan_ == CopyPlan::Waiting) {
        PlanCopy(*edit, original, moved);
    }

    TerrainSplinePointValues values = starts_[0];
    values.location = values.location + moved;
    const auto make = [&]() noexcept -> Result<uint32> {
        if (plan_ == CopyPlan::Split) {
            auto split = edit->Split(copySegment_, values.location);
            if (!split) {
                return split;
            }

            // 나눈 자리의 폭과 감쇠에, 끈 자리와 원래 점의 회전이다.
            TerrainSplinePointValues between = edit->Network().points[split.Value()];
            between.location = values.location;
            between.rotation = values.rotation;
            if (auto placed = edit->SetPoint(split.Value(), between); !placed) {
                return Result<uint32>::Failure(placed.Error());
            }

            // 끈 자리에서 이웃의 socket을 다시 본다.
            const auto connected = edit->SetConnections(split.Value(), true);
            return connected ? Move(split) : Result<uint32>::Failure(connected.Error());
        }

        ClearTerrainSplinePointMesh(values);
        auto added = edit->AddPoint(values);
        if (!added) {
            return added;
        }

        const uint32 first = edit->FirstSegment(original);
        const bool isStart = first == TerrainSplineEdit::NoIndex ||
                             edit->Network().segments[first].endPoint == original;
        const auto joined =
            isStart ? edit->Join(original, added.Value()) : edit->Join(added.Value(), original);
        if (!joined) {
            return Result<uint32>::Failure(joined.Error());
        }

        if (editing_.Options().autoRotates) {
            edit->AutoRotate(original, editing_.Options().rotatesForward);
        }

        return added;
    };
    const auto made = make();
    if (!made) {
        Log::Error(LogTerrainEditor, "The terrain spline point could not be duplicated: {Error}",
                   ErrorCodeName(made.Error()));
        return false;
    }

    chosen_.points[0] = made.Value();
    chosen_.segments.Clear();
    edit_ = Move(edit);
    ShowPreview();
    return true;
}

// --- 접선

bool TerrainSplineDrag::BeginTangent(const editor::EditorViewportProjection& projection,
                                     const TerrainSplineHandle& handle,
                                     const Vec2d& pixel) noexcept {
    if (!Start(Kind::Tangent)) {
        return false;
    }

    if (!edit_->HasSegment(handle.segment)) {
        Reset();
        return false;
    }

    const TerrainSplineSegmentValues& values = edit_->Network().segments[handle.segment];
    const uint32 point = handle.isEnd ? values.endPoint : values.startPoint;
    if (!edit_->HasPoint(point)) {
        Reset();
        return false;
    }

    handle_ = handle;
    startLength_ = handle.isEnd ? values.endTangentLength : values.startTangentLength;
    // 손잡이는 끝이 이어진 자리에서 나간다: 점이거나, 점 메시의 socket이다.
    const TerrainSplinePointValues& at = edit_->Network().points[point];
    const TerrainSplineSocket& socket = handle.isEnd ? values.endSocket : values.startSocket;
    const Quatd rotation = TerrainSplineConnectionPlace(at, socket).rotation.ToQuaternion();
    // socket에서는 뒤로 나가지 못한다.
    isForwardOnly_ = startLength_ >= 0.0f || (at.HasMesh() && !socket.name.IsNone());
    forward_ = rotation.GetAxisX();
    const SplineAxes axes =
        SplineAxes::Of(edit_->ComponentToWorld(), forward_, rotation.GetAxisZ());
    editor::EditorViewportGizmoState state;
    state.frame = {.origin = handle.position, .axisX = axes.x, .axisY = axes.y, .axisZ = axes.z};
    if (!pull_.Begin(projection, state, editor::EditorViewportGizmoPart::TranslateX, pixel)) {
        Reset();
        return false;
    }

    return true;
}

void TerrainSplineDrag::DragTangent(const Vec2d& pixel) noexcept {
    if (kind_ != Kind::Tangent) {
        return;
    }

    // 손잡이는 이어진 자리에서 길이의 절반만큼 떨어져 있다.
    const Vec3d moved = toLocal_.TransformVector(pull_.Update(pixel).translation);
    const float length = static_cast<float>(startLength_ + 2.0 * Dot(moved, forward_));
    if (!math::IsFinite(length)) {
        return;
    }

    TerrainSplineSegmentValues values = edit_->Network().segments[handle_.segment];
    float& tangent = handle_.isEnd ? values.endTangentLength : values.startTangentLength;
    tangent = isForwardOnly_ ? math::Max(length, MinTangent) : math::Min(length, -MinTangent);
    (void)edit_->SetSegment(handle_.segment, values);
    ShowPreview();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

// 경사로의 두 점을 정하는 도구(Docs/Design/Terrain 8.9.5절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainRampPreview.h"
#include "TerrainRampTool.h"
#include "TerrainToolTarget.h"

#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <EditorViewport/EditorViewportGizmoDrag.h>
#include <EditorViewport/EditorViewportNavigation.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <Terrain/World/TerrainWorldSubsystem.h>

namespace rocks {

namespace {

// gizmo로 옮긴 점은 지형 밖 어디나 갈 수 있다. 이보다 먼 자리에는 정점이 없다.
constexpr double RampToolMaxVertex = 1.0e9;

} // namespace

TerrainRampTool::TerrainRampTool(TerrainToolTarget& target) noexcept : target_(target) {
}

// --- 점

bool TerrainRampTool::HasRamp() const noexcept {
    return state_.count == MaxPoints &&
           (state_.points[0].x != state_.points[1].x || state_.points[0].y != state_.points[1].y);
}

Optional<TerrainRamp> TerrainRampTool::MakeRamp(double width, double sideFalloff) const noexcept {
    const Optional<Transform> frame = target_.Frame();
    if (!HasRamp() || !frame) {
        return {};
    }

    TerrainRamp ramp;
    ramp.start = state_.points[0];
    ramp.end = state_.points[1];
    ramp.halfWidth = TerrainRampPreview::HalfWidth(*frame, width);
    ramp.sideFalloff = sideFalloff;
    return ramp;
}

void TerrainRampTool::Clear() noexcept {
    state_ = {};
    start_ = {};
    drag_ = DragKind::None;
}

Optional<int32> TerrainRampTool::FindPoint(const editor::EditorViewportProjection& projection,
                                           const Vec2d& pixel, double width) const noexcept {
    const Optional<Transform> frame = target_.Frame();
    if (!frame) {
        return {};
    }

    Optional<int32> found;
    double nearest = 0.0;
    const double radius = TerrainRampPreview::BallRadius(*frame, Points(), width);
    for (int32 index = 0; index < state_.count; ++index) {
        const Vec3d world = frame->TransformPoint(state_.points[index]);
        const Optional<Vec2d> at = projection.WorldToPixel(world);
        const double size = projection.WorldPerPixel(world);
        if (!at || !(size > 0.0) || (*at - pixel).Length() > math::Max(radius / size, GrabPixels)) {
            continue;
        }

        const double depth = Dot(world - projection.ViewLocation(), projection.Axes().forward);
        if (!found || depth < nearest) {
            found = index;
            nearest = depth;
        }
    }

    return found;
}

Optional<Vec3d> TerrainRampTool::HitSurface(const editor::EditorViewportProjection& projection,
                                            const Vec2d& pixel) noexcept {
    const Optional<TerrainToolHit> hit = target_.HitSurface(projection.PixelToRay(pixel));
    return hit ? Optional<Vec3d>(Vec3d(hit->position.x, hit->position.y, hit->height))
               : Optional<Vec3d>();
}

bool TerrainRampTool::SnapSelected() noexcept {
    TerrainWorldSubsystem* subsystem = target_.Subsystem();
    if (state_.selected < 0 || IsDragging() || subsystem == nullptr) {
        return false;
    }

    Vec3d& point = state_.points[state_.selected];
    if (!(math::Abs(point.x) < RampToolMaxVertex) || !(math::Abs(point.y) < RampToolMaxVertex)) {
        return false;
    }

    const double left = math::Floor(point.x);
    const double top = math::Floor(point.y);
    double heights[4] = {};
    for (int32 index = 0; index < 4; ++index) {
        const IntVec2 vertex(static_cast<int32>(left) + index % 2,
                             static_cast<int32>(top) + index / 2);
        const Optional<float> height = subsystem->SampleHeight(target_.TerrainGuid(), vertex);
        if (!height) {
            return false;
        }

        heights[index] = *height;
    }

    const double x = point.x - left;
    const double y = point.y - top;
    point.z =
        math::Lerp(math::Lerp(heights[0], heights[1], x), math::Lerp(heights[2], heights[3], x), y);
    return true;
}

// --- 누름

bool TerrainRampTool::Press(const editor::EditorViewportProjection& projection, const Vec2d& pixel,
                            double width) noexcept {
    if (IsDragging()) {
        return false;
    }

    State next = state_;
    if (const Optional<int32> point = FindPoint(projection, pixel, width)) {
        next.selected = *point;
    } else {
        const Optional<Vec3d> at = HitSurface(projection, pixel);
        if (!at) {
            return false;
        }

        if (next.count < MaxPoints) {
            next.selected = next.count;
            ++next.count;
        }

        next.points[next.selected] = *at;
    }

    start_ = state_;
    state_ = next;
    drag_ = DragKind::Pointer;
    pressPixel_ = pixel;
    hasMoved_ = false;
    return true;
}

void TerrainRampTool::Drag(const editor::EditorViewportProjection& projection,
                           const Vec2d& pixel) noexcept {
    if (drag_ != DragKind::Pointer) {
        return;
    }

    hasMoved_ = hasMoved_ || (pixel - pressPixel_).Length() >= DragPixels;
    const Optional<Vec3d> at = hasMoved_ ? HitSurface(projection, pixel) : Optional<Vec3d>();
    if (!at) {
        return;
    }

    if (state_.count == 1) {
        state_.selected = 1;
        state_.count = MaxPoints;
    }

    state_.points[state_.selected] = *at;
}

void TerrainRampTool::Release() noexcept {
    drag_ = DragKind::None;
}

// --- gizmo

Optional<editor::EditorViewportGizmoFrame>
TerrainRampTool::Frame(editor::EditorViewportGizmoSpace space) noexcept {
    const Optional<Transform> terrain = target_.Frame();
    if (!terrain || state_.selected < 0) {
        return {};
    }

    editor::EditorViewportGizmoFrame frame;
    frame.origin = terrain->TransformPoint(state_.points[state_.selected]);
    if (space != editor::EditorViewportGizmoSpace::World) {
        const Quatd rotation(terrain->rotation);
        frame.axisX = rotation.GetAxisX();
        frame.axisY = rotation.GetAxisY();
        frame.axisZ = rotation.GetAxisZ();
    }

    return frame;
}

editor::EditorViewportGizmoMode
TerrainRampTool::ModeFor(editor::EditorViewportGizmoMode mode) const noexcept {
    // Select는 gizmo를 숨긴다. 가려진 점을 눌러 끌 수 있게 그대로 둔다.
    return mode == editor::EditorViewportGizmoMode::Select
               ? mode
               : editor::EditorViewportGizmoMode::Translate;
}

bool TerrainRampTool::AllowsPart(editor::EditorViewportGizmoPart part) const noexcept {
    return part <= editor::EditorViewportGizmoPart::TranslateScreen;
}

bool TerrainRampTool::Begin(editor::EditorViewportGizmoPart part,
                            const editor::EditorViewportModifiers& modifiers) noexcept {
    (void)part;
    (void)modifiers;
    if (IsDragging() || state_.selected < 0) {
        return false;
    }

    start_ = state_;
    drag_ = DragKind::Gizmo;
    return true;
}

bool TerrainRampTool::Apply(const editor::EditorViewportGizmoDelta& delta) noexcept {
    const Optional<Transform> frame = target_.Frame();
    if (drag_ != DragKind::Gizmo || !frame) {
        return false;
    }

    const auto moved = frame->TryInverseTransformVector(delta.translation);
    if (!moved) {
        return false;
    }

    state_.points[state_.selected] = start_.points[state_.selected] + moved.Value();
    onGizmoMoved_.ExecuteIfBound();
    return true;
}

void TerrainRampTool::End() noexcept {
    Release();
}

void TerrainRampTool::Cancel() noexcept {
    if (!IsDragging()) {
        return;
    }

    const bool isGizmo = drag_ == DragKind::Gizmo;
    state_ = start_;
    Release();
    if (isGizmo) {
        onGizmoMoved_.ExecuteIfBound();
    }
}

// --- 그리기

Result<void> TerrainRampTool::AppendElements(double width, double sideFalloff,
                                             editor::SceneViewElements& elements) const noexcept {
    const Optional<Transform> frame = target_.Frame();
    return frame ? TerrainRampPreview::Append({.frame = *frame,
                                               .points = Points(),
                                               .selected = state_.selected,
                                               .width = width,
                                               .sideFalloff = sideFalloff},
                                              elements)
                 : Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

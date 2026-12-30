// Mirror의 선을 옮기는 도구(Docs/Design/Terrain 8.9.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainMirrorPreview.h"
#include "TerrainMirrorTool.h"
#include "TerrainToolTarget.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorViewport/EditorViewportGizmoDrag.h>
#include <EditorViewport/EditorViewportNavigation.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/Tools/TerrainToolDocument.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>
#include <TerrainTools/Sculpt/TerrainMirror.h>
#include <TerrainTools/World/TerrainBrushSpace.h>

namespace rocks {

namespace {

constexpr StringView MirrorToolMoveTitle("Move Mirror Point");
// 점은 지형 밖 어디나 갈 수 있다. 이보다 먼 자리에는 정점이 없다.
constexpr double MirrorToolMaxVertex = 1.0e9;

} // namespace

TerrainMirrorTool::TerrainMirrorTool(TerrainToolDocument& document,
                                     TerrainToolTarget& target) noexcept
    : document_(document), target_(target) {
}

TerrainMirrorTool::~TerrainMirrorTool() = default;

// --- 자리

Optional<TerrainMirrorTool::State> TerrainMirrorTool::Read() const noexcept {
    auto borrow = document_.Read();
    if (!borrow) {
        return {};
    }

    auto settings = borrow.Value().Get();
    if (!settings) {
        return {};
    }

    return State{.point = settings.Value()->mirrorPoint, .values = settings.Value()->mirror};
}

Optional<IntRect> TerrainMirrorTool::Extent() const noexcept {
    TerrainWorldSubsystem* subsystem = target_.Subsystem();
    const Optional<TerrainBrushSpace> space =
        subsystem != nullptr ? TerrainBrushSpace::Of(*subsystem, target_.TerrainGuid())
                             : Optional<TerrainBrushSpace>();
    return space ? Optional<IntRect>(space->extent) : Optional<IntRect>();
}

Optional<Vec2d> TerrainMirrorTool::Center() const noexcept {
    const Optional<IntRect> extent = Extent();
    if (!extent) {
        return {};
    }

    // max는 마지막 정점의 다음이다.
    return Vec2d(0.5 * (extent->min.x + extent->max.x - 1),
                 0.5 * (extent->min.y + extent->max.y - 1));
}

bool TerrainMirrorTool::HasLine() const noexcept {
    const Optional<State> state = Read();
    const Optional<IntRect> extent = state ? Extent() : Optional<IntRect>();
    return extent && TerrainMirror::Of(state->values.operation, state->values.smoothingWidth,
                                       state->point, *extent)
                         .HasValue();
}

Optional<TerrainMirrorTool::Plane> TerrainMirrorTool::MakePlane(const State& state) const noexcept {
    const Optional<Transform> frame = target_.Frame();
    const Optional<IntRect> extent = frame ? Extent() : Optional<IntRect>();
    const Optional<Vec2d> center = extent ? Center() : Optional<Vec2d>();
    if (!center) {
        return {};
    }

    Plane plane;
    plane.frame = *frame;
    plane.extent = *extent;
    plane.splitsX = TerrainMirror::SplitsX(state.values.operation);
    plane.center =
        plane.splitsX ? Vec3d(state.point.x, center->y, 0.0) : Vec3d(center->x, state.point.y, 0.0);
    // 지형 밖이면 높이는 0이다. NaN도 여기서 걸린다.
    if (!(math::Abs(plane.center.x) < MirrorToolMaxVertex) ||
        !(math::Abs(plane.center.y) < MirrorToolMaxVertex)) {
        return plane;
    }

    const IntVec2 vertex(math::RoundToInt32(plane.center.x), math::RoundToInt32(plane.center.y));
    if (const Optional<float> height =
            target_.Subsystem()->SampleHeight(target_.TerrainGuid(), vertex)) {
        plane.center.z = *height;
    }

    return plane;
}

// --- gizmo

Optional<editor::EditorViewportGizmoFrame>
TerrainMirrorTool::Frame(editor::EditorViewportGizmoSpace space) noexcept {
    (void)space;
    const Optional<State> state = Read();
    const Optional<Plane> plane = state ? MakePlane(*state) : Optional<Plane>();
    if (!plane) {
        return {};
    }

    const Quatd rotation(plane->frame.rotation);
    const double side = TerrainMirror::GoesPositive(state->values.operation) ? 1.0 : -1.0;
    editor::EditorViewportGizmoFrame frame;
    frame.origin = plane->frame.TransformPoint(plane->center) + Vec3d(0.0, 0.0, GizmoLift);
    // Z 둘레로 반 바퀴 돌린 축이다.
    frame.axisX = rotation.GetAxisX() * side;
    frame.axisY = rotation.GetAxisY() * side;
    frame.axisZ = rotation.GetAxisZ();
    return frame;
}

editor::EditorViewportGizmoMode
TerrainMirrorTool::ModeFor(editor::EditorViewportGizmoMode mode) const noexcept {
    return mode == editor::EditorViewportGizmoMode::Select
               ? mode
               : editor::EditorViewportGizmoMode::Translate;
}

bool TerrainMirrorTool::AllowsPart(editor::EditorViewportGizmoPart part) const noexcept {
    const Optional<State> state = Read();
    return state && part == (TerrainMirror::SplitsX(state->values.operation)
                                 ? editor::EditorViewportGizmoPart::TranslateX
                                 : editor::EditorViewportGizmoPart::TranslateY);
}

bool TerrainMirrorTool::Begin(editor::EditorViewportGizmoPart part,
                              const editor::EditorViewportModifiers& modifiers) noexcept {
    (void)part;
    (void)modifiers;
    const Optional<State> state = Read();
    if (!state || IsDragging()) {
        return false;
    }

    auto made = UniquePtr<editor::TransactionScope>::TryMake(
        TerrainAllocator(), document_.History(), MirrorToolMoveTitle);
    if (!made || !made.Value()->IsOpen()) {
        Log::Warning(LogTerrainEditor, "\"{Title}\" could not start", MirrorToolMoveTitle);
        return false;
    }

    scope_ = Move(made.Value());
    start_ = state->point;
    return true;
}

bool TerrainMirrorTool::Apply(const editor::EditorViewportGizmoDelta& delta) noexcept {
    const Optional<State> state = Read();
    const Optional<Transform> frame = target_.Frame();
    if (!IsDragging() || !state || !frame) {
        return false;
    }

    const auto moved = frame->TryInverseTransformVector(delta.translation);
    if (!moved) {
        return false;
    }

    // 다른 축은 그대로 둔다. 방식을 바꾸면 그 축의 점이 쓰인다.
    Vec2d point = start_;
    if (TerrainMirror::SplitsX(state->values.operation)) {
        point.x += moved.Value().x;
    } else {
        point.y += moved.Value().y;
    }

    return document_.SetMirrorPoint(point, MirrorToolMoveTitle).IsOk();
}

void TerrainMirrorTool::End() noexcept {
    scope_.Reset();
}

void TerrainMirrorTool::Cancel() noexcept {
    if (scope_ == nullptr) {
        return;
    }

    if (auto cancelled = scope_->Cancel(); !cancelled) {
        Log::Error(LogTerrainEditor, "The mirror point could not be restored: {Error}",
                   ErrorCodeName(cancelled.Error()));
    }

    End();
}

// --- 그리기

Result<void> TerrainMirrorTool::AppendElements(editor::SceneViewElements& elements) const noexcept {
    const Optional<State> state = Read();
    const Optional<Plane> plane = state ? MakePlane(*state) : Optional<Plane>();
    if (!plane) {
        return Result<void>::Success();
    }

    const IntRect& extent = plane->extent;
    TerrainMirrorPreview::Desc desc;
    desc.frame = plane->frame;
    desc.splitsX = plane->splitsX;
    desc.line = plane->splitsX ? plane->center.x : plane->center.y;
    desc.from = plane->splitsX ? extent.min.y : extent.min.x;
    desc.to = (plane->splitsX ? extent.max.y : extent.max.x) - 1;
    desc.ground = plane->center.z;
    return TerrainMirrorPreview::Append(desc, elements);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

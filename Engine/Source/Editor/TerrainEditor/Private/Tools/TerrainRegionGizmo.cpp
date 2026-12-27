// 영역 상자의 gizmo(Docs/Design/Terrain 8.9.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainRegionGizmo.h"
#include "TerrainRegionPreview.h"
#include "TerrainToolTarget.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorViewport/EditorViewportGizmoDrag.h>
#include <EditorViewport/EditorViewportNavigation.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/Tools/TerrainToolDocument.h>
#include <TerrainTools/Region/TerrainRegionFrame.h>
#include <TerrainTools/Region/TerrainRegionPlacement.h>
#include <TerrainTools/World/TerrainBrushSpace.h>

namespace rocks {

namespace {

// 도구 설정의 undo 메뉴에 보이는 이름이다.
constexpr StringView RegionGizmoTitle("Change Region Gizmo");

Optional<TerrainBrushSpace> RegionGizmoSpace(const TerrainToolTarget& target) noexcept {
    TerrainWorldSubsystem* subsystem = target.Subsystem();
    return subsystem != nullptr ? TerrainBrushSpace::Of(*subsystem, target.TerrainGuid())
                                : Optional<TerrainBrushSpace>();
}

// 상자 X축의 World 방향이다. 지형 scale의 부호를 담는다.
Vec3d RegionGizmoAxisX(const TerrainRegionFrame& frame, const Transform& toWorld) noexcept {
    return toWorld.TransformVector(Vec3d(frame.axisX.x, frame.axisX.y, 0.0))
        .NormalizedOr(Quatd(toWorld.rotation).GetAxisX());
}

// 0에 가까운 크기를 부호를 지켜 최소로 막는다. 0이 되면 다시 키울 수 없다.
double RegionGizmoSize(double size) noexcept {
    constexpr double Least = TerrainRegionToolState::MinSize;
    return math::Abs(size) >= Least ? size : (size < 0.0 ? -Least : Least);
}

} // namespace

TerrainRegionGizmo::TerrainRegionGizmo(TerrainToolDocument& document,
                                       TerrainToolTarget& target) noexcept
    : document_(document), target_(target) {
}

TerrainRegionGizmo::~TerrainRegionGizmo() = default;

Optional<TerrainRegionBox> TerrainRegionGizmo::Snapped(const TerrainRegionBox& box,
                                                       TerrainRegionSnap snap) const noexcept {
    if (snap == TerrainRegionSnap::None) {
        return box;
    }

    const Optional<TerrainBrushSpace> space = RegionGizmoSpace(target_);
    if (!space) {
        return {};
    }

    const auto snapped = TerrainRegionPlacement::Snap(
        box, *space, snap == TerrainRegionSnap::Component ? space->quads : 1);
    return snapped ? Optional<TerrainRegionBox>(snapped.Value()) : Optional<TerrainRegionBox>();
}

Optional<editor::EditorViewportGizmoFrame>
TerrainRegionGizmo::Frame(editor::EditorViewportGizmoSpace space) noexcept {
    (void)space;
    const Optional<TerrainRegionToolState> state = TerrainRegionToolState::Read(document_);
    const Optional<TerrainBrushSpace> terrain =
        state && state->isPlaced ? RegionGizmoSpace(target_) : Optional<TerrainBrushSpace>();
    if (!terrain) {
        return {};
    }

    const auto framed = TerrainRegionFrame::Of(state->box, *terrain);
    if (!framed) {
        return {};
    }

    const TerrainRegionFrame& box = framed.Value();
    editor::EditorViewportGizmoFrame frame;
    frame.origin =
        terrain->toWorld.TransformPoint(Vec3d(box.center.x, box.center.y, box.ToLocalHeight(1.0)));
    frame.axisX = RegionGizmoAxisX(box, terrain->toWorld);
    frame.axisZ = Quatd(terrain->toWorld.rotation).GetAxisZ();
    frame.axisY = Cross(frame.axisZ, frame.axisX);
    return frame;
}

bool TerrainRegionGizmo::AllowsPart(editor::EditorViewportGizmoPart part) const noexcept {
    return part != editor::EditorViewportGizmoPart::RotateX &&
           part != editor::EditorViewportGizmoPart::RotateY &&
           part != editor::EditorViewportGizmoPart::RotateScreen &&
           part != editor::EditorViewportGizmoPart::RotateArcball;
}

bool TerrainRegionGizmo::Begin(editor::EditorViewportGizmoPart part,
                               const editor::EditorViewportModifiers& modifiers) noexcept {
    (void)part;
    (void)modifiers;
    const Optional<TerrainRegionToolState> state =
        IsDragging() ? Optional<TerrainRegionToolState>() : TerrainRegionToolState::Read(document_);
    if (!state || !state->isPlaced) {
        return false;
    }

    auto made = UniquePtr<editor::TransactionScope>::TryMake(TerrainAllocator(),
                                                             document_.History(), RegionGizmoTitle);
    if (!made || !made.Value()->IsOpen()) {
        Log::Warning(LogTerrainEditor, "\"{Title}\" could not start", RegionGizmoTitle);
        return false;
    }

    scope_ = Move(made.Value());
    start_ = state->box;
    return true;
}

bool TerrainRegionGizmo::Apply(const editor::EditorViewportGizmoDelta& delta) noexcept {
    const Optional<TerrainRegionToolState> state =
        IsDragging() ? TerrainRegionToolState::Read(document_) : Optional<TerrainRegionToolState>();
    const Optional<TerrainBrushSpace> space =
        state ? RegionGizmoSpace(target_) : Optional<TerrainBrushSpace>();
    if (!space) {
        return false;
    }

    TerrainRegionBox box = start_;
    box.location = start_.location + delta.translation;
    // 천장을 잡아도 바닥의 가운데가 제자리다. 높이는 뒤집지 않는다.
    box.size.x = RegionGizmoSize(start_.size.x * delta.scale.x);
    box.size.y = RegionGizmoSize(start_.size.y * delta.scale.y);
    box.size.z =
        math::Max(math::Abs(start_.size.z * delta.scale.z), TerrainRegionToolState::MinSize);
    if (!(delta.rotation == Quatd::Identity())) {
        const auto framed = TerrainRegionFrame::Of(start_, *space);
        if (!framed) {
            return false;
        }

        // 돌린 축을 정점 좌표로 되돌려 잰다. scale이 음수인 지형에서도 화면의 회전을 따른다.
        const auto axis = space->toWorld.TryInverseTransformVector(
            delta.rotation.RotateVector(RegionGizmoAxisX(framed.Value(), space->toWorld)));
        if (!axis) {
            return false;
        }

        box.yaw = math::RadiansToDegrees(math::Atan2(axis.Value().y, axis.Value().x));
    }

    const Optional<TerrainRegionBox> snapped = Snapped(box, state->values.snap);
    return snapped && document_.SetRegionBox(*snapped, RegionGizmoTitle).IsOk();
}

void TerrainRegionGizmo::End() noexcept {
    scope_.Reset();
}

void TerrainRegionGizmo::Cancel() noexcept {
    if (scope_ == nullptr) {
        return;
    }

    if (auto cancelled = scope_->Cancel(); !cancelled) {
        Log::Error(LogTerrainEditor, "The region gizmo could not be restored: {Error}",
                   ErrorCodeName(cancelled.Error()));
    }

    End();
}

Result<void>
TerrainRegionGizmo::AppendElements(const TerrainRegionClip* clip,
                                   editor::SceneViewElements& elements) const noexcept {
    const Optional<TerrainRegionToolState> state = TerrainRegionToolState::Read(document_);
    const Optional<TerrainBrushSpace> space =
        state && state->isPlaced ? RegionGizmoSpace(target_) : Optional<TerrainBrushSpace>();
    if (!space) {
        return Result<void>::Success();
    }

    const auto frame = TerrainRegionFrame::Of(state->box, *space);
    if (!frame) {
        return Result<void>::Success();
    }

    return TerrainRegionPreview::Append({.frame = frame.Value(),
                                         .toWorld = space->toWorld,
                                         .clip = clip,
                                         .heights = state->heights},
                                        elements);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

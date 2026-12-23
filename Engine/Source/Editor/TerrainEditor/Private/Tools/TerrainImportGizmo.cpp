// 가져올 높이 파일을 놓는 도구(Docs/Design/Terrain 8.9.8절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainImportGizmo.h"
#include "TerrainPreviewColors.h"
#include "TerrainPreviewGrid.h"
#include "TerrainPreviewLines.h"
#include "TerrainToolTarget.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorViewport/EditorViewportGizmoDrag.h>
#include <EditorViewport/EditorViewportNavigation.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/Tools/TerrainToolDocument.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TerrainTools/Files/TerrainFileSize.h>
#include <TerrainTools/World/TerrainBrushSpace.h>

namespace rocks {

namespace {

constexpr StringView ImportGizmoTitle("Move Import Position");

// 지형의 component 칸들이다. 할당에 실패하면 Warning을 남기고 거짓이다.
bool ReadComponentKeys(const TerrainInfo& info, Array<IntVec2>& keys) noexcept {
    Array<ObjectHandle> components(TerrainAllocator());
    auto listed = info.ComponentsInRowMajorOrder(components);
    if (listed) {
        listed = keys.TryReserve(components.Size());
    }

    for (usize index = 0; listed && index < components.Size(); ++index) {
        if (const Optional<IntVec2> key = info.ComponentKey(components[index])) {
            listed = keys.TryPushBack(*key);
        }
    }

    if (!listed) {
        Log::Warning(LogTerrainEditor, "The terrain components could not be listed: {Error}",
                     ErrorCodeName(listed.Error()));
    }

    return listed.IsOk();
}

// key 칸의 component가 가진 정점의 사각형(max는 들지 않는다)이다.
IntRect ComponentVertices(IntVec2 key, int32 quads) noexcept {
    const IntVec2 min(key.x * quads, key.y * quads);
    return IntRect(min, IntVec2(min.x + quads + 1, min.y + quads + 1));
}

bool CoversComponent(const IntRect& covered, IntVec2 key, int32 quads) noexcept {
    const IntRect vertices = ComponentVertices(key, quads);
    return vertices.min.x >= covered.min.x && vertices.min.y >= covered.min.y &&
           vertices.max.x <= covered.max.x && vertices.max.y <= covered.max.y;
}

// covered 밖으로 나온 component의 테두리를 긋는다. 이웃한 둘이 함께 쓰는 변은 한 번만 긋는다.
Result<void> AddOutsideComponents(const TerrainBrushSpace& space, const IntRect& covered,
                                  TerrainPreviewLines& lines) noexcept {
    Array<IntVec2> keys(TerrainAllocator());
    if (!ReadComponentKeys(*space.info, keys)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const auto isOutside = [&](IntVec2 key) noexcept {
        return !space.info->FindComponent(key).IsNull() &&
               !CoversComponent(covered, key, space.quads);
    };
    for (const IntVec2& key : keys) {
        if (CoversComponent(covered, key, space.quads)) {
            continue;
        }

        const double left = static_cast<double>(key.x) * space.quads;
        const double top = static_cast<double>(key.y) * space.quads;
        const double right = left + space.quads;
        const double bottom = top + space.quads;
        lines.Add(true, top, left, right, TerrainPreviewColors::Outside);
        lines.Add(false, left, top, bottom, TerrainPreviewColors::Outside);
        if (!isOutside(IntVec2(key.x, key.y + 1))) {
            lines.Add(true, bottom, left, right, TerrainPreviewColors::Outside);
        }

        if (!isOutside(IntVec2(key.x + 1, key.y))) {
            lines.Add(false, right, top, bottom, TerrainPreviewColors::Outside);
        }
    }

    return Result<void>::Success();
}

} // namespace

TerrainImportGizmo::TerrainImportGizmo(TerrainToolDocument& document,
                                       TerrainToolTarget& target) noexcept
    : document_(document), target_(target) {
}

TerrainImportGizmo::~TerrainImportGizmo() = default;

// --- 자리

Optional<TerrainImportGizmo::State> TerrainImportGizmo::Read() const noexcept {
    auto borrow = document_.Read();
    if (!borrow) {
        return {};
    }

    auto settings = borrow.Value().Get();
    if (!settings) {
        return {};
    }

    constexpr int32 Max = TerrainToolSettings::MaxImportOffset;
    const IntVec2& position = settings.Value()->importPosition;
    return State{.transform = settings.Value()->importTransform,
                 .position = IntVec2(math::Clamp(position.x, -Max, Max),
                                     math::Clamp(position.y, -Max, Max))};
}

Optional<TerrainBrushSpace> TerrainImportGizmo::Space() const noexcept {
    TerrainWorldSubsystem* subsystem = target_.Subsystem();
    return subsystem != nullptr ? TerrainBrushSpace::Of(*subsystem, target_.TerrainGuid())
                                : Optional<TerrainBrushSpace>();
}

Optional<TerrainImportPlacement> TerrainImportGizmo::Placement() const noexcept {
    const Optional<State> state = Read();
    const Optional<TerrainBrushSpace> space = state ? Space() : Optional<TerrainBrushSpace>();
    if (!space) {
        return {};
    }

    TerrainImportPlacement placement;
    placement.transform = state->transform;
    placement.position = space->extent.min + state->position;
    return placement;
}

bool TerrainImportGizmo::Touches(const TerrainFileSize& size) const noexcept {
    const Optional<TerrainImportPlacement> placement = Placement();
    const Optional<TerrainBrushSpace> space = placement ? Space() : Optional<TerrainBrushSpace>();
    if (!space) {
        return false;
    }

    // Original이 아니면 지형 전체를 바꾼다. component는 하나 이상 있다.
    if (placement->transform != TerrainImportTransform::Original) {
        return true;
    }

    const IntRect target = placement->TargetRect(size, space->extent);
    Array<IntVec2> keys(TerrainAllocator());
    if (target.IsEmpty() || !ReadComponentKeys(*space->info, keys)) {
        return false;
    }

    for (const IntVec2& key : keys) {
        if (target.Overlaps(ComponentVertices(key, space->quads))) {
            return true;
        }
    }

    return false;
}

// --- gizmo

Optional<editor::EditorViewportGizmoFrame>
TerrainImportGizmo::Frame(editor::EditorViewportGizmoSpace space) noexcept {
    (void)space;
    const Optional<TerrainImportPlacement> placement = Placement();
    const Optional<Transform> frame =
        placement && placement->transform != TerrainImportTransform::Resample
            ? target_.Frame()
            : Optional<Transform>();
    if (!frame) {
        return {};
    }

    // 지형 밖이면 높이는 0이다.
    const Optional<float> height =
        target_.Subsystem()->SampleHeight(target_.TerrainGuid(), placement->position);
    const Quatd rotation(frame->rotation);
    editor::EditorViewportGizmoFrame gizmo;
    gizmo.origin = frame->TransformPoint(
        Vec3d(placement->position.x, placement->position.y, height ? *height : 0.0f));
    gizmo.axisX = rotation.GetAxisX();
    gizmo.axisY = rotation.GetAxisY();
    gizmo.axisZ = rotation.GetAxisZ();
    return gizmo;
}

editor::EditorViewportGizmoMode
TerrainImportGizmo::ModeFor(editor::EditorViewportGizmoMode mode) const noexcept {
    return mode == editor::EditorViewportGizmoMode::Select
               ? mode
               : editor::EditorViewportGizmoMode::Translate;
}

bool TerrainImportGizmo::AllowsPart(editor::EditorViewportGizmoPart part) const noexcept {
    return part == editor::EditorViewportGizmoPart::TranslateX ||
           part == editor::EditorViewportGizmoPart::TranslateY ||
           part == editor::EditorViewportGizmoPart::TranslateXY;
}

bool TerrainImportGizmo::Begin(editor::EditorViewportGizmoPart part,
                               const editor::EditorViewportModifiers& modifiers) noexcept {
    (void)part;
    (void)modifiers;
    const Optional<State> state = IsDragging() ? Optional<State>() : Read();
    if (!state || state->transform == TerrainImportTransform::Resample) {
        return false;
    }

    auto made = UniquePtr<editor::TransactionScope>::TryMake(TerrainAllocator(),
                                                             document_.History(), ImportGizmoTitle);
    if (!made || !made.Value()->IsOpen()) {
        Log::Warning(LogTerrainEditor, "\"{Title}\" could not start", ImportGizmoTitle);
        return false;
    }

    scope_ = Move(made.Value());
    start_ = state->position;
    return true;
}

bool TerrainImportGizmo::Apply(const editor::EditorViewportGizmoDelta& delta) noexcept {
    const Optional<Transform> frame = IsDragging() ? target_.Frame() : Optional<Transform>();
    if (!frame) {
        return false;
    }

    const auto moved = frame->TryInverseTransformVector(delta.translation);
    if (!moved) {
        return false;
    }

    // 정수로 바꾸기 전에 자른다. 먼 자리를 끌어도 넘치지 않는다.
    constexpr double Max = 2.0 * TerrainToolSettings::MaxImportOffset;
    const Vec3d& vertices = moved.Value();
    if (!math::IsFinite(vertices.x) || !math::IsFinite(vertices.y)) {
        return false;
    }

    const IntVec2 offset(math::RoundToInt32(math::Clamp(vertices.x, -Max, Max)),
                         math::RoundToInt32(math::Clamp(vertices.y, -Max, Max)));
    return document_.SetImportPosition(start_ + offset, ImportGizmoTitle).IsOk();
}

void TerrainImportGizmo::End() noexcept {
    scope_.Reset();
}

void TerrainImportGizmo::Cancel() noexcept {
    if (scope_ == nullptr) {
        return;
    }

    if (auto cancelled = scope_->Cancel(); !cancelled) {
        Log::Error(LogTerrainEditor, "The import position could not be restored: {Error}",
                   ErrorCodeName(cancelled.Error()));
    }

    End();
}

// --- 그리기

Result<void>
TerrainImportGizmo::AppendElements(const TerrainFileSize& size,
                                   editor::SceneViewElements& elements) const noexcept {
    const Optional<TerrainImportPlacement> placement = Placement();
    const Optional<TerrainBrushSpace> space = placement ? Space() : Optional<TerrainBrushSpace>();
    if (!space || size.width < 1 || size.height < 1) {
        return Result<void>::Success();
    }

    // Resample이면 파일이 지형 전체로 늘어난다.
    const IntVec2 min = placement->position;
    const IntRect covered = placement->transform == TerrainImportTransform::Resample
                                ? space->extent
                                : IntRect(min, min + IntVec2(size.width, size.height));
    TerrainPreviewLines lines(space->toWorld, elements);
    if (auto added = AddOutsideComponents(*space, covered, lines); !added) {
        return added;
    }

    // max는 마지막 정점의 다음이다.
    lines.AddGrid({.min = Vec2d(covered.min.x, covered.min.y),
                   .max = Vec2d(covered.max.x - 1, covered.max.y - 1),
                   .sectionQuads = space->info->SubsectionSizeQuads(),
                   .sections = space->info->NumSubsections()});
    return lines.TakeStatus();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

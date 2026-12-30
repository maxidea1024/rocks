// 새 지형의 자리를 정하는 도구(Docs/Design/Terrain 7.9.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainNewPreview.h"
#include "TerrainNewTool.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Shapes.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorViewport/EditorViewportGizmoDrag.h>
#include <EditorViewport/EditorViewportNavigation.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainEditor/Tools/TerrainToolDocument.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>

namespace rocks {

namespace {

constexpr StringView NewToolResizeTitle("Resize New Terrain");
constexpr StringView NewToolMoveTitle("Move New Terrain");
constexpr StringView NewToolRotateTitle("Rotate New Terrain");
constexpr StringView NewToolScaleTitle("Scale New Terrain");
// 이보다 평면과 나란한 ray는 자리를 정하지 못한다(방향의 z 성분).
constexpr double NewToolParallelRay = 1e-6;

// 한 축에서 at 자리가 잡는 변이다. half는 반 폭, tolerance는 변 밖 여유다(component 단위).
// isInside는 이 축에서 미리보기 안(여유 포함)인지다.
int32 GrabSide(double at, double half, double tolerance, bool& isInside) noexcept {
    isInside = math::Abs(at) <= half + tolerance;
    // 멀리서 봐 1/3칸이 몇 픽셀도 안 되면 안쪽도 밖만큼 넓힌다. 가운데는 남긴다.
    const double inner =
        math::Min(math::Max(TerrainNewPreview::CornerLength, tolerance), half * 0.5);
    if (math::Abs(at) < half - inner) {
        return 0;
    }

    return at < 0.0 ? -1 : 1;
}

// side 쪽 변을 at으로 끈 뒤의 component 수다. 반대쪽 변은 제자리다.
int32 DraggedCount(int32 side, double at, int32 count, int32 most) noexcept {
    if (side == 0) {
        return count;
    }

    const double wanted = math::Floor(side * at + 0.5 * count + 0.5);
    return static_cast<int32>(math::Clamp(wanted, 1.0, static_cast<double>(most)));
}

} // namespace

TerrainNewTool::TerrainNewTool(TerrainToolDocument& document) noexcept : document_(document) {
}

TerrainNewTool::~TerrainNewTool() = default;

Optional<TerrainNewTool::State> TerrainNewTool::Read() const noexcept {
    auto borrow = document_.Read();
    if (!borrow) {
        return {};
    }

    auto settings = borrow.Value().Get();
    if (!settings) {
        return {};
    }

    const TerrainToolSettings& values = *settings.Value();
    const int32 quads = values.Sizing().ComponentSizeQuads();
    return State{.placement = {.componentCount = values.componentCount,
                               .location = values.location,
                               .rotation = values.rotation,
                               .scale = values.scale},
                 .componentQuads = quads < 1 ? 1 : quads};
}

Optional<Vec2d> TerrainNewTool::HitPlane(const State& state,
                                         const editor::EditorViewportProjection& projection,
                                         const Vec2d& pixel) noexcept {
    const Ray<double> ray = projection.PixelToRay(pixel);
    if (!ray.IsValid() || math::Abs(ray.direction.z) < NewToolParallelRay) {
        return {};
    }

    const double distance = (state.placement.location.z - ray.origin.z) / ray.direction.z;
    if (distance < 0.0) {
        return {};
    }

    const auto local =
        TerrainNewPreview::Frame(state.placement).TryInverseTransformPoint(ray.PointAt(distance));
    if (!local) {
        return {};
    }

    return Vec2d(local.Value().x / state.componentQuads, local.Value().y / state.componentQuads);
}

TerrainNewTool::Grab TerrainNewTool::FindGrab(const editor::EditorViewportProjection& projection,
                                              const Vec2d& pixel) const noexcept {
    const Optional<State> state = Read();
    const Optional<Vec2d> at = state ? HitPlane(*state, projection, pixel) : Optional<Vec2d>();
    if (!at) {
        return {};
    }

    const TerrainNewPlacement& placement = state->placement;
    const Vec3d world = TerrainNewPreview::Frame(placement).TransformPoint(
        Vec3d(at->x * state->componentQuads, at->y * state->componentQuads, 0.0));
    const double reach = GrabPixels * projection.WorldPerPixel(world) / state->componentQuads;
    bool isInsideX = false;
    bool isInsideY = false;
    const Grab grab{.x = GrabSide(at->x, 0.5 * placement.componentCount.x,
                                  reach / math::Abs(placement.scale.x), isInsideX),
                    .y = GrabSide(at->y, 0.5 * placement.componentCount.y,
                                  reach / math::Abs(placement.scale.y), isInsideY)};
    return isInsideX && isInsideY ? grab : Grab{};
}

bool TerrainNewTool::BeginDrag(StringView title) noexcept {
    const Optional<State> state = Read();
    if (!state || IsDragging()) {
        return false;
    }

    auto made = UniquePtr<editor::TransactionScope>::TryMake(TerrainAllocator(),
                                                             document_.History(), title);
    if (!made || !made.Value()->IsOpen()) {
        Log::Warning(LogTerrainEditor, "\"{Title}\" could not start", title);
        return false;
    }

    scope_ = Move(made.Value());
    start_ = *state;
    return true;
}

bool TerrainNewTool::Press(const editor::EditorViewportProjection& projection,
                           const Vec2d& pixel) noexcept {
    const Grab grab = FindGrab(projection, pixel);
    if (grab.IsNone() || !BeginDrag(NewToolResizeTitle)) {
        return false;
    }

    grab_ = grab;
    const IntVec2 count = start_.placement.componentCount;
    const Optional<Vec2d> at = HitPlane(start_, projection, pixel);
    grabOffset_ = at ? *at - Vec2d(0.5 * grab.x * count.x, 0.5 * grab.y * count.y) : Vec2d();
    return true;
}

void TerrainNewTool::Drag(const editor::EditorViewportProjection& projection,
                          const Vec2d& pixel) noexcept {
    if (!IsDragging() || grab_.IsNone()) {
        return;
    }

    // 시작한 자리에서 다시 셈한다. 걸음마다 쌓지 않아 끝에서 잘려도 포인터와 어긋나지 않는다.
    const Optional<Vec2d> at = HitPlane(start_, projection, pixel);
    if (!at) {
        return;
    }

    const IntVec2 count = start_.placement.componentCount;
    const int32 most = TerrainSizing::MaxComponentCount(start_.componentQuads);
    TerrainNewPlacement placement = start_.placement;
    const Vec2d edge = *at - grabOffset_;
    placement.componentCount = IntVec2(DraggedCount(grab_.x, edge.x, count.x, most),
                                       DraggedCount(grab_.y, edge.y, count.y, most));
    const double half = 0.5 * start_.componentQuads;
    placement.location =
        TerrainNewPreview::Frame(start_.placement)
            .TransformPoint(Vec3d(half * grab_.x * (placement.componentCount.x - count.x),
                                  half * grab_.y * (placement.componentCount.y - count.y), 0.0));
    (void)document_.SetPlacement(placement);
}

void TerrainNewTool::Release() noexcept {
    scope_.Reset();
    grab_ = {};
}

Result<void> TerrainNewTool::AppendElements(const editor::EditorViewportProjection& projection,
                                            bool hasRegions,
                                            editor::SceneViewElements& elements) const noexcept {
    auto borrow = document_.Read();
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    auto settings = borrow.Value().Get();
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    const TerrainToolSettings& values = *settings.Value();
    return TerrainNewPreview::Append({.componentCount = values.componentCount,
                                      .location = values.location,
                                      .rotation = values.rotation,
                                      .scale = values.scale},
                                     values.Sizing(), hasRegions ? values.newRegionGridSize : 0,
                                     projection, elements);
}

Optional<editor::EditorViewportGizmoFrame>
TerrainNewTool::Frame(editor::EditorViewportGizmoSpace space) noexcept {
    const Optional<State> state = Read();
    if (!state) {
        return {};
    }

    editor::EditorViewportGizmoFrame frame;
    frame.origin = state->placement.location;
    if (space != editor::EditorViewportGizmoSpace::World) {
        const Quatd rotation = Rotator<double>(0.0, state->placement.rotation, 0.0).ToQuaternion();
        frame.axisX = rotation.GetAxisX();
        frame.axisY = rotation.GetAxisY();
        frame.axisZ = rotation.GetAxisZ();
    }

    return frame;
}

bool TerrainNewTool::AllowsPart(editor::EditorViewportGizmoPart part) const noexcept {
    using Part = editor::EditorViewportGizmoPart;
    switch (part) {
    case Part::RotateX:
    case Part::RotateY:
    case Part::RotateScreen:
    case Part::RotateArcball:
        return false;
    default:
        return true;
    }
}

bool TerrainNewTool::Begin(editor::EditorViewportGizmoPart part,
                           const editor::EditorViewportModifiers& modifiers) noexcept {
    (void)modifiers;
    using Part = editor::EditorViewportGizmoPart;
    if (part == Part::RotateZ) {
        return BeginDrag(NewToolRotateTitle);
    }

    return BeginDrag(part >= Part::ScaleX ? NewToolScaleTitle : NewToolMoveTitle);
}

bool TerrainNewTool::Apply(const editor::EditorViewportGizmoDelta& delta) noexcept {
    if (!IsDragging()) {
        return false;
    }

    const auto turned = Rotator<double>::TryFromQuaternion(delta.rotation);
    if (!turned) {
        return true; // 이 걸음만 건너뛴다
    }

    TerrainNewPlacement placement = start_.placement;
    placement.location = placement.location + delta.translation;
    if (turned.Value().yaw != 0.0) {
        placement.rotation =
            Rotator<double>::NormalizeAxis(placement.rotation + turned.Value().yaw);
    }

    // X와 Y는 같은 크기다. 더 많이 끈 쪽을 따른다.
    const double across = math::Abs(delta.scale.x - 1.0) > math::Abs(delta.scale.y - 1.0)
                              ? delta.scale.x
                              : delta.scale.y;
    placement.scale = Vec3d(placement.scale.x * across, placement.scale.y * across,
                            placement.scale.z * delta.scale.z);
    if (placement.scale.x == 0.0 || placement.scale.y == 0.0 || placement.scale.z == 0.0) {
        return true; // 원점을 지나는 걸음이다. 0 크기는 쓰지 않는다
    }

    return document_.SetPlacement(placement).IsOk();
}

void TerrainNewTool::End() noexcept {
    Release();
}

void TerrainNewTool::Cancel() noexcept {
    if (scope_ != nullptr) {
        if (auto cancelled = scope_->Cancel(); !cancelled) {
            Log::Error(LogTerrainEditor, "The new terrain placement could not be restored: {Error}",
                       ErrorCodeName(cancelled.Error()));
        }
    }

    Release();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

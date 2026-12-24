// 새 지형 미리보기의 선(Docs/Design/Terrain 7.9.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainNewPreview.h"
#include "TerrainPreviewColors.h"
#include "TerrainPreviewGrid.h"
#include "TerrainPreviewLines.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector2.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorViewportProjection.h>

namespace rocks {

namespace {

// quad 한 칸이 화면에서 이보다 커야 quad 선을 그린다(물리 픽셀).
constexpr double NewPreviewQuadPixels = 4.0;
// 픽셀당 길이를 재는 눈 앞 거리(cm)다.
constexpr double NewPreviewProbeDistance = 100.0;

// quad 선을 그릴 원이다(quad 좌표). 반경이 0이면 그리지 않는다.
struct NewPreviewQuadArea {
    double centerX = 0.0;
    double centerY = 0.0;
    double radiusX = 0.0;
    double radiusY = 0.0;
};

NewPreviewQuadArea FindQuadArea(const TerrainNewPlacement& placement, const Transform& frame,
                                const editor::EditorViewportProjection& projection) noexcept {
    NewPreviewQuadArea area;
    const double sizeX = math::Abs(placement.scale.x);
    const double sizeY = math::Abs(placement.scale.y);
    const double quad = sizeX < sizeY ? sizeX : sizeY;
    const Vec3d& eye = projection.ViewLocation();
    const double probed =
        projection.WorldPerPixel(eye + projection.Axes().forward * NewPreviewProbeDistance);
    if (!(quad > 0.0) || !(probed > 0.0)) {
        return area;
    }

    // 이 거리 안의 quad가 정한 픽셀보다 크다. 원근은 눈에서의 거리에 비례하고, 직교는 화면이 보는
    // 범위다.
    double reach = 0.0;
    if (projection.IsPerspective()) {
        const double height = eye.z - placement.location.z;
        const double distance = quad * NewPreviewProbeDistance / (NewPreviewQuadPixels * probed);
        const double squared = distance * distance - height * height;
        reach = squared > 0.0 ? math::Sqrt(squared) : 0.0;
    } else if (quad / probed > NewPreviewQuadPixels) {
        const double width = projection.PixelSize().x;
        const double height = projection.PixelSize().y;
        reach = probed * math::Sqrt(width * width + height * height) / 2.0;
    }

    const auto local = frame.TryInverseTransformPoint(eye);
    if (!(reach > 0.0) || !local) {
        return area;
    }

    area.centerX = local.Value().x;
    area.centerY = local.Value().y;
    area.radiusX = reach / sizeX;
    area.radiusY = reach / sizeY;
    return area;
}

// 한 축과 나란한 quad 선을 원 안에서만 긋는다. section 경계의 선은 뒤에 다른 색으로 긋는다. quad
// 선은 장면에 가려지고 나머지는 위에 그린다(UE LandscapeEdModeComponentTools.cpp의 SDPG_World와
// SDPG_Foreground).
void AddQuadLines(TerrainPreviewLines& lines, bool isAlongX, double halfAlong, double halfAcross,
                  int32 sectionQuads, const NewPreviewQuadArea& area) noexcept {
    const double centerAlong = isAlongX ? area.centerX : area.centerY;
    const double centerAcross = isAlongX ? area.centerY : area.centerX;
    const double radiusAlong = isAlongX ? area.radiusX : area.radiusY;
    const double radiusAcross = isAlongX ? area.radiusY : area.radiusX;
    if (!(radiusAcross > 0.0) || !(radiusAlong > 0.0)) {
        return;
    }

    const double low = math::Max(-halfAcross, centerAcross - radiusAcross) + halfAcross;
    const double high = math::Min(halfAcross, centerAcross + radiusAcross) + halfAcross;
    for (double index = math::Ceil(low); index <= high; index += 1.0) {
        if (static_cast<int64>(index) % sectionQuads == 0) {
            continue;
        }

        const double across = index - halfAcross;
        const double offset = (across - centerAcross) / radiusAcross;
        const double chord = radiusAlong * math::Sqrt(math::Max(0.0, 1.0 - offset * offset));
        lines.Add(isAlongX, across, math::Max(-halfAlong, centerAlong - chord),
                  math::Min(halfAlong, centerAlong + chord), TerrainPreviewColors::Quad,
                  render::RenderDepthGroup::World);
    }
}

} // namespace

Transform TerrainNewPreview::Frame(const TerrainNewPlacement& placement) noexcept {
    return Transform(Rotator<double>(0.0, placement.rotation, 0.0).ToQuaternion(),
                     placement.location, placement.scale);
}

Result<void> TerrainNewPreview::Append(const TerrainNewPlacement& placement,
                                       const TerrainSizing& sizing, int32 gridSize,
                                       const editor::EditorViewportProjection& projection,
                                       editor::SceneViewElements& elements) noexcept {
    const int32 sections = sizing.numSubsections;
    const int32 quads = sizing.subsectionSizeQuads;
    if (sections < 1 || quads < 1 || placement.componentCount.x < 1 ||
        placement.componentCount.y < 1) {
        return Result<void>::Success();
    }

    const Transform frame = Frame(placement);
    const double halfX = 0.5 * placement.componentCount.x * sections * quads;
    const double halfY = 0.5 * placement.componentCount.y * sections * quads;
    const NewPreviewQuadArea area = FindQuadArea(placement, frame, projection);
    TerrainPreviewLines lines(frame, elements);
    AddQuadLines(lines, true, halfX, halfY, quads, area);
    AddQuadLines(lines, false, halfY, halfX, quads, area);
    lines.AddGrid({.min = Vec2d(-halfX, -halfY),
                   .max = Vec2d(halfX, halfY),
                   .sectionQuads = quads,
                   .sections = sections,
                   .regionComponents = gridSize});
    return lines.TakeStatus();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

// Flatten 목표 높이의 격자(Docs/Design/Terrain 8.9.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainFlattenPreview.h"

#include <Core/Math/MathUtility.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <Terrain/TerrainHeightCodec.h>

namespace rocks {

namespace {

constexpr uint32 FlattenPreviewColor = render::RenderSimpleColor(64, 160, 255);
// 평평하게 만든 지형과 겹쳐 깜박이지 않게 내리는 높이다(높이 단계 — UE
// ConvertFlattenTargetToLocalZ).
constexpr double FlattenPreviewDrop = 0.1;
// 칸이 이보다 커지지 않는다. 지형 하나의 한 변보다 크다.
constexpr double FlattenPreviewMaxCell = 65536.0;

double FlattenPreviewRound(double value) noexcept {
    return math::Floor(value + 0.5);
}

} // namespace

double TerrainFlattenPreview::CellSize(double brushRadius) noexcept {
    double cell = 1.0;
    while (cell * HalfCells < brushRadius && cell < FlattenPreviewMaxCell) {
        cell *= 2.0;
    }

    return cell;
}

Result<void> TerrainFlattenPreview::Append(const Desc& desc,
                                           editor::SceneViewElements& elements) noexcept {
    const double scaleZ = desc.frame.scale.z;
    if (scaleZ == 0.0) {
        return Result<void>::Success();
    }

    constexpr double StepsPerUnit = TerrainHeightCodec::InverseHeightScale;
    const double local = (desc.height - desc.frame.translation.z) / scaleZ;
    const double z =
        (FlattenPreviewRound(local * StepsPerUnit) - FlattenPreviewDrop) / StepsPerUnit;
    const Vec2d center(FlattenPreviewRound(desc.center.x), FlattenPreviewRound(desc.center.y));
    const double cell = CellSize(desc.brushRadius);
    const double reach = cell * HalfCells;
    if (auto reserved = elements.Reserve(render::RenderDepthGroup::World, LineCount); !reserved) {
        return reserved;
    }

    const auto add = [&](const Vec2d& from, const Vec2d& to) noexcept {
        return elements.AddLine(render::RenderDepthGroup::World,
                                {desc.frame.TransformPoint(Vec3d(from.x, from.y, z)),
                                 desc.frame.TransformPoint(Vec3d(to.x, to.y, z)),
                                 FlattenPreviewColor});
    };
    for (int32 index = -HalfCells; index <= HalfCells; ++index) {
        const double across = cell * index;
        auto added = add(Vec2d(center.x - reach, center.y + across),
                         Vec2d(center.x + reach, center.y + across));
        if (added) {
            added = add(Vec2d(center.x + across, center.y - reach),
                        Vec2d(center.x + across, center.y + reach));
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

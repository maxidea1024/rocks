// Mirror 도구의 평면(Docs/Design/Terrain 8.9.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainMirrorPreview.h"

#include <Core/Math/MathUtility.h>
#include <EditorFramework/Rendering/SceneViewElements.h>

namespace rocks {

namespace {

constexpr uint32 MirrorPreviewBorder = render::RenderSimpleColor(0, 255, 0);
constexpr uint32 MirrorPreviewGrid = render::RenderSimpleColor(0, 128, 0);

// length를 CellQuads 칸으로 나눈 수를 least와 MaxCells 사이로 자른다.
int32 MirrorPreviewCells(double length, int32 least) noexcept {
    const double cells = math::Floor(length / TerrainMirrorPreview::CellQuads + 0.5);
    // NaN도 least가 된다.
    if (!(cells > static_cast<double>(least))) {
        return least;
    }

    return static_cast<int32>(
        math::Min(cells, static_cast<double>(TerrainMirrorPreview::MaxCells)));
}

} // namespace

int32 TerrainMirrorPreview::Columns(const Desc& desc) noexcept {
    return MirrorPreviewCells(desc.to - desc.from, 1);
}

int32 TerrainMirrorPreview::Rows(const Desc& desc) noexcept {
    const Vec3d& scale = desc.frame.scale;
    const double ratio = scale.x == 0.0 ? 0.0 : math::Abs(scale.z / scale.x);
    // 위와 아래에 같은 수를 둔다.
    const int32 half = MirrorPreviewCells(HalfHeight * ratio, 1);
    return 2 * math::Min(half, MaxCells / 2);
}

Result<void> TerrainMirrorPreview::Append(const Desc& desc,
                                          editor::SceneViewElements& elements) noexcept {
    const int32 columns = Columns(desc);
    const int32 rows = Rows(desc);
    const usize lines = static_cast<usize>(columns) + static_cast<usize>(rows) + 2;
    if (auto reserved = elements.Reserve(render::RenderDepthGroup::World, lines); !reserved) {
        return reserved;
    }

    const double bottom = desc.ground - HalfHeight;
    const double top = desc.ground + HalfHeight;
    const auto point = [&desc](double along, double height) noexcept {
        return desc.frame.TransformPoint(desc.splitsX ? Vec3d(desc.line, along, height)
                                                      : Vec3d(along, desc.line, height));
    };
    const auto add = [&elements](const Vec3d& start, const Vec3d& end, bool isBorder) noexcept {
        return elements.AddLine(render::RenderDepthGroup::World,
                                {start, end, isBorder ? MirrorPreviewBorder : MirrorPreviewGrid});
    };
    for (int32 column = 0; column <= columns; ++column) {
        const double along = math::Lerp(desc.from, desc.to, static_cast<double>(column) / columns);
        const bool isBorder = column == 0 || column == columns;
        if (auto added = add(point(along, bottom), point(along, top), isBorder); !added) {
            return added;
        }
    }

    for (int32 row = 0; row <= rows; ++row) {
        const double height = math::Lerp(bottom, top, static_cast<double>(row) / rows);
        const bool isBorder = row == 0 || row == rows;
        if (auto added = add(point(desc.from, height), point(desc.to, height), isBorder); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

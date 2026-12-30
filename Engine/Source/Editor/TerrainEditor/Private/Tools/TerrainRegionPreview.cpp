// 영역 상자와 붙일 높이의 그림(Docs/Design/Terrain 8.9.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainRegionPreview.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Region/TerrainRegionClip.h>

namespace rocks {

namespace {

constexpr uint32 RegionPreviewEdge = render::RenderSimpleColor(255, 255, 255);
constexpr uint32 RegionPreviewAxisX = render::RenderSimpleColor(255, 0, 0);
constexpr uint32 RegionPreviewAxisY = render::RenderSimpleColor(0, 255, 0);
constexpr int32 RegionPreviewCorners = 4;
constexpr usize RegionPreviewBoxLines = 14;
// 격자 선의 밝기다. 비율이 0에 가까울수록 어둡다.
constexpr float RegionPreviewDark = 48.0f;
constexpr float RegionPreviewBright = 255.0f;

struct RegionPreviewPoint {
    Vec3d world;
    float ratio = 0.0f;
};

int32 RegionPreviewGridCount(int32 samples) noexcept {
    return math::Clamp(samples, 1, TerrainRegionPreview::MaxCells + 1);
}

// count개의 점 가운데 index번째가 놓이는 샘플이다. 첫 점과 끝 점은 첫 샘플과 끝 샘플이다.
int32 RegionPreviewSample(int32 index, int32 count, int32 samples) noexcept {
    if (count <= 1) {
        return (samples - 1) / 2;
    }

    const int64 span = static_cast<int64>(samples - 1);
    return static_cast<int32>((span * index + (count - 1) / 2) / (count - 1));
}

Result<void> AddRegionBox(const TerrainRegionPreview::Desc& desc,
                          editor::SceneViewElements& elements) noexcept {
    if (auto reserved =
            elements.Reserve(render::RenderDepthGroup::Foreground, RegionPreviewBoxLines);
        !reserved) {
        return reserved;
    }

    const auto point = [&desc](double x, double y, double height) noexcept {
        const Vec2d vertex =
            desc.frame.ToVertex(Vec2d(x * desc.frame.size.x, y * desc.frame.size.y));
        return desc.toWorld.TransformPoint(
            Vec3d(vertex.x, vertex.y, desc.frame.ToLocalHeight(height)));
    };
    const auto add = [&elements](const Vec3d& from, const Vec3d& to, uint32 color) noexcept {
        return elements.AddLine(render::RenderDepthGroup::Foreground, {from, to, color});
    };
    constexpr double SideX[RegionPreviewCorners] = {-0.5, 0.5, 0.5, -0.5};
    constexpr double SideY[RegionPreviewCorners] = {-0.5, -0.5, 0.5, 0.5};
    auto added = Result<void>::Success();
    for (int32 corner = 0; added && corner < RegionPreviewCorners; ++corner) {
        const int32 next = (corner + 1) % RegionPreviewCorners;
        const Vec3d bottom = point(SideX[corner], SideY[corner], 0.0);
        const Vec3d top = point(SideX[corner], SideY[corner], 1.0);
        added = add(bottom, point(SideX[next], SideY[next], 0.0), RegionPreviewEdge);
        if (added) {
            added = add(top, point(SideX[next], SideY[next], 1.0), RegionPreviewEdge);
        }

        if (added) {
            added = add(bottom, top, RegionPreviewEdge);
        }
    }

    const Vec3d ceiling = point(0.0, 0.0, 1.0);
    if (added) {
        added = add(ceiling, point(0.5, 0.0, 1.0), RegionPreviewAxisX);
    }

    return added ? add(ceiling, point(0.0, 0.5, 1.0), RegionPreviewAxisY) : Move(added);
}

Result<void> AddRegionHeights(const TerrainRegionPreview::Desc& desc, const TerrainRegionClip& clip,
                              editor::SceneViewElements& elements) noexcept {
    const IntVec2 count = TerrainRegionPreview::GridPoints(clip.samples);
    Array<RegionPreviewPoint> points(TerrainAllocator());
    const usize total = static_cast<usize>(count.x) * static_cast<usize>(count.y);
    if (auto reserved = points.TryReserve(total); !reserved) {
        return reserved;
    }

    for (int32 y = 0; y < count.y; ++y) {
        for (int32 x = 0; x < count.x; ++x) {
            const IntVec2 place(RegionPreviewSample(x, count.x, clip.samples.x),
                                RegionPreviewSample(y, count.y, clip.samples.y));
            const usize sample =
                clip.IndexOf(desc.frame.flipsX ? clip.samples.x - 1 - place.x : place.x,
                             desc.frame.flipsY ? clip.samples.y - 1 - place.y : place.y);
            const Vec2d vertex = desc.frame.SampleVertex(place, clip.samples);
            const double height = (static_cast<double>(clip.heights[sample]) - desc.heights.base) *
                                  desc.heights.scale;
            RegionPreviewPoint point;
            point.world = desc.toWorld.TransformPoint(
                Vec3d(vertex.x, vertex.y, desc.frame.ToLocalHeight(height)));
            point.ratio = clip.RatioAt(sample);
            if (auto added = points.TryPushBack(point); !added) {
                return added;
            }
        }
    }

    if (auto reserved = elements.Reserve(render::RenderDepthGroup::World, total * 2); !reserved) {
        return reserved;
    }

    const auto connect = [&elements](const RegionPreviewPoint& from,
                                     const RegionPreviewPoint& to) noexcept {
        const float ratio = math::Min(from.ratio, to.ratio);
        if (!(ratio > 0.0f)) {
            return Result<void>::Success();
        }

        const auto bright =
            static_cast<uint8>(math::Lerp(RegionPreviewDark, RegionPreviewBright, ratio));
        return elements.AddLine(
            render::RenderDepthGroup::World,
            {from.world, to.world, render::RenderSimpleColor(bright, bright, bright)});
    };
    for (int32 y = 0; y < count.y; ++y) {
        for (int32 x = 0; x < count.x; ++x) {
            const usize index =
                static_cast<usize>(y) * static_cast<usize>(count.x) + static_cast<usize>(x);
            auto added = x + 1 < count.x ? connect(points[index], points[index + 1])
                                         : Result<void>::Success();
            if (added && y + 1 < count.y) {
                added = connect(points[index], points[index + static_cast<usize>(count.x)]);
            }

            if (!added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

IntVec2 TerrainRegionPreview::GridPoints(IntVec2 samples) noexcept {
    return IntVec2(RegionPreviewGridCount(samples.x), RegionPreviewGridCount(samples.y));
}

Result<void> TerrainRegionPreview::Append(const Desc& desc,
                                          editor::SceneViewElements& elements) noexcept {
    auto added = AddRegionBox(desc, elements);
    return added && desc.clip != nullptr ? AddRegionHeights(desc, *desc.clip, elements)
                                         : Move(added);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

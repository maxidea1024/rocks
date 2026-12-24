// tile 입력을 Recast heightfield에 넣기(Docs/Design/Navigation 10장).
#include "NavTileRaster.h"

#include "NavCoordinates.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Navigation/NavAreaModifier.h>
#include <Navigation/NavGeometry.h>
#include <Navigation/NavigationAllocator.h>

#include <Recast.h>

namespace rocks::navigation {

namespace {

// 조각 바깥으로 더 내는 샘플 수다(UE ExportChaosHeightFieldSlice).
constexpr double SliceSampleMargin = 1.0;
// 상자 꼭짓점 수다.
constexpr uint32 SliceBoxCorners = 8;
constexpr usize SlicePointFloats = 3;
constexpr usize SliceTriangleCorners = 3;

// 채우기에 쓰는 임시 heightfield를 쥔다.
struct ScratchHeightfield {
    ScratchHeightfield() noexcept : value(rcAllocHeightfield()) {
    }

    ScratchHeightfield(const ScratchHeightfield&) = delete;
    ScratchHeightfield& operator=(const ScratchHeightfield&) = delete;

    ~ScratchHeightfield() {
        rcFreeHeightField(value);
    }

    rcHeightfield* value;
};

// heightfield 샘플 범위다(양 끝 포함).
struct SampleRange {
    uint32 minX = 0;
    uint32 minY = 0;
    uint32 maxX = 0;
    uint32 maxY = 0;
};

// 한 축의 샘플 범위다. 칸이 하나도 없으면 거짓이다.
bool SliceAxis(double low, double high, uint32 sampleCount, uint32& first, uint32& last) noexcept {
    const double limit = static_cast<double>(sampleCount - 1);
    const double from = math::Floor(low) - SliceSampleMargin;
    const double to = math::Ceil(high) + SliceSampleMargin;
    if (!(from < limit) || !(to > 0.0)) {
        return false;
    }

    first = static_cast<uint32>(math::Max(from, 0.0));
    last = static_cast<uint32>(math::Min(to, limit));
    return first < last;
}

// config 범위가 덮는 샘플 범위다. 닿지 않으면 거짓이다. transform을 되돌릴 수 없으면 모든 샘플이다.
bool FindSampleRange(const NavHeightfield& field, const Vec3d& origin, const rcConfig& config,
                     SampleRange& range) noexcept {
    const HeightfieldData& samples = *field.samples;
    range = SampleRange{0, 0, samples.sampleCount - 1, samples.sampleCount - 1};
    Box<double> local = Box<double>::Empty();
    for (uint32 corner = 0; corner < SliceBoxCorners; ++corner) {
        // 한 voxel 여유는 float 반올림 몫이다.
        const float point[SlicePointFloats] = {
            (corner & 1) != 0 ? config.bmax[0] + config.cs : config.bmin[0] - config.cs,
            (corner & 2) != 0 ? config.bmax[1] + config.ch : config.bmin[1] - config.ch,
            (corner & 4) != 0 ? config.bmax[2] + config.cs : config.bmin[2] - config.cs};
        auto component = field.toWorld.TryInverseTransformPoint(FromRecastPoint(point, origin));
        if (!component) {
            return true;
        }

        auto element = field.elementToComponent.TryInverseTransformPoint(component.Value());
        if (!element) {
            return true;
        }

        local = local.ExpandedToInclude(element.Value());
    }

    return SliceAxis(local.min.x / samples.sampleScale.x, local.max.x / samples.sampleScale.x,
                     samples.sampleCount, range.minX, range.maxX) &&
           SliceAxis(local.min.y / samples.sampleScale.y, local.max.y / samples.sampleScale.y,
                     samples.sampleCount, range.minY, range.maxY);
}

// 삼각형들을 경사로 나눠 target에 넣는다.
ErrorCode RasterizeTriangles(rcContext& context, const rcConfig& config, Span<const float> vertices,
                             Span<const int> triangles, Array<unsigned char>& areas,
                             rcHeightfield& target) noexcept {
    if (triangles.IsEmpty()) {
        return ErrorCode::None;
    }

    const usize count = triangles.Size() / SliceTriangleCorners;
    areas.Clear();
    if (!areas.TryResize(count)) {
        return ErrorCode::OutOfMemory;
    }

    const int vertexCount = static_cast<int>(vertices.Size() / SlicePointFloats);
    const int triangleCount = static_cast<int>(count);
    rcMarkWalkableTriangles(&context, config.walkableSlopeAngle, vertices.Data(), vertexCount,
                            triangles.Data(), triangleCount, areas.Data());
    return rcRasterizeTriangles(&context, vertices.Data(), vertexCount, triangles.Data(),
                                areas.Data(), triangleCount, target, config.walkableClimb)
               ? ErrorCode::None
               : ErrorCode::OutOfMemory;
}

// 채움 여부가 fills인 삼각형과 heightfield를 target에 넣는다.
ErrorCode RasterizeMatching(rcContext& context, const rcConfig& config,
                            const NavTileRasterInput& input, bool fills,
                            NavTileRasterBuffers& buffers, rcHeightfield& target) noexcept {
    buffers.triangles.Clear();
    if (!buffers.triangles.TryReserve(input.triangleNumbers.Size() * SliceTriangleCorners)) {
        return ErrorCode::OutOfMemory;
    }

    for (const uint32 triangle : input.triangleNumbers) {
        if (input.geometry.FillsUnderneath(triangle) != fills) {
            continue;
        }

        for (usize corner = 0; corner < SliceTriangleCorners; ++corner) {
            (void)buffers.triangles.TryPushBack(
                input.triangles[triangle * SliceTriangleCorners + corner]);
        }
    }

    if (const ErrorCode error = RasterizeTriangles(context, config, input.vertices,
                                                   buffers.triangles.View(), buffers.areas, target);
        error != ErrorCode::None) {
        return error;
    }

    for (const uint32 number : input.heightfieldNumbers) {
        const NavHeightfield& field = input.geometry.heightfields[number];
        if (field.fillUnderneath != fills) {
            continue;
        }

        if (const ErrorCode error = SliceHeightfield(field, input.origin, config,
                                                     buffers.sliceVertices, buffers.sliceTriangles);
            error != ErrorCode::None) {
            return error;
        }

        if (const ErrorCode error =
                RasterizeTriangles(context, config, buffers.sliceVertices.View(),
                                   buffers.sliceTriangles.View(), buffers.areas, target);
            error != ErrorCode::None) {
            return error;
        }
    }

    return ErrorCode::None;
}

bool AnyFills(const NavTileRasterInput& input) noexcept {
    for (const uint32 triangle : input.triangleNumbers) {
        if (input.geometry.FillsUnderneath(triangle)) {
            return true;
        }
    }

    for (const uint32 number : input.heightfieldNumbers) {
        if (input.geometry.heightfields[number].fillUnderneath) {
            return true;
        }
    }

    return false;
}

// 칸 중심이 볼록 다각형 안인지다(UE PointInPoly).
bool InsideMaskPolygon(Span<const Vec2d> points, double x, double y) noexcept {
    bool inside = false;
    for (usize i = 0, j = points.Size() - 1; i < points.Size(); j = i++) {
        const Vec2d& a = points[i];
        const Vec2d& b = points[j];
        if ((a.y > y) != (b.y > y) && x < (b.x - a.x) * (y - a.y) / (b.y - a.y) + a.x) {
            inside = !inside;
        }
    }

    return inside;
}

// 막는 상자가 덮는 칸을 표시한다(UE MarkRasterizationMask — agent 반경만큼 넓히지 않는다). 상자
// 안팎의 높이는 가르지 않지만 빌드 높이 범위에 닿지 않는 상자는 뺀다(tile 다시 짓기의 색인 질의
// NavMeshBuilder::TileInputBounds와 같은 여유라 전체 빌드와 결과가 같다).
ErrorCode MarkFillMasks(const NavTileRasterInput& input, const rcHeightfield& solid,
                        Array<uint8>& mask) noexcept {
    mask.Clear();
    if (input.geometry.fillMasks.IsEmpty()) {
        return ErrorCode::None;
    }

    const usize width = static_cast<usize>(solid.width);
    if (!mask.TryResize(width * static_cast<usize>(solid.height))) {
        return ErrorCode::OutOfMemory;
    }

    const double cellSize = static_cast<double>(solid.cs);
    const double startX = static_cast<double>(solid.bmin[0]);
    const double startZ = static_cast<double>(solid.bmin[2]);
    for (const NavAreaModifier& shape : input.geometry.fillMasks) {
        // Recast x·z는 Rocks −x·−y라 최소와 최대가 바뀐다.
        double low[SlicePointFloats];
        double high[SlicePointFloats];
        ToRecastPoint(shape.bounds.max, input.origin, low);
        ToRecastPoint(shape.bounds.min, input.origin, high);
        const double heightMargin = static_cast<double>(solid.ch);
        if (low[1] < static_cast<double>(solid.bmin[1]) - heightMargin ||
            high[1] > static_cast<double>(solid.bmax[1]) + heightMargin) {
            continue;
        }

        const double firstX = math::Max(math::Floor((low[0] - startX) / cellSize), 0.0);
        const double firstZ = math::Max(math::Floor((low[2] - startZ) / cellSize), 0.0);
        const double lastX = math::Min(math::Floor((high[0] - startX) / cellSize),
                                       static_cast<double>(solid.width - 1));
        const double lastZ = math::Min(math::Floor((high[2] - startZ) / cellSize),
                                       static_cast<double>(solid.height - 1));
        if (firstX > lastX || firstZ > lastZ) {
            continue;
        }

        const Span<const Vec2d> points =
            input.geometry.modifierPoints.View().Slice(shape.firstPoint, shape.pointCount);
        for (usize z = static_cast<usize>(firstZ); z <= static_cast<usize>(lastZ); ++z) {
            for (usize x = static_cast<usize>(firstX); x <= static_cast<usize>(lastX); ++x) {
                // 칸 중심의 Rocks 월드 좌표다.
                const double worldX =
                    input.origin.x - (startX + (static_cast<double>(x) + 0.5) * cellSize);
                const double worldY =
                    input.origin.y - (startZ + (static_cast<double>(z) + 0.5) * cellSize);
                if (shape.shape != NavAreaShape::Convex ||
                    InsideMaskPolygon(points, worldX, worldY)) {
                    mask[z * width + x] = 1;
                }
            }
        }
    }

    return ErrorCode::None;
}

// filled의 span을 바닥까지 내려 solid에 더한다. 막은 칸은 그대로 더한다.
ErrorCode AddFilledSpans(rcContext& context, const rcConfig& config, const rcHeightfield& filled,
                         Span<const uint8> mask, rcHeightfield& solid) noexcept {
    for (int z = 0; z < filled.height; ++z) {
        for (int x = 0; x < filled.width; ++x) {
            const usize cell =
                static_cast<usize>(z) * static_cast<usize>(filled.width) + static_cast<usize>(x);
            const bool keepsUnderneath = !mask.IsEmpty() && mask[cell] != 0;
            for (const rcSpan* span = filled.spans[cell]; span != nullptr; span = span->next) {
                const auto bottom = static_cast<unsigned short>(keepsUnderneath ? span->smin : 0);
                if (!rcAddSpan(&context, solid, x, z, bottom,
                               static_cast<unsigned short>(span->smax),
                               static_cast<unsigned char>(span->area), config.walkableClimb)) {
                    return ErrorCode::OutOfMemory;
                }
            }
        }
    }

    return ErrorCode::None;
}

} // namespace

NavTileRasterBuffers::NavTileRasterBuffers() noexcept
    : triangles(NavigationAllocator()), areas(NavigationAllocator()),
      sliceVertices(NavigationAllocator()), sliceTriangles(NavigationAllocator()),
      fillMask(NavigationAllocator()) {
}

ErrorCode SliceHeightfield(const NavHeightfield& field, const Vec3d& origin, const rcConfig& config,
                           Array<float>& vertices, Array<int>& triangles) noexcept {
    vertices.Clear();
    triangles.Clear();
    SampleRange range;
    if (!FindSampleRange(field, origin, config, range)) {
        return ErrorCode::None;
    }

    const usize columns = static_cast<usize>(range.maxX - range.minX) + 1;
    const usize rows = static_cast<usize>(range.maxY - range.minY) + 1;
    constexpr usize CellIndices = 2 * SliceTriangleCorners;
    if (!vertices.TryResize(columns * rows * SlicePointFloats) ||
        !triangles.TryReserve((columns - 1) * (rows - 1) * CellIndices)) {
        return ErrorCode::OutOfMemory;
    }

    usize next = 0;
    for (uint32 y = range.minY; y <= range.maxY; ++y) {
        for (uint32 x = range.minX; x <= range.maxX; ++x) {
            ToRecastPoint(field.WorldSample(x, y), origin, &vertices[next]);
            next += SlicePointFloats;
        }
    }

    const Vec3d& scale = field.toWorld.scale;
    const bool mirrored = scale.x * scale.y * scale.z < 0.0;
    for (uint32 y = range.minY; y < range.maxY; ++y) {
        for (uint32 x = range.minX; x < range.maxX; ++x) {
            if (field.IsHole(x, y)) {
                continue;
            }

            // 대각선은 (x, y)–(x + 1, y + 1)이다. Recast 좌표는 손잡이가 바뀌므로 윗면이 이
            // 차례다(1.3절). 거울이면 감김만 뒤집는다 — 두 삼각형의 차례와 첫 꼭짓점은
            // 삼각형으로 펴는 길(AppendBodyElementTriangles)과 같아야 겹친 span의 결과도 같다.
            const int p0 = static_cast<int>((y - range.minY) * columns + (x - range.minX));
            const int p1 = p0 + 1;
            const int p2 = p0 + static_cast<int>(columns);
            const int p3 = p2 + 1;
            const int upright[CellIndices] = {p0, p3, p1, p0, p2, p3};
            const int flipped[CellIndices] = {p0, p1, p3, p0, p3, p2};
            for (const int corner : mirrored ? flipped : upright) {
                (void)triangles.TryPushBack(corner);
            }
        }
    }

    return ErrorCode::None;
}

ErrorCode RasterizeTileInput(rcContext& context, const rcConfig& config,
                             const NavTileRasterInput& input, NavTileRasterBuffers& buffers,
                             rcHeightfield& solid) noexcept {
    if (const ErrorCode error = RasterizeMatching(context, config, input, false, buffers, solid);
        error != ErrorCode::None || !AnyFills(input)) {
        return error;
    }

    ScratchHeightfield scratch;
    if (scratch.value == nullptr ||
        !rcCreateHeightfield(&context, *scratch.value, config.width, config.height, config.bmin,
                             config.bmax, config.cs, config.ch)) {
        return ErrorCode::OutOfMemory;
    }

    if (const ErrorCode error =
            RasterizeMatching(context, config, input, true, buffers, *scratch.value);
        error != ErrorCode::None) {
        return error;
    }

    if (const ErrorCode error = MarkFillMasks(input, solid, buffers.fillMask);
        error != ErrorCode::None) {
        return error;
    }

    return AddFilledSpans(context, config, *scratch.value, buffers.fillMask.View(), solid);
}

} // namespace rocks::navigation

// World 없는 지형 높이 질의의 만들기·찾기·보간(Docs/Design/Terrain 4.4절 TN1f 세부).
#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/Query/TerrainHeightQuery.h>
#include <Terrain/TerrainHeightCodec.h>

namespace rocks {

namespace {

// 크기가 이 값(2³²) 이상인 좌표는 어느 component에도 없다(sectionBase가 int32라 그 안에 든다).
// int64 변환이 넘치지 않게 변환 전에 거른다.
constexpr double QueryCoordinateLimit = 4294967296.0;

// 음수 쪽으로 내리는 나눗셈이다(sectionBase는 음수일 수 있다).
int64 QueryFloorDiv(int64 value, int64 divisor) noexcept {
    const int64 quotient = value / divisor;
    return (value % divisor != 0 && value < 0) ? quotient - 1 : quotient;
}

bool QueryIsValidScale(const Vec3d& scale) noexcept {
    return scale.IsFinite() && scale.x != 0.0 && scale.y != 0.0 && scale.z != 0.0;
}

} // namespace

Result<TerrainHeightQuery>
TerrainHeightQuery::Create(int32 componentSizeQuads,
                           Span<const TerrainHeightQueryComponent> components) noexcept {
    using CreateResult = Result<TerrainHeightQuery>;
    Array<IntVec2> bases(TerrainAllocator());
    if (auto resized = bases.TryResize(components.Size()); !resized) {
        return CreateResult::Failure(resized.Error());
    }

    for (usize index = 0; index < components.Size(); ++index) {
        bases[index] = components[index].sectionBase;
    }

    // 크기·sectionBase(배수·int32 넘침·중복) 검증은 TerrainComponentGrid가 한다.
    auto grid = TerrainComponentGrid::Create(componentSizeQuads, bases.View());
    if (!grid) {
        return CreateResult::Failure(grid.Error());
    }

    const usize side = static_cast<usize>(componentSizeQuads) + 1;
    const usize quads = static_cast<usize>(componentSizeQuads) * componentSizeQuads;
    for (const TerrainHeightQueryComponent& component : components) {
        if (component.heights.Size() != side * side ||
            (component.holes.Size() != 0 && component.holes.Size() != quads)) {
            return CreateResult::Failure(ErrorCode::InvalidArgument);
        }
    }

    TerrainHeightQuery query;
    query.componentSizeQuads_ = componentSizeQuads;
    query.blocksPerSide_ = (componentSizeQuads + BlockQuads - 1) / BlockQuads;
    query.grid_ = Move(grid.Value());
    if (auto appended = query.components_.TryAppend(components); !appended) {
        return CreateResult::Failure(appended.Error());
    }

    const usize blocks =
        components.Size() * static_cast<usize>(query.blocksPerSide_) * query.blocksPerSide_;
    if (!query.componentMin_.TryResize(components.Size()) ||
        !query.componentMax_.TryResize(components.Size()) || !query.blockMin_.TryResize(blocks) ||
        !query.blockMax_.TryResize(blocks)) {
        return CreateResult::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < components.Size(); ++index) {
        query.RefreshBounds(static_cast<int32>(index));
    }

    return CreateResult::Success(Move(query));
}

void TerrainHeightQuery::RefreshBounds(int32 componentIndex) noexcept {
    ROCKS_ASSERT(componentIndex >= 0 && static_cast<usize>(componentIndex) < components_.Size());
    const usize component = static_cast<usize>(componentIndex);
    const Span<const uint16> heights = components_[component].heights;
    const int32 side = componentSizeQuads_ + 1;
    const usize blockBase =
        component * static_cast<usize>(blocksPerSide_) * static_cast<usize>(blocksPerSide_);
    uint16 componentLow = NumericLimits<uint16>::Max();
    uint16 componentHigh = 0;
    for (int32 blockY = 0; blockY < blocksPerSide_; ++blockY) {
        for (int32 blockX = 0; blockX < blocksPerSide_; ++blockX) {
            // 블록의 칸 [4b, min(4b + 4, CSQ))는 정점 [4b, min(4b + 4, CSQ)]를 쓴다.
            const int32 firstX = blockX * BlockQuads;
            const int32 firstY = blockY * BlockQuads;
            const int32 lastX = math::Min(firstX + BlockQuads, componentSizeQuads_);
            const int32 lastY = math::Min(firstY + BlockQuads, componentSizeQuads_);
            uint16 low = NumericLimits<uint16>::Max();
            uint16 high = 0;
            for (int32 y = firstY; y <= lastY; ++y) {
                for (int32 x = firstX; x <= lastX; ++x) {
                    const uint16 height = heights[static_cast<usize>(y * side + x)];
                    low = math::Min(low, height);
                    high = math::Max(high, height);
                }
            }

            const usize block = blockBase + static_cast<usize>(blockY * blocksPerSide_ + blockX);
            blockMin_[block] = low;
            blockMax_[block] = high;
            componentLow = math::Min(componentLow, low);
            componentHigh = math::Max(componentHigh, high);
        }
    }

    componentMin_[component] = componentLow;
    componentMax_[component] = componentHigh;
}

Optional<TerrainQueryLocation> TerrainHeightQuery::Locate(double x, double y) const noexcept {
    ROCKS_ASSERT(math::IsFinite(x) && math::IsFinite(y));
    if (math::Abs(x) > QueryCoordinateLimit || math::Abs(y) > QueryCoordinateLimit) {
        return NullOpt;
    }

    // 칸은 정수 정점 좌표에서 정한다(나눗셈 반올림으로 경계 너머 칸을 고르지 않게).
    const int64 size = componentSizeQuads_;
    const int64 floorX = static_cast<int64>(math::Floor(x));
    const int64 floorY = static_cast<int64>(math::Floor(y));
    const int64 cellX = QueryFloorDiv(floorX, size);
    const int64 cellY = QueryFloorDiv(floorY, size);
    int32 component = grid_.Find(cellX, cellY);
    if (component < 0) {
        const bool onLeft = x == static_cast<double>(cellX * size);
        const bool onTop = y == static_cast<double>(cellY * size);
        if (onLeft) {
            component = grid_.Find(cellX - 1, cellY);
        }

        if (component < 0 && onTop) {
            component = grid_.Find(cellX, cellY - 1);
        }

        if (component < 0 && onLeft && onTop) {
            component = grid_.Find(cellX - 1, cellY - 1);
        }

        if (component < 0) {
            return NullOpt;
        }
    }

    const IntVec2 base = components_[static_cast<usize>(component)].sectionBase;
    const double localX = x - static_cast<double>(base.x);
    const double localY = y - static_cast<double>(base.y);
    TerrainQueryLocation location;
    location.component = component;
    location.quad.x = static_cast<int32>(
        math::Clamp<int64>(static_cast<int64>(math::Floor(localX)), 0, componentSizeQuads_ - 1));
    location.quad.y = static_cast<int32>(
        math::Clamp<int64>(static_cast<int64>(math::Floor(localY)), 0, componentSizeQuads_ - 1));
    location.fraction = Vec2d(localX - location.quad.x, localY - location.quad.y);
    return location;
}

double TerrainHeightQuery::VertexHeight(int32 component, int32 vertexX,
                                        int32 vertexY) const noexcept {
    const int32 side = componentSizeQuads_ + 1;
    const uint16 height = components_[static_cast<usize>(component)]
                              .heights[static_cast<usize>(vertexY * side + vertexX)];
    return static_cast<double>(TerrainHeightCodec::ToLocalHeight(height));
}

bool TerrainHeightQuery::IsHole(int32 component, int32 quadX, int32 quadY) const noexcept {
    const Span<const uint8> holes = components_[static_cast<usize>(component)].holes;
    return holes.Size() != 0 && holes[static_cast<usize>(quadY * componentSizeQuads_ + quadX)] != 0;
}

void TerrainHeightQuery::CellPoints(int32 component, int32 quadX, int32 quadY, const Vec3d& scale,
                                    Vec3d points[4]) const noexcept {
    const IntVec2 base = components_[static_cast<usize>(component)].sectionBase;
    const double x0 = static_cast<double>(base.x) + quadX;
    const double y0 = static_cast<double>(base.y) + quadY;
    points[0] = Vec3d(x0 * scale.x, y0 * scale.y, VertexHeight(component, quadX, quadY) * scale.z);
    points[1] = Vec3d((x0 + 1.0) * scale.x, y0 * scale.y,
                      VertexHeight(component, quadX + 1, quadY) * scale.z);
    points[2] = Vec3d(x0 * scale.x, (y0 + 1.0) * scale.y,
                      VertexHeight(component, quadX, quadY + 1) * scale.z);
    points[3] = Vec3d((x0 + 1.0) * scale.x, (y0 + 1.0) * scale.y,
                      VertexHeight(component, quadX + 1, quadY + 1) * scale.z);
}

Optional<float> TerrainHeightQuery::SampleHeight(int32 vertexX, int32 vertexY) const noexcept {
    const Optional<TerrainQueryLocation> location = Locate(vertexX, vertexY);
    if (!location) {
        return NullOpt;
    }

    const usize component = static_cast<usize>(location->component);
    const IntVec2 base = components_[component].sectionBase;
    const int32 side = componentSizeQuads_ + 1;
    const usize vertex = static_cast<usize>((vertexY - base.y) * side + (vertexX - base.x));
    return TerrainHeightCodec::ToLocalHeight(components_[component].heights[vertex]);
}

Optional<double> TerrainHeightQuery::SampleHeightAt(double x, double y) const noexcept {
    const Optional<TerrainQueryLocation> location = Locate(x, y);
    if (!location) {
        return NullOpt;
    }

    // UE Chaos GetHeightNormalAt(HeightField.cpp:921–970)의 무게중심 보간을 풀어 쓴 식이다.
    const int32 component = location->component;
    const int32 qx = location->quad.x;
    const int32 qy = location->quad.y;
    const double fx = location->fraction.x;
    const double fy = location->fraction.y;
    const double h0 = VertexHeight(component, qx, qy);
    const double h3 = VertexHeight(component, qx + 1, qy + 1);
    if (fx < fy) {
        // 삼각형 P0·P3·P2: 무게 (1 − fy, fx, fy − fx).
        const double h2 = VertexHeight(component, qx, qy + 1);
        return h0 * (1.0 - fy) + h3 * fx + h2 * (fy - fx);
    }

    // 삼각형 P0·P1·P3: 무게 (1 − fx, fx − fy, fy).
    const double h1 = VertexHeight(component, qx + 1, qy);
    return h0 * (1.0 - fx) + h1 * (fx - fy) + h3 * fy;
}

Optional<Vec3d> TerrainHeightQuery::SampleNormalAt(double x, double y,
                                                   const Vec3d& scale) const noexcept {
    ROCKS_ASSERT(QueryIsValidScale(scale));
    const Optional<TerrainQueryLocation> location = Locate(x, y);
    if (!location) {
        return NullOpt;
    }

    Vec3d points[4];
    CellPoints(location->component, location->quad.x, location->quad.y, scale, points);
    const Vec3d normal = location->fraction.x < location->fraction.y
                             ? Cross(points[3] - points[0], points[2] - points[0])
                             : Cross(points[1] - points[0], points[3] - points[0]);
    auto unit = normal.TryNormalize();
    // x·y 변이 0이 아닌 scale이라 삼각형은 퇴화하지 않는다.
    ROCKS_ASSERT(static_cast<bool>(unit));
    return unit.Value();
}

} // namespace rocks

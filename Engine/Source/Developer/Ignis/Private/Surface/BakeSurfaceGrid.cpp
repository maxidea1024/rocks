#include "BakeSurfaceGrid.h"

#include "../Material/BakeMaterialBatch.h"
#include "BakeGridTriangle.h"

// 격자 덮기(Docs/Design/Ignis 14.9.9절 "격자 덮기", 결정 IGD59·IGD61).
namespace rocks::bake_surface {

namespace {

namespace bake_surface_grid {

constexpr uint32 QuadSide = bake_material::BakeMaterialQuadLanes;
constexpr uint32 QuadTexels = QuadSide * QuadSide;
constexpr uint32 TileSide = bake_material::BakeMaterialGridSide;
constexpr uint32 MaxSide = 1u << 16;
constexpr int64 HalfTexel = BakeGridSubtexels / 2;

int64 FloorDivide(int64 value, int64 divisor) noexcept {
    const int64 quotient = value / divisor;
    return value % divisor < 0 ? quotient - 1 : quotient;
}

int64 Smaller(int64 a, int64 b) noexcept {
    return a < b ? a : b;
}

int64 Larger(int64 a, int64 b) noexcept {
    return a > b ? a : b;
}

// 삼각형 경계 상자와 넓이 있게 겹치는 texel 범위다([first, last], 격자 안). 비면 first > last다.
struct TexelRange {
    int64 first = 0;
    int64 last = -1;
};

TexelRange RangeOf(const int64 (&values)[3], uint32 side) noexcept {
    const int64 minimum = Smaller(values[0], Smaller(values[1], values[2]));
    const int64 maximum = Larger(values[0], Larger(values[1], values[2]));
    TexelRange range;
    range.first = Larger(FloorDivide(minimum, BakeGridSubtexels), 0);
    range.last = Smaller(FloorDivide(maximum - 1, BakeGridSubtexels), static_cast<int64>(side) - 1);
    return range;
}

// 안쪽이 양수가 되도록 부호를 맞춘 변 셋의 방향이다. 변 함수 값은 dx · (y − fromY) − dy · (x −
// fromX)다.
struct Edges {
    int64 dx[3];
    int64 dy[3];
    int64 fromX[3];
    int64 fromY[3];

    explicit Edges(const BakeGridTriangle& triangle) noexcept {
        const int64 sign = triangle.area > 0 ? 1 : -1;
        for (uint32 edge = 0; edge < 3; ++edge) {
            const uint32 from = (edge + 1) % 3;
            const uint32 to = (edge + 2) % 3;
            dx[edge] = (triangle.x[to] - triangle.x[from]) * sign;
            dy[edge] = (triangle.y[to] - triangle.y[from]) * sign;
            fromX[edge] = triangle.x[from];
            fromY[edge] = triangle.y[from];
        }
    }

    int64 At(uint32 edge, int64 x, int64 y) const noexcept {
        return dx[edge] * (y - fromY[edge]) - dy[edge] * (x - fromX[edge]);
    }

    // 변 위의 점을 갖는 변(D3D top-left 규칙)인지다. 안쪽이 양수라 위 변은 오른쪽으로, 왼 변은
    // 위로(y가 줄어드는 쪽) 간다.
    bool TopLeft(uint32 edge) const noexcept {
        return dy[edge] < 0 || (dy[edge] == 0 && dx[edge] > 0);
    }
};

// 중심이 삼각형 안인 빈 texel을 triangle이 갖는다.
void CoverCenters(const BakeGridTriangle& shape, uint32 triangle, BakeSurfaceGrid& grid) noexcept {
    const Edges edges(shape);
    // 변 위(값 0)를 갖지 않는 변은 1을 빼서 "0 이상"으로 함께 본다.
    int64 bias[3];
    for (uint32 edge = 0; edge < 3; ++edge) {
        bias[edge] = edges.TopLeft(edge) ? 0 : -1;
    }

    const TexelRange columns = RangeOf(shape.x, grid.side);
    const TexelRange rows = RangeOf(shape.y, grid.side);
    for (int64 row = rows.first; row <= rows.last; ++row) {
        const int64 x = columns.first * BakeGridSubtexels + HalfTexel;
        const int64 y = row * BakeGridSubtexels + HalfTexel;
        int64 values[3];
        for (uint32 edge = 0; edge < 3; ++edge) {
            values[edge] = edges.At(edge, x, y) + bias[edge];
        }

        uint32* owners = grid.owners.Data() + static_cast<usize>(row) * grid.side;
        for (int64 column = columns.first; column <= columns.last; ++column) {
            // 셋 다 0 이상이면 부호 bit가 모두 꺼진다.
            if ((values[0] | values[1] | values[2]) >= 0 && owners[column] == NoBakeTexelOwner) {
                owners[column] = triangle;
            }

            for (uint32 edge = 0; edge < 3; ++edge) {
                values[edge] -= edges.dy[edge] * BakeGridSubtexels;
            }
        }
    }
}

// texel 사각형이 삼각형과 넓이 있게 겹치는지다. 경계 상자 겹침은 RangeOf가 이미 봤다.
bool OverlapsTexel(const Edges& edges, int64 column, int64 row) noexcept {
    const int64 left = column * BakeGridSubtexels;
    const int64 top = row * BakeGridSubtexels;
    for (uint32 edge = 0; edge < 3; ++edge) {
        // 변 함수가 가장 큰 사각형 꼭짓점이다.
        const int64 x = edges.dy[edge] < 0 ? left + BakeGridSubtexels : left;
        const int64 y = edges.dx[edge] > 0 ? top + BakeGridSubtexels : top;
        if (edges.At(edge, x, y) <= 0) {
            return false;
        }
    }

    return true;
}

// 삼각형과 겹치는 빈 texel을 triangle이 갖는다(중심 덮기를 모두 끝낸 뒤).
void CoverOverlaps(const BakeGridTriangle& shape, uint32 triangle, BakeSurfaceGrid& grid) noexcept {
    const Edges edges(shape);
    const TexelRange columns = RangeOf(shape.x, grid.side);
    const TexelRange rows = RangeOf(shape.y, grid.side);
    for (int64 row = rows.first; row <= rows.last; ++row) {
        uint32* owners = grid.owners.Data() + static_cast<usize>(row) * grid.side;
        for (int64 column = columns.first; column <= columns.last; ++column) {
            if (owners[column] == NoBakeTexelOwner && OverlapsTexel(edges, column, row)) {
                owners[column] = triangle | ConservativeBakeOwnerBit;
            }
        }
    }
}

bool QuadLess(const BakeSurfaceQuad& left, const BakeSurfaceQuad& right) noexcept {
    if (left.triangle != right.triangle) {
        return left.triangle < right.triangle;
    }

    if (left.conservative != right.conservative) {
        return !left.conservative;
    }

    return left.lanes < right.lanes;
}

// quad 하나의 평가를 순서대로 out에 담고 수를 돌려준다.
uint32 CollectQuad(const BakeSurfaceGrid& grid, uint32 texelX, uint32 texelY,
                   BakeSurfaceQuad (&out)[QuadTexels]) noexcept {
    uint32 count = 0;
    for (uint32 lane = 0; lane < QuadTexels; ++lane) {
        const usize x = texelX + lane % QuadSide;
        const usize y = texelY + lane / QuadSide;
        const uint32 owner = grid.owners[y * grid.side + x];
        if (owner == NoBakeTexelOwner) {
            continue;
        }

        BakeSurfaceQuad quad;
        quad.texelX = static_cast<uint16>(texelX);
        quad.texelY = static_cast<uint16>(texelY);
        quad.triangle = owner & ~ConservativeBakeOwnerBit;
        quad.conservative = (owner & ConservativeBakeOwnerBit) != 0;
        quad.lanes = static_cast<uint8>(1u << lane);
        // 중심으로 덮은 칸은 같은 삼각형끼리 한 평가다.
        bool merged = false;
        for (uint32 index = 0; index < count && !quad.conservative; ++index) {
            if (!out[index].conservative && out[index].triangle == quad.triangle) {
                out[index].lanes = static_cast<uint8>(out[index].lanes | quad.lanes);
                merged = true;
                break;
            }
        }

        if (!merged) {
            out[count++] = quad;
        }
    }

    // 많아야 넷이라 삽입 정렬이다.
    for (uint32 index = 1; index < count; ++index) {
        const BakeSurfaceQuad quad = out[index];
        uint32 at = index;
        for (; at > 0 && QuadLess(quad, out[at - 1]); --at) {
            out[at] = out[at - 1];
        }

        out[at] = quad;
    }

    return count;
}

// quad를 tile 순서로 돌며 visit(평가 배열, 수)를 부른다.
template <typename Visit>
void ForEachQuad(const BakeSurfaceGrid& grid, Visit&& visit) noexcept {
    BakeSurfaceQuad found[QuadTexels];
    for (uint32 tileY = 0; tileY < grid.side; tileY += TileSide) {
        for (uint32 tileX = 0; tileX < grid.side; tileX += TileSide) {
            for (uint32 y = tileY; y < tileY + TileSide && y < grid.side; y += QuadSide) {
                for (uint32 x = tileX; x < tileX + TileSide && x < grid.side; x += QuadSide) {
                    visit(found, CollectQuad(grid, x, y, found));
                }
            }
        }
    }
}

// 주인 격자에서 평가 목록을 만든다. 수를 먼저 세어 꼭 맞게 잡는다(작업 자료 상한).
Result<void> ListQuads(BakeSurfaceGrid& grid) noexcept {
    usize total = 0;
    ForEachQuad(grid, [&total](const BakeSurfaceQuad*, uint32 count) noexcept { total += count; });
    grid.quads.Clear();
    if (auto reserved = grid.quads.TryReserve(total); !reserved) {
        return reserved;
    }

    Result<void> result = Result<void>::Success();
    ForEachQuad(grid, [&grid, &result](const BakeSurfaceQuad* found, uint32 count) noexcept {
        if (result) {
            result = grid.quads.TryAppend(Span<const BakeSurfaceQuad>(found, count));
        }
    });
    return result;
}

bool ValidGeometry(const BakeGridGeometry& geometry) noexcept {
    const usize triangles = geometry.indices.Size() / 3;
    if (geometry.firstTriangle > triangles ||
        geometry.triangleCount > triangles - geometry.firstTriangle ||
        triangles >= ConservativeBakeOwnerBit) {
        return false;
    }

    const usize first = static_cast<usize>(geometry.firstTriangle) * 3;
    const usize count = static_cast<usize>(geometry.triangleCount) * 3;
    for (const uint32 index : geometry.indices.Slice(first, count)) {
        if (index >= geometry.uvs.Size()) {
            return false;
        }
    }

    return true;
}

} // namespace bake_surface_grid

} // namespace

Result<void> CoverBakeSurfaceGrid(const BakeGridGeometry& geometry, uint32 side, bool conservative,
                                  BakeSurfaceGrid& out) noexcept {
    using namespace bake_surface_grid;
    if (side == 0 || side % QuadSide != 0 || side >= MaxSide || !ValidGeometry(geometry)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.side = side;
    out.quads.Clear();
    if (auto sized = out.owners.TryResize(static_cast<usize>(side) * side); !sized) {
        return sized;
    }

    for (uint32& owner : out.owners) {
        owner = NoBakeTexelOwner;
    }

    const uint32 end = geometry.firstTriangle + geometry.triangleCount;
    BakeGridTriangle shape;
    for (uint32 triangle = geometry.firstTriangle; triangle < end; ++triangle) {
        if (MakeBakeGridTriangle(geometry, triangle, side, shape)) {
            CoverCenters(shape, triangle, out);
        }
    }

    for (uint32 triangle = geometry.firstTriangle; conservative && triangle < end; ++triangle) {
        if (MakeBakeGridTriangle(geometry, triangle, side, shape)) {
            CoverOverlaps(shape, triangle, out);
        }
    }

    return ListQuads(out);
}

} // namespace rocks::bake_surface

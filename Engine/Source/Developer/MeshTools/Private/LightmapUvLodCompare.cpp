#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <MeshTools/LightmapUvLodCompare.h>
#include <MeshTools/StaticMeshBuilder.h>

// LOD 사이 라이트맵 UV 대조(Docs/Design/Ignis 14.8.4절 IGN009).
namespace rocks {

namespace {

namespace lightmap_uv_lod_compare {

// 셀 한 변 = 경계 대각선 / CellsPerDiagonal.
constexpr double CellsPerDiagonal = 64.0;
// 이 texel 수를 넘게 벗어난 정점을 불일치로 센다.
constexpr double MismatchTexels = 2.0;
// 불일치 정점이 이 비율(%)을 넘으면 참이다.
constexpr uint64 MismatchPercent = 1;
// 가장 가까운 면과의 거리 차이가 경계 대각선의 이 비율 안이면 똑같이 가까운 면이다(float 위치의
// 반올림보다 넉넉하다).
constexpr double TieRatio = 1.0e-5;

struct Point {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

Point Sub(const Point& a, const Point& b) noexcept {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

double Dot(const Point& a, const Point& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Point ToPoint(const Vec3& value) noexcept {
    return {value.x, value.y, value.z};
}

// 삼각형 (a, b, c)에서 p에 가장 가까운 점의 무게중심 좌표(b·c 몫 v·w — a 몫은 1 − v − w)와 거리
// 제곱이다(Ericson, Real-Time Collision Detection 5.1.5).
struct Closest {
    double v = 0.0;
    double w = 0.0;
    double distanceSquared = 0.0;
};

Closest ClosestOnTriangle(const Point& p, const Point& a, const Point& b, const Point& c) noexcept {
    const Point ab = Sub(b, a);
    const Point ac = Sub(c, a);
    const Point ap = Sub(p, a);
    Closest out;
    const double d1 = Dot(ab, ap);
    const double d2 = Dot(ac, ap);
    if (d1 <= 0.0 && d2 <= 0.0) {
        out = {0.0, 0.0, 0.0};
    } else {
        const Point bp = Sub(p, b);
        const double d3 = Dot(ab, bp);
        const double d4 = Dot(ac, bp);
        const Point cp = Sub(p, c);
        const double d5 = Dot(ab, cp);
        const double d6 = Dot(ac, cp);
        const double vc = d1 * d4 - d3 * d2;
        const double vb = d5 * d2 - d1 * d6;
        const double va = d3 * d6 - d5 * d4;
        if (d3 >= 0.0 && d4 <= d3) {
            out = {1.0, 0.0, 0.0};
        } else if (vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0) {
            out = {d1 / (d1 - d3), 0.0, 0.0};
        } else if (d6 >= 0.0 && d5 <= d6) {
            out = {0.0, 1.0, 0.0};
        } else if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0) {
            out = {0.0, d2 / (d2 - d6), 0.0};
        } else if (va <= 0.0 && (d4 - d3) >= 0.0 && (d5 - d6) >= 0.0) {
            const double t = (d4 - d3) / ((d4 - d3) + (d5 - d6));
            out = {1.0 - t, t, 0.0};
        } else {
            const double denominator = 1.0 / (va + vb + vc);
            out = {vb * denominator, vc * denominator, 0.0};
        }
    }

    const Point q{a.x + ab.x * out.v + ac.x * out.w, a.y + ab.y * out.v + ac.y * out.w,
                  a.z + ab.z * out.v + ac.z * out.w};
    const Point d = Sub(p, q);
    out.distanceSquared = Dot(d, d);
    return out;
}

// lod0 삼각형의 균등 격자다(셀마다 그 셀과 경계 상자가 겹치는 삼각형 번호).
class TriangleGrid {
public:
    explicit TriangleGrid(Allocator& allocator) noexcept
        : cellStart_(allocator), triangles_(allocator) {
    }

    Result<void> Build(const StaticMeshBuildResult& lod) noexcept {
        lod_ = &lod;
        Point low = ToPoint(lod.positions[0]);
        Point high = low;
        for (const Vec3& position : lod.positions) {
            const Point p = ToPoint(position);
            low = {math::Min(low.x, p.x), math::Min(low.y, p.y), math::Min(low.z, p.z)};
            high = {math::Max(high.x, p.x), math::Max(high.y, p.y), math::Max(high.z, p.z)};
        }

        const Point extent = Sub(high, low);
        const double diagonal = math::Sqrt(Dot(extent, extent));
        cell_ = diagonal > 0.0 ? diagonal / CellsPerDiagonal : 1.0;
        origin_ = low;
        const double extents[3] = {extent.x, extent.y, extent.z};
        for (usize axis = 0; axis < 3; ++axis) {
            dims_[axis] = static_cast<int32>(extents[axis] / cell_) + 1;
        }

        const usize cells = static_cast<usize>(dims_[0]) * dims_[1] * dims_[2];
        if (auto sized = cellStart_.TryResize(cells + 1); !sized) {
            return sized;
        }

        for (uint32& start : cellStart_) {
            start = 0;
        }

        // 셀마다 개수 → 시작 위치 → 채우기(counting sort).
        const uint32 triangleCount = static_cast<uint32>(lod.indices.Size() / 3);
        for (uint32 triangle = 0; triangle < triangleCount; ++triangle) {
            VisitCells(triangle, [&](usize cell) noexcept { ++cellStart_[cell + 1]; });
        }

        for (usize cell = 0; cell < cells; ++cell) {
            cellStart_[cell + 1] += cellStart_[cell];
        }

        if (auto sized = triangles_.TryResize(cellStart_[cells]); !sized) {
            return sized;
        }

        Array<uint32> cursor(cellStart_.GetAllocator());
        if (auto copied = cursor.TryAppend(cellStart_.View()); !copied) {
            return copied;
        }

        for (uint32 triangle = 0; triangle < triangleCount; ++triangle) {
            VisitCells(triangle,
                       [&](usize cell) noexcept { triangles_[cursor[cell]++] = triangle; });
        }

        return Result<void>::Success();
    }

    // p에 가장 가까운 lod0 표면까지의 거리다.
    double NearestDistance(const Point& p) const noexcept {
        int32 base[3];
        CellOf(p, base);
        double best = 0.0;
        bool found = false;
        const int32 maxRing = math::Max(dims_[0], math::Max(dims_[1], dims_[2]));
        for (int32 ring = 0; ring <= maxRing; ++ring) {
            for (int32 x = base[0] - ring; x <= base[0] + ring; ++x) {
                for (int32 y = base[1] - ring; y <= base[1] + ring; ++y) {
                    for (int32 z = base[2] - ring; z <= base[2] + ring; ++z) {
                        const bool shell = x == base[0] - ring || x == base[0] + ring ||
                                           y == base[1] - ring || y == base[1] + ring ||
                                           z == base[2] - ring || z == base[2] + ring;
                        if (!shell || !Inside(x, y, z)) {
                            continue;
                        }

                        const usize cell = Index(x, y, z);
                        for (uint32 at = cellStart_[cell]; at < cellStart_[cell + 1]; ++at) {
                            const double distance = Test(triangles_[at], p).distanceSquared;
                            if (!found || distance < best) {
                                best = distance;
                                found = true;
                            }
                        }
                    }
                }
            }

            // 다음 고리의 셀은 p에서 적어도 ring × 셀 한 변만큼 떨어져 있다.
            if (found) {
                const double reach = static_cast<double>(ring) * cell_;
                if (best <= reach * reach) {
                    break;
                }
            }
        }

        return math::Sqrt(best);
    }

    // p에 가장 가까운 lod0 면마다 visit(삼각형, 가장 가까운 점)을 부른다. UV 이음매나 모서리 위의
    // 정점은 여러 면에 똑같이 가깝다. 같은 삼각형을 여러 번 부를 수 있다.
    template <class Visit>
    void VisitNearest(const Point& p, Visit&& visit) const noexcept {
        const double reach = NearestDistance(p) + cell_ * CellsPerDiagonal * TieRatio;
        int32 low[3];
        int32 high[3];
        CellOf({p.x - reach, p.y - reach, p.z - reach}, low);
        CellOf({p.x + reach, p.y + reach, p.z + reach}, high);
        for (int32 x = low[0]; x <= high[0]; ++x) {
            for (int32 y = low[1]; y <= high[1]; ++y) {
                for (int32 z = low[2]; z <= high[2]; ++z) {
                    const usize cell = Index(x, y, z);
                    for (uint32 at = cellStart_[cell]; at < cellStart_[cell + 1]; ++at) {
                        const Closest closest = Test(triangles_[at], p);
                        if (closest.distanceSquared <= reach * reach) {
                            visit(triangles_[at], closest);
                        }
                    }
                }
            }
        }
    }

private:
    template <class Visit>
    void VisitCells(uint32 triangle, Visit&& visit) const noexcept {
        int32 low[3];
        int32 high[3];
        const uint32* corner = lod_->indices.Data() + usize{triangle} * 3;
        CellOf(ToPoint(lod_->positions[corner[0]]), low);
        for (usize axis = 0; axis < 3; ++axis) {
            high[axis] = low[axis];
        }

        for (usize index = 1; index < 3; ++index) {
            int32 cell[3];
            CellOf(ToPoint(lod_->positions[corner[index]]), cell);
            for (usize axis = 0; axis < 3; ++axis) {
                low[axis] = math::Min(low[axis], cell[axis]);
                high[axis] = math::Max(high[axis], cell[axis]);
            }
        }

        for (int32 x = low[0]; x <= high[0]; ++x) {
            for (int32 y = low[1]; y <= high[1]; ++y) {
                for (int32 z = low[2]; z <= high[2]; ++z) {
                    visit(Index(x, y, z));
                }
            }
        }
    }

    void CellOf(const Point& p, int32 (&out)[3]) const noexcept {
        const double values[3] = {(p.x - origin_.x) / cell_, (p.y - origin_.y) / cell_,
                                  (p.z - origin_.z) / cell_};
        for (usize axis = 0; axis < 3; ++axis) {
            const double clamped =
                math::Min(math::Max(values[axis], 0.0), static_cast<double>(dims_[axis] - 1));
            out[axis] = static_cast<int32>(clamped);
        }
    }

    bool Inside(int32 x, int32 y, int32 z) const noexcept {
        return x >= 0 && y >= 0 && z >= 0 && x < dims_[0] && y < dims_[1] && z < dims_[2];
    }

    usize Index(int32 x, int32 y, int32 z) const noexcept {
        return (static_cast<usize>(z) * dims_[1] + y) * dims_[0] + x;
    }

    Closest Test(uint32 triangle, const Point& p) const noexcept {
        const uint32* corner = lod_->indices.Data() + usize{triangle} * 3;
        return ClosestOnTriangle(p, ToPoint(lod_->positions[corner[0]]),
                                 ToPoint(lod_->positions[corner[1]]),
                                 ToPoint(lod_->positions[corner[2]]));
    }

    const StaticMeshBuildResult* lod_ = nullptr;
    Point origin_;
    double cell_ = 1.0;
    int32 dims_[3] = {1, 1, 1};
    Array<uint32> cellStart_;
    Array<uint32> triangles_;
};

} // namespace lightmap_uv_lod_compare

} // namespace

Result<bool> CompareSharedLodLightmapUvs(const StaticMeshBuildResult& lod0,
                                         const StaticMeshBuildResult& lodK, uint32 channel,
                                         int32 resolution) noexcept {
    namespace compare = lightmap_uv_lod_compare;
    if (resolution <= 0 || channel >= lod0.texCoordChannels || channel >= lodK.texCoordChannels ||
        lod0.indices.Size() < 3 || lod0.positions.IsEmpty()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (lodK.positions.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    compare::TriangleGrid grid(lod0.indices.GetAllocator());
    if (auto built = grid.Build(lod0); !built) {
        return Result<bool>::Failure(built.Error());
    }

    const Vec2* uv0 = lod0.texCoords.Data() + usize{channel} * lod0.VertexCount();
    const Vec2* uvK = lodK.texCoords.Data() + usize{channel} * lodK.VertexCount();
    const double limit = compare::MismatchTexels / static_cast<double>(resolution);
    uint64 mismatched = 0;
    for (uint32 vertex = 0; vertex < lodK.VertexCount(); ++vertex) {
        // 이음매 위의 정점은 자기 면의 UV를 갖는다. 똑같이 가까운 면 가운데 하나라도 맞으면 맞다.
        bool isMatched = false;
        grid.VisitNearest(
            compare::ToPoint(lodK.positions[vertex]),
            [&](uint32 triangle, const compare::Closest& closest) noexcept {
                const uint32* corner = lod0.indices.Data() + usize{triangle} * 3;
                const double v = closest.v;
                const double w = closest.w;
                const double u = 1.0 - v - w;
                const double x = u * uv0[corner[0]].x + v * uv0[corner[1]].x + w * uv0[corner[2]].x;
                const double y = u * uv0[corner[0]].y + v * uv0[corner[1]].y + w * uv0[corner[2]].y;
                const double dx = x - uvK[vertex].x;
                const double dy = y - uvK[vertex].y;
                isMatched = isMatched || dx * dx + dy * dy <= limit * limit;
            });
        mismatched += isMatched ? 0 : 1;
    }

    return Result<bool>::Success(mismatched * 100 > compare::MismatchPercent * lodK.VertexCount());
}

} // namespace rocks

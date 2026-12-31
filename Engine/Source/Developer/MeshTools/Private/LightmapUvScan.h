#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <MeshTools/LightmapUvTexels.h>

// 라이트맵 UV 검사(LightmapUvCheck)와 texel 표시(LightmapUvTexels)가 함께 쓰는 판정이다
// (Docs/Design/Ignis 14.7.4·14.19.7절). 계산은 모두 double이다.
namespace rocks::lightmap_uv {

// UV나 texel 좌표의 점과 삼각형이다.
struct UvPoint {
    double x = 0.0;
    double y = 0.0;
};

struct UvTriangle {
    UvPoint uv[3];
};

// 검사할 UV 채널 하나다. indices는 uvs 안의 번호 셋씩이다.
struct UvMesh {
    Span<const Vec2> uvs{};
    Span<const uint32> indices{};

    uint32 TriangleCount() const noexcept {
        return static_cast<uint32>(indices.Size() / 3);
    }

    UvTriangle Triangle(uint32 triangle) const noexcept {
        UvTriangle out;
        for (uint32 k = 0; k < 3; ++k) {
            const Vec2& uv = uvs[indices[3 * static_cast<usize>(triangle) + k]];
            out.uv[k] = UvPoint{static_cast<double>(uv.x), static_cast<double>(uv.y)};
        }

        return out;
    }
};

// 삼각형 표시 bit다. 짝 판정과 texel 판정이 따로 적는다.
inline constexpr uint8 PairMark = 1;
inline constexpr uint8 TexelMark = 2;

// a→b에서 본 p의 외적이다.
inline double EdgeCross(const UvPoint& a, const UvPoint& b, const UvPoint& p) noexcept {
    return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
}

// 부호 있는 두 배 넓이다.
inline double TwiceArea(const UvTriangle& tri) noexcept {
    return EdgeCross(tri.uv[0], tri.uv[1], tri.uv[2]);
}

inline bool IsFinite(const UvTriangle& tri) noexcept {
    for (const UvPoint& uv : tri.uv) {
        if (!math::IsFinite(uv.x) || !math::IsFinite(uv.y)) {
            return false;
        }
    }

    return true;
}

// UE 무게중심 (A + B + C) / 3.0f다(TVector2::operator/는 역수를 곱한다).
inline UvPoint Centroid(const UvTriangle& tri) noexcept {
    constexpr double Scale = 1.0 / 3.0;
    const double x = tri.uv[0].x + tri.uv[1].x + tri.uv[2].x;
    const double y = tri.uv[0].y + tri.uv[1].y + tri.uv[2].y;
    return UvPoint{x * Scale, y * Scale};
}

// 성분 하나라도 [−0.001, 1.001] 밖인지다(UE AreUVsOutOfRange).
bool IsOutOfRange(const UvTriangle& tri) noexcept;

// UV 0–1을 [offset, offset + scale]에 놓는다.
inline UvTriangle ToTexels(const UvTriangle& tri, double scale, double offset) noexcept {
    UvTriangle out;
    for (uint32 k = 0; k < 3; ++k) {
        out.uv[k] = UvPoint{tri.uv[k].x * scale + offset, tri.uv[k].y * scale + offset};
    }

    return out;
}

// 가로 구간이다. low > high면 비었다.
struct UvInterval {
    double low = 1.0;
    double high = 0.0;

    bool IsEmpty() const noexcept {
        return low > high;
    }

    void Add(double x) noexcept {
        const bool isFirst = IsEmpty();
        low = isFirst ? x : math::Min(low, x);
        high = isFirst ? x : math::Max(high, x);
    }
};

// 삼각형에서 y가 [bottom, top]인 부분의 x 구간이다. 그 부분은 볼록이므로 구간 안의 x에는 모두
// 점이 있다.
inline UvInterval IntervalInBand(const UvTriangle& tri, double bottom, double top) noexcept {
    UvInterval out;
    const double borders[] = {bottom, top};
    for (uint32 k = 0; k < 3; ++k) {
        const UvPoint& p = tri.uv[k];
        const UvPoint& q = tri.uv[(k + 1) % 3];
        if (p.y >= bottom && p.y <= top) {
            out.Add(p.x);
        }

        for (const double y : borders) {
            if ((p.y < y) != (q.y < y)) {
                out.Add(p.x + (q.x - p.x) * ((y - p.y) / (q.y - p.y)));
            }
        }
    }

    return out;
}

// 격자 축 하나에서 중심이 [low, high]일 수 있는 칸의 범위 [first, end)다. 양쪽으로 한 칸
// 넉넉하다.
struct TexelRange {
    uint32 first = 0;
    uint32 end = 0;
};

inline TexelRange TexelRangeOf(double low, double high, uint32 side) noexcept {
    const double limit = static_cast<double>(side);
    return TexelRange{static_cast<uint32>(math::Clamp(low - 1.0, 0.0, limit)),
                      static_cast<uint32>(math::Clamp(high + 2.0, 0.0, limit))};
}

// tri를 reach만큼 넓힌 상자가 닿는 줄이다. 상자가 격자 옆으로 벗어났으면 비어 있다.
inline TexelRange RowRangeOf(const UvTriangle& tri, double reach, uint32 side) noexcept {
    const double left = math::Min(tri.uv[0].x, math::Min(tri.uv[1].x, tri.uv[2].x));
    const double right = math::Max(tri.uv[0].x, math::Max(tri.uv[1].x, tri.uv[2].x));
    const TexelRange columns = TexelRangeOf(left - reach, right + reach, side);
    if (columns.first == columns.end) {
        return TexelRange{};
    }

    const double low = math::Min(tri.uv[0].y, math::Min(tri.uv[1].y, tri.uv[2].y));
    const double high = math::Max(tri.uv[0].y, math::Max(tri.uv[1].y, tri.uv[2].y));
    return TexelRangeOf(low - reach, high + reach, side);
}

// 변 위에 놓인 칸 중심을 어떻게 볼지다. 어느 쪽이든 맞닿은 이웃은 같은 칸을 덮지 않는다.
enum class EdgeCenters {
    // 안이 아니다(굽기 전 검사). 사각형의 대각선이 중심을 지나면 그 칸은 비어 있다.
    Outside,
    // 변을 나눠 쓰는 두 삼각형 가운데 하나의 안이다(표시). 대각선도 빠짐없이 덮는다.
    OneSide
};

// sign이 두 배 넓이의 부호인 삼각형의 변 a→b에서 p가 안쪽인지다.
template <EdgeCenters Edges>
bool IsInsideEdge(const UvPoint& a, const UvPoint& b, double sign, const UvPoint& p) noexcept {
    if constexpr (Edges == EdgeCenters::Outside) {
        return EdgeCross(a, b, p) * sign > 0.0;
    } else {
        // 끝점의 차례를 맞춰 셈한다. 나눠 쓰는 변의 두 값이 부호만 다르므로 반올림도 양쪽에서 같다.
        const bool isForward = a.x < b.x || (a.x == b.x && a.y < b.y);
        const double cross = isForward ? EdgeCross(a, b, p) * sign : EdgeCross(b, a, p) * -sign;
        return cross > 0.0 || (cross == 0.0 && isForward == (sign > 0.0));
    }
}

// 중심이 tri(texel 좌표)의 안쪽인 칸마다 visit(row, column)을 부른다. visited에 살펴본 줄과
// 칸의 수를 더한다(줄마다의 구간만 보므로 비스듬하고 가는 삼각형도 줄 수에 비례한다).
template <EdgeCenters Edges, typename Visit>
void VisitCoveredTexels(const UvTriangle& tri, uint32 side, uint64& visited,
                        Visit&& visit) noexcept {
    if (!IsFinite(tri)) {
        return;
    }

    const UvPoint& a = tri.uv[0];
    const UvPoint& b = tri.uv[1];
    const UvPoint& c = tri.uv[2];
    const double area = TwiceArea(tri);
    if (area == 0.0) {
        return;
    }

    const double sign = area < 0.0 ? -1.0 : 1.0;
    const TexelRange rows = RowRangeOf(tri, 0.0, side);
    visited += rows.end - rows.first;
    for (uint32 row = rows.first; row < rows.end; ++row) {
        const double y = row + 0.5;
        const UvInterval span = IntervalInBand(tri, y, y);
        if (span.IsEmpty()) {
            continue;
        }

        const TexelRange columns = TexelRangeOf(span.low, span.high, side);
        visited += columns.end - columns.first;
        for (uint32 column = columns.first; column < columns.end; ++column) {
            const UvPoint center{column + 0.5, y};
            if (IsInsideEdge<Edges>(a, b, sign, center) &&
                IsInsideEdge<Edges>(b, c, sign, center) &&
                IsInsideEdge<Edges>(c, a, sign, center)) {
                visit(row, column);
            }
        }
    }
}

// 중심에서 두 축 모두 reach 안에 tri의 점이 있는 칸마다 visit(row, column)을 부른다(쌍선형 표집이
// 읽는 칸 — reach가 1이면 한 texel). visited는 위와 같다.
template <typename Visit>
void VisitReadTexels(const UvTriangle& tri, uint32 side, double reach, uint64& visited,
                     Visit&& visit) noexcept {
    if (!IsFinite(tri)) {
        return;
    }

    const TexelRange rows = RowRangeOf(tri, reach, side);
    visited += rows.end - rows.first;
    for (uint32 row = rows.first; row < rows.end; ++row) {
        const double y = row + 0.5;
        const UvInterval span = IntervalInBand(tri, y - reach, y + reach);
        if (span.IsEmpty()) {
            continue;
        }

        const TexelRange columns = TexelRangeOf(span.low - reach, span.high + reach, side);
        visited += columns.end - columns.first;
        for (uint32 column = columns.first; column < columns.end; ++column) {
            const double x = column + 0.5;
            if (x + reach >= span.low && x - reach <= span.high) {
                visit(row, column);
            }
        }
    }
}

// CheckLightmapUvs가 겹침을 찾을 메시인지만 본다. 참이면 marked(삼각형 수만큼, 0으로 시작)에
// 겹친 삼각형이 둘 이상 표시된다(전부는 아니다). 모든 UV가 범위 안이어야 한다: 그러면 512 격자가
// 깨끗할 때 짝 판정이 삼각형 수에 비례한다. 오류: 할당 실패.
Result<bool> FindUvOverlap(const UvMesh& mesh, Allocator& scratch, Span<uint8> marked) noexcept;

// FindLightmapUvTexels와 같고, 겹침과 여백이 저마다 살펴보는 칸의 상한을 준다(시험만 낮춘다).
ROCKS_MESHTOOLS_API Result<void> FindTexelsWithin(const LightmapUvSurface& surface,
                                                  uint32 resolution, uint64 workLimit,
                                                  LightmapUvTexels& out) noexcept;

} // namespace rocks::lightmap_uv

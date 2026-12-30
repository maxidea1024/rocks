#pragma once

#include "PlumeUvQuadTree.h"

#include <Base/Types.h>
#include <Core/Error.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>

// UV 매핑 만들기·찾기다(UE FQuadTreeBuildHelper·FQuadTreeQueryHelper — Docs/Design/Plume/
// 09-DataPorts/09.20.9-Pu8g3UvMapping.ko.md "매핑 만들기"·"찾기"). 메시 종류마다 다른 정점 읽기는
// accessor가 맡는다: uv(triangle, corner) → Vec2d(index triangle·3 + corner 정점의 UV — float 값을
// 넓힘). StaticMesh 포트와 SkeletalMesh 포트(PU8g4)가 같이 쓴다. 계산은 double이다(UE FVector2D).
namespace rocks {

// 퇴화 UV 삼각형 넓이 기준이다(UE SMALL_NUMBER).
inline constexpr double PlumeUvDegenerateArea = 1.0e-8;
// 결과 없음이다(UE INDEX_NONE).
inline constexpr int32 PlumeUvNoTriangle = -1;

// 점 p의 삼각형 a·b·c 무게중심이다(UE FMath::GetBaryCentric2D — 결과 범위는 [0, 1] 밖일 수 있다).
inline Vec3d PlumeUvBarycentric(const Vec2d& p, const Vec2d& a, const Vec2d& b,
                                const Vec2d& c) noexcept {
    const double u = ((b.y - c.y) * (p.x - c.x) + (c.x - b.x) * (p.y - c.y)) /
                     ((b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y));
    const double v = ((c.y - a.y) * (p.x - c.x) + (a.x - c.x) * (p.y - c.y)) /
                     ((b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y));
    return Vec3d(u, v, 1.0 - u - v);
}

// 삼각형 a·b·c가 box와 겹치는가다(삼각형 AABB 검사 뒤 세 변의 분리축 검사). 폭·높이가 모두 0이
// 아니면 UE NormalizedAabbTriangleOverlap(정규화한 [0, 1]² — bit 같음), 폭이나 높이가 0이면 box를
// 그대로 쓴 같은 검사다(UE는 scale이 무한이 되어 늘 겹침 — PUD349 고침).
ROCKS_ENGINEPLUME_API bool PlumeUvTriangleOverlapsBox(const Vec2d& a, const Vec2d& b,
                                                      const Vec2d& c,
                                                      const Box2<double>& box) noexcept;

// triangleCount개 삼각형을 tree에 넣는다(UE FQuadTreeBuildHelper::Build — 0부터 차례로). UV 넓이가
// PlumeUvDegenerateArea보다 작은 삼각형과 UV가 유한하지 않은 삼각형은 건너뛴다(UE는 NaN box를
// 넣지만 찾기 좌표가 NaN이라 결과에 나오지 않는다 — 같은 결과). 오류: 할당 실패 OutOfMemory(tree는
// 버린다).
template <class Accessor>
Result<void> PlumeBuildUvQuadTree(PlumeUvQuadTree& tree, int32 triangleCount,
                                  const Accessor& uv) noexcept {
    for (int32 triangle = 0; triangle < triangleCount; ++triangle) {
        const Vec2d corners[3] = {uv(triangle, 0), uv(triangle, 1), uv(triangle, 2)};
        if (!corners[0].IsFinite() || !corners[1].IsFinite() || !corners[2].IsFinite()) {
            continue;
        }

        const Vec2d first = corners[1] - corners[0];
        const Vec2d second = corners[2] - corners[0];
        const double cross = first.x * second.y - first.y * second.x;
        if ((cross < 0.0 ? -cross : cross) < PlumeUvDegenerateArea) {
            continue;
        }

        auto box = Box2<double>::TryFromPoints(Span<const Vec2d>(corners));
        if (!box) {
            continue;
        }

        if (auto inserted = tree.Insert(triangle, box.Value()); !inserted) {
            return inserted;
        }
    }

    return Result<void>::Success();
}

// 점 uv를 덮는 첫 삼각형이다(UE FindFirstTriangle(uv, tolerance)): box (uv, uv)로 방문하며 좌표의
// 최소 > −tolerance이고 최대 < 1 + tolerance(float 합 — UE 식)인 첫 삼각형과 그 좌표. 없으면
// PlumeUvNoTriangle이고 bary는 그대로다.
template <class Accessor>
int32 PlumeFindUvTriangleAt(const PlumeUvQuadTree& tree, const Accessor& uv, const Vec2d& point,
                            float tolerance, Vec3d& bary) noexcept {
    const double low = static_cast<double>(-tolerance);
    const double high = static_cast<double>(1.0f + tolerance);
    int32 found = PlumeUvNoTriangle;
    tree.VisitElements(Box2<double>(point, point), [&](int32 triangle) noexcept {
        const Vec3d coord =
            PlumeUvBarycentric(point, uv(triangle, 0), uv(triangle, 1), uv(triangle, 2));
        const double smallest = coord.x < coord.y ? (coord.x < coord.z ? coord.x : coord.z)
                                                  : (coord.y < coord.z ? coord.y : coord.z);
        const double largest = coord.x > coord.y ? (coord.x > coord.z ? coord.x : coord.z)
                                                 : (coord.y > coord.z ? coord.y : coord.z);
        if (smallest > low && largest < high) {
            found = triangle;
            bary = coord;
            return false;
        }

        return true;
    });
    return found;
}

// box에 겹치는 첫 삼각형과 box 중심의 그 좌표다(UE FindFirstTriangle(box)). 없으면
// PlumeUvNoTriangle이고 bary는 그대로다.
template <class Accessor>
int32 PlumeFindUvTriangleIn(const PlumeUvQuadTree& tree, const Accessor& uv,
                            const Box2<double>& box, Vec3d& bary) noexcept {
    const Vec2d center = box.Center();
    int32 found = PlumeUvNoTriangle;
    tree.VisitElements(box, [&](int32 triangle) noexcept {
        const Vec2d a = uv(triangle, 0);
        const Vec2d b = uv(triangle, 1);
        const Vec2d c = uv(triangle, 2);
        if (!PlumeUvTriangleOverlapsBox(a, b, c, box)) {
            return true;
        }

        bary = PlumeUvBarycentric(center, a, b, c);
        found = triangle;
        return false;
    });
    return found;
}

} // namespace rocks

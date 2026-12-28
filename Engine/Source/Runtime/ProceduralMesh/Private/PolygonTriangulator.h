#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>

namespace rocks::detail {

// 구멍이 있는 다각형을 귀 자르기로 삼각형으로 나눈다(Docs/Design/DynamicMesh 3.5절 4·5단계). 구멍은
// 바깥 다각형과 다리로 이어 줄 하나로 만든다. 객체 하나를 다각형마다 다시 쓴다.
//
// 사용 예:
//   PolygonTriangulator triangulator(points, allocator);
//   if (auto begun = triangulator.Begin(outer); !begun) { return begun; }
//   // 구멍은 가장 오른쪽 점의 x가 큰 것부터 더한다.
//   auto joined = triangulator.AddHole(hole);
//   auto clipped = triangulator.Clip(triangles);
class PolygonTriangulator {
public:
    // points는 번호로 찾는 자리다. 이 객체보다 오래 살아야 한다.
    PolygonTriangulator(Span<const Vec2d> points, Allocator& allocator) noexcept
        : points_(points), ring_(allocator), joined_(allocator), before_(allocator),
          after_(allocator) {
    }

    // 바깥 다각형(반시계 방향 번호)으로 새로 시작한다.
    Result<void> Begin(Span<const uint32> outer) noexcept;

    // 구멍(반시계 방향 번호)을 바깥 줄에 잇는다. 이을 점을 찾지 못하면(바깥 다각형 밖의 구멍)
    // false고 줄은 그대로다.
    Result<bool> AddHole(Span<const uint32> hole) noexcept;

    // 삼각형을 반시계 방향 번호 셋씩 triangles에 채운다(앞 내용은 지운다). 나눌 수 없으면(꼬인
    // 다각형) false고 triangles의 내용은 뜻이 없다.
    Result<bool> Clip(Array<uint32>& triangles) noexcept;

private:
    static constexpr usize NoCorner = NumericLimits<usize>::Max();

    const Vec2d& PointAt(usize corner) const noexcept {
        return points_[ring_[corner]];
    }

    usize FindBridge(const Vec2d& target) const noexcept;
    bool OpensToward(usize corner, const Vec2d& target) const noexcept;
    bool IsEar(usize corner, bool allowTouching) const noexcept;

    Span<const Vec2d> points_;
    // 다리로 이은 줄이다. 다리의 두 끝은 두 번씩 나온다.
    Array<uint32> ring_;
    Array<uint32> joined_;
    // 귀를 자르는 동안 남은 꼭짓점의 앞뒤 자리다.
    Array<usize> before_;
    Array<usize> after_;
};

} // namespace rocks::detail

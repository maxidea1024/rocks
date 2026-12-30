#pragma once

#include "SliceLoops.h"

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>

namespace rocks::detail {

// 다듬어 도는 방향을 맞춘 다각형들과 그 포함 관계다(Docs/Design/DynamicMesh 3.5절 3·4단계).
class SlicePolygonSet {
public:
    // 구멍이 아닌 다각형의 부모 값이다.
    static constexpr usize NoParent = NumericLimits<usize>::Max();

    // points는 끝점 번호로 찾는 평면 위의 자리다. 이 객체보다 오래 살아야 한다.
    SlicePolygonSet(Span<const Vec2d> points, Allocator& allocator) noexcept
        : points_(points), corners_(allocator), polygons_(allocator) {
    }

    // 줄을 다듬어 넣고 포함 관계를 정한다. 넓이가 없는 줄은 넣지 않는다. 한 번만 부른다.
    Result<void> Build(const SliceLoopSet& loops) noexcept;

    usize Count() const noexcept {
        return polygons_.Size();
    }

    // 반시계 방향으로 놓은 끝점 번호다.
    Span<const uint32> Corners(usize polygon) const noexcept {
        return corners_.View().Slice(polygons_[polygon].first, polygons_[polygon].count);
    }

    // 이 다각형이 구멍이면 자기를 바로 둘러싼 다각형, 아니면 NoParent다.
    usize Parent(usize polygon) const noexcept {
        return polygons_[polygon].parent;
    }

    // 메울 바깥 윤곽이면 true다. 구멍과, 겹친 다른 다각형에 지워진 다각형은 아니다.
    bool IsOutline(usize polygon) const noexcept {
        return !polygons_[polygon].dropped && polygons_[polygon].parent == NoParent;
    }

private:
    struct Polygon {
        usize first = 0;
        usize count = 0;
        double area = 0.0;
        Vec2d low;
        Vec2d high;
        // 다각형 안의 점이다. 포함 관계를 이 점으로 본다.
        Vec2d inside;
        usize parent = NoParent;
        // 이 다각형을 둘러싼 다각형 수다.
        usize depth = 0;
        // 줄이 이은 방향으로 시계 방향이면 true다.
        bool clockwise = false;
        bool dropped = false;
    };

    Result<void> AddLoop(Span<const uint32> loop, Array<uint32>& distinct) noexcept;
    Result<void> KeepDistinct(Span<const uint32> loop, Array<uint32>& distinct) const noexcept;
    Result<void> KeepCorners(Span<const uint32> distinct) noexcept;
    double DoubleArea(usize first, usize count) const noexcept;
    void ReverseCorners(usize first, usize count) noexcept;
    void MeasurePolygon(Polygon& polygon) const noexcept;
    Vec2d FindInsidePoint(const Polygon& polygon) const noexcept;
    bool Contains(const Polygon& polygon, const Vec2d& point) const noexcept;
    // polygon이 통째로 larger 안에 있으면 true다. 테두리에 닿은 것은 안이다. 서로 가로지르는 두
    // 다각형은 어느 쪽도 안이 아니다.
    bool Encloses(const Polygon& larger, const Polygon& polygon) const noexcept;
    bool IsNearBorder(const Polygon& polygon, const Vec2d& point) const noexcept;
    bool BordersCross(const Polygon& a, const Polygon& b) const noexcept;
    bool Coincides(const Polygon& larger, const Polygon& polygon) const noexcept;
    bool DropCoincident(usize polygon) noexcept;
    void FindParents() noexcept;

    Span<const Vec2d> points_;
    Array<uint32> corners_;
    Array<Polygon> polygons_;
};

} // namespace rocks::detail

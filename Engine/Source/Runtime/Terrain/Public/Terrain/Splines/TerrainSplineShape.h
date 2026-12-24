#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Result.h>
#include <Terrain/Splines/TerrainSplineCurvePoint.h>
#include <Terrain/Splines/TerrainSplineNetwork.h>

namespace rocks {

// 한 지형 spline 모두의 계산한 모양이다(Docs/Design/Terrain 8.12.2절). 그리기, 고르기, 래스터가
// 같은 점을 쓴다. 저장하지 않고 값(TerrainSplineNetwork)에서 만든다. 번호는 network와 같다.
//
// 사용 예:
//   TerrainSplineShape shape;
//   shape.Build(network);
//   for (const TerrainSplineCurvePoint& point : shape.SegmentPoints(0)) { ... }
class ROCKS_TERRAIN_API TerrainSplineShape {
public:
    TerrainSplineShape() noexcept;

    // network에서 다시 만든다. 없어진 점, 유한하지 않은 값이 있는 점과 그것에 이은 segment는 비우고
    // 센다 (SkippedCount). 오류: 할당 실패(비운다).
    Result<void> Build(const TerrainSplineNetwork& network) noexcept;

    void Clear() noexcept;

    usize PointCount() const noexcept {
        return points_.Size();
    }

    usize SegmentCount() const noexcept {
        return segmentEnds_.Size();
    }

    // 점 하나의 모양이다. 그 점이 없어졌거나 값이 유한하지 않으면 null이다. 범위 밖은 Fatal이다.
    const TerrainSplineCurvePoint* Point(usize point) const noexcept;

    // segment를 나눈 점들이다. 만들지 못한 segment는 비어 있다. 범위 밖은 Fatal이다.
    Span<const TerrainSplineCurvePoint> SegmentPoints(usize segment) const noexcept;

    // 만들지 못한 점과 segment의 수다.
    usize SkippedCount() const noexcept {
        return skipped_;
    }

    // 모든 점과 감쇠가 끝나는 자리(높이와 칠)를 담는 상자다. 아무것도 없으면 빈 상자다.
    const Box<double>& Bounds() const noexcept {
        return bounds_;
    }

    // segment 하나의 같은 상자다. 만들지 못했으면 빈 상자다.
    Box<double> SegmentBounds(usize segment) const noexcept;

private:
    struct PointShape {
        TerrainSplineCurvePoint shape;
        bool isValid = false;
    };

    Array<PointShape> points_;
    Array<TerrainSplineCurvePoint> segmentPoints_;
    // segment i의 점은 segmentPoints_의 [segmentEnds_[i − 1], segmentEnds_[i])다.
    Array<usize> segmentEnds_;
    Box<double> bounds_ = Box<double>::Empty();
    usize skipped_ = 0;
};

} // namespace rocks

#pragma once

#include <Core/Containers/Array.h>
#include <TextLayout/GlyphGeometry.h>

// 윤곽의 교차 풀기가 쓰는 곡선 계산이다(Docs/Design/Font 14.8절).
namespace rocks::text::detail {

// 좌표 축이다. 광선과 단조 조각의 풀이가 축을 바꿔 가며 쓴다.
enum class OutlineAxis : uint8 {
    X,
    Y
};

struct OutlinePoint {
    double x = 0.0;
    double y = 0.0;

    double Get(OutlineAxis axis) const noexcept {
        return axis == OutlineAxis::X ? x : y;
    }
};

inline OutlinePoint operator+(const OutlinePoint& a, const OutlinePoint& b) noexcept {
    return {a.x + b.x, a.y + b.y};
}

inline OutlinePoint operator-(const OutlinePoint& a, const OutlinePoint& b) noexcept {
    return {a.x - b.x, a.y - b.y};
}

inline OutlinePoint operator*(const OutlinePoint& a, double scale) noexcept {
    return {a.x * scale, a.y * scale};
}

inline double Cross(const OutlinePoint& a, const OutlinePoint& b) noexcept {
    return a.x * b.y - a.y * b.x;
}

inline double Dot(const OutlinePoint& a, const OutlinePoint& b) noexcept {
    return a.x * b.x + a.y * b.y;
}

// 두 점이 distance 안에 있는지다.
inline bool IsWithin(const OutlinePoint& a, const OutlinePoint& b, double distance) noexcept {
    const OutlinePoint delta = a - b;
    return Dot(delta, delta) <= distance * distance;
}

// edge 하나의 곡선이다. points는 degree + 1개다.
struct OutlineCurve {
    OutlinePoint points[4] = {};
    uint32 degree = 1;
    // 원본의 윤곽 번호다.
    uint32 contour = 0;
    // 구간 dt의 곡선이 현에서 벗어나는 거리는 bend · dt²를 넘지 않는다.
    double bend = 0.0;

    const OutlinePoint& Start() const noexcept {
        return points[0];
    }

    const OutlinePoint& End() const noexcept {
        return points[degree];
    }

    // t가 0과 1이면 끝점을 그대로 준다.
    OutlinePoint At(double t) const noexcept;
    OutlinePoint DerivativeAt(double t) const noexcept;
    // [t0, t1] 구간의 제어점을 out에 쓴다(degree + 1개).
    void Section(double t0, double t1, OutlinePoint (&out)[4]) const noexcept;
};

// x와 y가 모두 단조인 곡선의 구간이다. 이어진 구간은 끝점을 똑같이 나눠 가진다.
struct OutlineSpan {
    uint32 curve = 0;
    double t0 = 0.0;
    double t1 = 1.0;
    OutlinePoint p0 = {};
    OutlinePoint p1 = {};

    double Low(OutlineAxis axis) const noexcept {
        return p0.Get(axis) < p1.Get(axis) ? p0.Get(axis) : p1.Get(axis);
    }

    double High(OutlineAxis axis) const noexcept {
        return p0.Get(axis) < p1.Get(axis) ? p1.Get(axis) : p0.Get(axis);
    }
};

// 윤곽의 곡선과 그 단조 구간이다.
struct OutlineCurves {
    explicit OutlineCurves(Allocator& allocator) noexcept : curves(allocator), spans(allocator) {
    }

    Array<OutlineCurve> curves;
    Array<OutlineSpan> spans;
};

// geometry의 edge를 곡선과 구간으로 바꾼다. 한 점으로 줄어든 edge는 빼고, 제어점이 한 직선 위에
// 있는 edge는 선분으로 바꾼다. 점의 수나 edge 종류가 맞지 않거나 좌표가 int16 범위를 넘으면
// 거짓이다. 오류: 할당 실패 OutOfMemory.
Result<bool> BuildOutlineCurves(const GlyphGeometry& geometry, OutlineCurves& out) noexcept;

// 구간에서 axis 좌표가 value인 t다. value가 구간 안에 있어야 한다.
double SolveOutlineSpan(const OutlineCurve& curve, const OutlineSpan& span, OutlineAxis axis,
                        double value) noexcept;

} // namespace rocks::text::detail

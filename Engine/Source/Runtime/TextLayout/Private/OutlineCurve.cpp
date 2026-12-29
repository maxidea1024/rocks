// 윤곽의 교차 풀기가 쓰는 곡선 계산이다(Docs/Design/Font 14.8절 1항).
#include "OutlineCurve.h"

#include <Base/InitializerList.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/PolynomialRoots.h>
#include <Platform/PlatformMath.h>

namespace rocks::text::detail {

namespace {

// 받아들이는 좌표의 절댓값이다. 글꼴 파일의 좌표는 int16이다.
constexpr double MaxOutlineCoordinate = 32768.0;

constexpr uint32 MaxCurveDegree = 3;

// 곡선 하나를 나누는 극값의 최대 수(3차에서 축마다 둘)다.
constexpr usize MaxCurveExtrema = 4;

// 구간의 t를 푸는 반복의 상한이다. 앞의 할선이 느리면 이분이 대신해 double의 한계까지 좁힌다.
constexpr int32 MaxSolveSteps = 100;

// t를 이만큼 좁히면 멈춘다. 가장 긴 edge에서도 좌표 차이가 1e-8 단위 아래다.
constexpr double SolveTolerance = 1.0e-13;

double Length(const OutlinePoint& vector) noexcept {
    return platform::PlatformMath::Sqrt(Dot(vector, vector));
}

bool IsSamePoint(const OutlinePoint& a, const OutlinePoint& b) noexcept {
    return a.x == b.x && a.y == b.y;
}

// 제어점이 모두 끝점을 잇는 직선 위, 두 끝점 사이에 있는지다. 밖으로 나갔다 돌아오는 것은 곡선으로
// 두어 극값에서 나눈다.
bool IsStraight(const OutlineCurve& curve) noexcept {
    const OutlinePoint chord = curve.End() - curve.Start();
    const double length = Dot(chord, chord);
    if (length == 0.0) {
        return false;
    }

    for (uint32 index = 1; index < curve.degree; ++index) {
        const OutlinePoint offset = curve.points[index] - curve.Start();
        const double along = Dot(offset, chord);
        if (Cross(chord, offset) != 0.0 || along < 0.0 || along > length) {
            return false;
        }
    }

    return true;
}

double BendOf(const OutlineCurve& curve) noexcept {
    // 현에서 벗어나는 거리는 |2차 도함수의 최댓값| · dt² / 8 아래다.
    constexpr double QuadraticScale = 2.0 / 8.0;
    constexpr double CubicScale = 6.0 / 8.0;
    if (curve.degree == 1) {
        return 0.0;
    }

    const OutlinePoint first = curve.points[0] - curve.points[1] * 2.0 + curve.points[2];
    if (curve.degree == 2) {
        return Length(first) * QuadraticScale;
    }

    const OutlinePoint second = curve.points[1] - curve.points[2] * 2.0 + curve.points[3];
    return math::Max(Length(first), Length(second)) * CubicScale;
}

// 두 축의 극값인 t를 오름차순으로 out에 쓰고 수를 돌려준다.
usize FindExtrema(const OutlineCurve& curve, double (&out)[MaxCurveExtrema]) noexcept {
    usize count = 0;
    for (const OutlineAxis axis : {OutlineAxis::X, OutlineAxis::Y}) {
        const double p0 = curve.points[0].Get(axis);
        const double p1 = curve.points[1].Get(axis);
        const double p2 = curve.points[2].Get(axis);
        if (curve.degree == 2) {
            const double derivative[2] = {p1 - p0, p0 - p1 * 2.0 + p2};
            double roots[1];
            const usize found = math::FindPolynomialRootsInRange<1>(derivative, 0.0, 1.0, roots);
            for (usize index = 0; index < found; ++index) {
                out[count++] = roots[index];
            }
        } else if (curve.degree == 3) {
            const double p3 = curve.points[3].Get(axis);
            const double derivative[3] = {p1 - p0, (p0 - p1 * 2.0 + p2) * 2.0,
                                          p3 - p0 + (p1 - p2) * 3.0};
            double roots[2];
            const usize found = math::FindPolynomialRootsInRange<2>(derivative, 0.0, 1.0, roots);
            for (usize index = 0; index < found; ++index) {
                out[count++] = roots[index];
            }
        }
    }

    algo::Sort(Span<double>(out, count));
    return count;
}

} // namespace

OutlinePoint OutlineCurve::At(double t) const noexcept {
    if (t <= 0.0) {
        return Start();
    }

    if (t >= 1.0) {
        return End();
    }

    const double u = 1.0 - t;
    switch (degree) {
    case 1:
        return points[0] * u + points[1] * t;
    case 2:
        return points[0] * (u * u) + points[1] * (2.0 * u * t) + points[2] * (t * t);
    default:
        return points[0] * (u * u * u) + points[1] * (3.0 * u * u * t) +
               points[2] * (3.0 * u * t * t) + points[3] * (t * t * t);
    }
}

OutlinePoint OutlineCurve::DerivativeAt(double t) const noexcept {
    const double u = 1.0 - t;
    switch (degree) {
    case 1:
        return points[1] - points[0];
    case 2:
        return (points[1] - points[0]) * (2.0 * u) + (points[2] - points[1]) * (2.0 * t);
    default:
        return (points[1] - points[0]) * (3.0 * u * u) + (points[2] - points[1]) * (6.0 * u * t) +
               (points[3] - points[2]) * (3.0 * t * t);
    }
}

void OutlineCurve::Section(double t0, double t1, OutlinePoint (&out)[4]) const noexcept {
    out[0] = At(t0);
    out[degree] = At(t1);
    // 안쪽 제어점은 끝의 접선에서 나온다(같은 곡선을 [t0, t1]로 다시 매긴 것이다).
    const double length = t1 - t0;
    if (degree == 2) {
        out[1] = out[0] + DerivativeAt(t0) * (length / 2.0);
    } else if (degree == 3) {
        out[1] = out[0] + DerivativeAt(t0) * (length / 3.0);
        out[2] = out[3] - DerivativeAt(t1) * (length / 3.0);
    }
}

Result<bool> BuildOutlineCurves(const GlyphGeometry& geometry, OutlineCurves& out) noexcept {
    out.curves.Clear();
    out.spans.Clear();
    usize edge = 0;
    usize point = 0;
    for (usize contour = 0; contour < geometry.contourEdgeEnds.Size(); ++contour) {
        for (; edge < geometry.contourEdgeEnds[contour]; ++edge) {
            if (edge >= geometry.edgeKinds.Size()) {
                return Result<bool>::Success(false);
            }

            OutlineCurve curve;
            curve.contour = static_cast<uint32>(contour);
            curve.degree = static_cast<uint32>(geometry.edgeKinds[edge]);
            if (curve.degree < 1 || curve.degree > MaxCurveDegree ||
                point + curve.degree >= geometry.points.Size()) {
                return Result<bool>::Success(false);
            }

            bool collapsed = true;
            for (uint32 index = 0; index <= curve.degree; ++index) {
                const GeometryPoint& source = geometry.points[point + index];
                curve.points[index] = {static_cast<double>(source.x),
                                       static_cast<double>(source.y)};
                // NaN도 여기서 걸린다.
                if (!(math::Abs(curve.points[index].x) <= MaxOutlineCoordinate &&
                      math::Abs(curve.points[index].y) <= MaxOutlineCoordinate)) {
                    return Result<bool>::Success(false);
                }

                collapsed = collapsed && IsSamePoint(curve.points[index], curve.points[0]);
            }

            point += curve.degree + 1;
            if (collapsed) {
                continue;
            }

            if (curve.degree != 1 && IsStraight(curve)) {
                curve.points[1] = curve.End();
                curve.degree = 1;
            }

            curve.bend = BendOf(curve);
            double extrema[MaxCurveExtrema];
            const usize extremaCount = FindExtrema(curve, extrema);
            OutlineSpan span;
            span.curve = static_cast<uint32>(out.curves.Size());
            span.p0 = curve.Start();
            for (usize index = 0; index <= extremaCount; ++index) {
                span.t1 = index < extremaCount ? extrema[index] : 1.0;
                if (span.t1 <= span.t0) {
                    continue;
                }

                span.p1 = curve.At(span.t1);
                if (auto added = out.spans.TryPushBack(span); !added) {
                    return Result<bool>::Failure(added.Error());
                }

                span.t0 = span.t1;
                span.p0 = span.p1;
            }

            if (auto added = out.curves.TryPushBack(curve); !added) {
                return Result<bool>::Failure(added.Error());
            }
        }
    }

    return Result<bool>::Success(edge == geometry.edgeKinds.Size() &&
                                 point == geometry.points.Size());
}

double SolveOutlineSpan(const OutlineCurve& curve, const OutlineSpan& span, OutlineAxis axis,
                        double value) noexcept {
    double low = span.t0;
    double high = span.t1;
    double lowError = span.p0.Get(axis) - value;
    double highError = span.p1.Get(axis) - value;
    if (lowError == 0.0 || lowError == highError) {
        return low;
    }

    if (highError == 0.0) {
        return high;
    }

    // 할선이고, 한쪽 끝이 두 번 남으면 그 끝의 무게를 반으로 줄인다(Illinois 방법).
    int32 stuck = 0;
    double t = low;
    for (int32 step = 0; step < MaxSolveSteps && high - low > SolveTolerance; ++step) {
        t = low + (high - low) * (lowError / (lowError - highError));
        if (!(t > low && t < high)) {
            t = low + (high - low) * 0.5;
        }

        const double error = curve.At(t).Get(axis) - value;
        if (error == 0.0 || curve.degree == 1) {
            return t;
        }

        if ((error < 0.0) == (lowError < 0.0)) {
            low = t;
            lowError = error;
            highError = stuck < 0 ? highError * 0.5 : highError;
            stuck = -1;
        } else {
            high = t;
            highError = error;
            lowError = stuck > 0 ? lowError * 0.5 : lowError;
            stuck = 1;
        }
    }

    return t;
}

} // namespace rocks::text::detail

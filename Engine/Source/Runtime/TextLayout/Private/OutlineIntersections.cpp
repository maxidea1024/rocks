// 윤곽 곡선의 교점 찾기다(Docs/Design/Font 14.8절 2항). 단조 구간을 평평해질 때까지 반으로 나눠
// 선분으로 만나는 자리를 찾고, Newton으로 원래 곡선 위의 교점으로 다듬는다.
#include "OutlineIntersections.h"

#include <Base/InitializerList.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>

namespace rocks::text::detail {

namespace {

// 현에서 이만큼(글꼴 단위)만 벗어나면 선분으로 본다.
constexpr double FlatTolerance = 1.0 / 1024.0;

// 닿은 것으로 보는 거리다. 두 현의 오차보다 크고 꼭짓점을 묶는 거리보다 작다.
constexpr double TouchTolerance = 1.0 / 128.0;

// 글리프 하나에 들이는 일의 상한이다. 글자를 그리는 스레드가 부르므로 망가진 글꼴이 오래 붙잡지
// 못하게 한다. 정상 글꼴은 여기에 닿지 않는다.
constexpr usize MaxOutlineSpans = 1u << 13;
// 구간 쌍을 나누는 횟수의 합이다. 같은 edge라 건너뛴 쌍도 센다.
constexpr uint32 MaxSplitSteps = 1u << 18;
// 이웃 edge가 함께 쓰는 끝점 말고 더 있을 수 있는 교점의 수다.
constexpr usize MaxExtraHits = 1u << 11;

// 반으로 나누는 깊이의 상한이다. 가장 굽은 곡선도 이보다 먼저 평평해진다.
constexpr usize MaxSplitDepth = 48;

constexpr int32 MaxNewtonSteps = 12;

// 두 접선이 이보다 나란하면(sin) Newton을 멈춘다.
constexpr double ParallelSine = 1.0e-9;

// 곡선의 일부다. 단조라 두 끝점이 상자다.
struct Section {
    double t0 = 0.0;
    double t1 = 0.0;
    OutlinePoint p0 = {};
    OutlinePoint p1 = {};
};

struct SectionPair {
    Section a = {};
    Section b = {};
};

bool RangesTouch(double a0, double a1, double b0, double b1) noexcept {
    return math::Max(a0, a1) + TouchTolerance >= math::Min(b0, b1) &&
           math::Max(b0, b1) + TouchTolerance >= math::Min(a0, a1);
}

bool SectionsTouch(const Section& a, const Section& b) noexcept {
    return RangesTouch(a.p0.x, a.p1.x, b.p0.x, b.p1.x) &&
           RangesTouch(a.p0.y, a.p1.y, b.p0.y, b.p1.y);
}

double FlatErrorOf(const OutlineCurve& curve, const Section& section) noexcept {
    return curve.bend * math::Square(section.t1 - section.t0);
}

bool IsSameCurve(const OutlineCurve& a, const OutlineCurve& b) noexcept {
    if (a.degree != b.degree) {
        return false;
    }

    bool forward = true;
    bool backward = true;
    for (uint32 index = 0; index <= a.degree; ++index) {
        const OutlinePoint& point = a.points[index];
        const OutlinePoint& same = b.points[index];
        const OutlinePoint& mirrored = b.points[b.degree - index];
        forward = forward && point.x == same.x && point.y == same.y;
        backward = backward && point.x == mirrored.x && point.y == mirrored.y;
    }

    return forward || backward;
}

class HitFinder {
public:
    HitFinder(const OutlineCurves& outline, Array<OutlineHit>& out) noexcept
        : outline_(outline), out_(out) {
    }

    // 같은 edge라 건너뛴 쌍을 센다. 상한을 넘으면 거짓이다.
    bool Skip() noexcept {
        return ++steps_ <= MaxSplitSteps;
    }

    // 상한을 넘으면 거짓이다.
    Result<bool> Pair(const OutlineSpan& first, const OutlineSpan& second) noexcept {
        curveA_ = first.curve;
        curveB_ = second.curve;
        const OutlineCurve& a = outline_.curves[curveA_];
        const OutlineCurve& b = outline_.curves[curveB_];
        usize depth = 0;
        stack_[depth++] = {{first.t0, first.t1, first.p0, first.p1},
                           {second.t0, second.t1, second.p0, second.p1}};
        while (depth != 0) {
            const SectionPair pair = stack_[--depth];
            if (!SectionsTouch(pair.a, pair.b)) {
                continue;
            }

            if (++steps_ > MaxSplitSteps || depth + 2 > MaxSplitDepth * 2) {
                return Result<bool>::Success(false);
            }

            const double errorA = FlatErrorOf(a, pair.a);
            const double errorB = FlatErrorOf(b, pair.b);
            if (errorA <= FlatTolerance && errorB <= FlatTolerance) {
                auto added = Segments(pair);
                if (!added || !added.Value()) {
                    return added;
                }

                continue;
            }

            // 더 굽은 쪽을 나눈다.
            const bool splitA = errorA >= errorB;
            const Section& source = splitA ? pair.a : pair.b;
            const double middle = (source.t0 + source.t1) * 0.5;
            const OutlinePoint point = (splitA ? a : b).At(middle);
            const Section left{source.t0, middle, source.p0, point};
            const Section right{middle, source.t1, point, source.p1};
            stack_[depth++] = splitA ? SectionPair{right, pair.b} : SectionPair{pair.a, right};
            stack_[depth++] = splitA ? SectionPair{left, pair.b} : SectionPair{pair.a, left};
        }

        return Result<bool>::Success(true);
    }

private:
    Result<bool> Segments(const SectionPair& pair) noexcept {
        const OutlinePoint alongA = pair.a.p1 - pair.a.p0;
        const OutlinePoint alongB = pair.b.p1 - pair.b.p0;
        const OutlinePoint offset = pair.b.p0 - pair.a.p0;
        const double lengthA = Dot(alongA, alongA);
        const double lengthB = Dot(alongB, alongB);
        const double determinant = Cross(alongA, alongB);
        // 나란하지 않으면 한 점이다. 끝에서 TouchTolerance만큼 벗어난 것도 닿은 것으로 본다.
        if (determinant * determinant > lengthA * lengthB * math::Square(ParallelSine)) {
            const double u = Cross(offset, alongB) / determinant;
            const double v = Cross(offset, alongA) / determinant;
            if (IsOnSegment(u, lengthA) && IsOnSegment(v, lengthB)) {
                return Refine(pair, math::Clamp(u, 0.0, 1.0), math::Clamp(v, 0.0, 1.0));
            }
        }

        // 한쪽의 끝점이 상대 위에 있는지다(T자, 같은 선 위의 겹침, 거의 나란히 닿은 끝).
        for (const double u : {0.0, 1.0}) {
            const OutlinePoint point = u == 0.0 ? pair.a.p0 : pair.a.p1;
            const double v = Project(point, pair.b.p0, alongB, lengthB);
            if (IsWithin(point, pair.b.p0 + alongB * v, TouchTolerance)) {
                if (auto added = Refine(pair, u, v); !added || !added.Value()) {
                    return added;
                }
            }
        }

        for (const double v : {0.0, 1.0}) {
            const OutlinePoint point = v == 0.0 ? pair.b.p0 : pair.b.p1;
            const double u = Project(point, pair.a.p0, alongA, lengthA);
            if (IsWithin(point, pair.a.p0 + alongA * u, TouchTolerance)) {
                if (auto added = Refine(pair, u, v); !added || !added.Value()) {
                    return added;
                }
            }
        }

        return Result<bool>::Success(true);
    }

    static bool IsOnSegment(double t, double squaredLength) noexcept {
        const double beyond = t < 0.0 ? -t : (t > 1.0 ? t - 1.0 : 0.0);
        return beyond * beyond * squaredLength <= math::Square(TouchTolerance);
    }

    static double Project(const OutlinePoint& point, const OutlinePoint& start,
                          const OutlinePoint& along, double squaredLength) noexcept {
        return squaredLength == 0.0
                   ? 0.0
                   : math::Clamp(Dot(point - start, along) / squaredLength, 0.0, 1.0);
    }

    // 선분에서 찾은 자리를 원래 곡선의 교점으로 다듬어 더한다.
    Result<bool> Refine(const SectionPair& pair, double u, double v) noexcept {
        const OutlineCurve& a = outline_.curves[curveA_];
        const OutlineCurve& b = outline_.curves[curveB_];
        double tA = math::Lerp(pair.a.t0, pair.a.t1, u);
        double tB = math::Lerp(pair.b.t0, pair.b.t1, v);
        double best = DistanceSquared(a, b, tA, tB);
        double nextA = tA;
        double nextB = tB;
        for (int32 step = 0; step < MaxNewtonSteps && best != 0.0; ++step) {
            const OutlinePoint slopeA = a.DerivativeAt(nextA);
            const OutlinePoint slopeB = b.DerivativeAt(nextB);
            const double determinant = Cross(slopeA, slopeB);
            if (determinant * determinant <=
                Dot(slopeA, slopeA) * Dot(slopeB, slopeB) * math::Square(ParallelSine)) {
                break;
            }

            const OutlinePoint offset = b.At(nextB) - a.At(nextA);
            nextA = math::Clamp(nextA + Cross(offset, slopeB) / determinant, 0.0, 1.0);
            nextB = math::Clamp(nextB + Cross(offset, slopeA) / determinant, 0.0, 1.0);
            const double distance = DistanceSquared(a, b, nextA, nextB);
            if (!(distance < best)) {
                break;
            }

            best = distance;
            tA = nextA;
            tB = nextB;
        }

        if (!(best <= math::Square(TouchTolerance))) {
            return Result<bool>::Success(true);
        }

        // 끝점이면 그 좌표를 쓴다(원본 점은 움직이지 않는다).
        const OutlinePoint onA = a.At(tA);
        const OutlinePoint onB = b.At(tB);
        const bool endA = tA <= 0.0 || tA >= 1.0;
        const bool endB = tB <= 0.0 || tB >= 1.0;
        const OutlinePoint point = endA ? onA : (endB ? onB : (onA + onB) * 0.5);
        // 한 곡선의 이웃 구간이 나눠 가진 점은 만난 것이 아니다. 고리는 두 t 사이에서 멀어진다.
        if (curveA_ == curveB_ &&
            IsWithin(a.At((tA + tB) * 0.5), point, OutlineVertexTolerance * 2.0)) {
            return Result<bool>::Success(true);
        }

        // 평평하게 나눈 이웃 조각이 같은 점을 다시 낸 것이다.
        if (out_.Size() != 0) {
            const OutlineHit& last = out_[out_.Size() - 1];
            if (last.curveA == curveA_ && last.curveB == curveB_ && last.tA == tA &&
                last.tB == tB) {
                return Result<bool>::Success(true);
            }
        }

        if (out_.Size() >= outline_.curves.Size() + MaxExtraHits) {
            return Result<bool>::Success(false);
        }

        if (auto added = out_.TryPushBack(OutlineHit{curveA_, curveB_, tA, tB, point}); !added) {
            return Result<bool>::Failure(added.Error());
        }

        return Result<bool>::Success(true);
    }

    static double DistanceSquared(const OutlineCurve& a, const OutlineCurve& b, double tA,
                                  double tB) noexcept {
        const OutlinePoint offset = a.At(tA) - b.At(tB);
        return Dot(offset, offset);
    }

    const OutlineCurves& outline_;
    Array<OutlineHit>& out_;
    uint32 curveA_ = 0;
    uint32 curveB_ = 0;
    uint32 steps_ = 0;
    SectionPair stack_[MaxSplitDepth * 2];
};

} // namespace

Result<bool> FindOutlineHits(const OutlineCurves& outline, Array<OutlineHit>& out) noexcept {
    out.Clear();
    if (outline.spans.Size() > MaxOutlineSpans) {
        return Result<bool>::Success(false);
    }

    // 왼쪽 끝의 차례로 훑어 x가 겹치는 쌍만 본다.
    Array<uint32> order(out.GetAllocator());
    if (auto reserved = order.TryReserve(outline.spans.Size()); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    for (usize index = 0; index < outline.spans.Size(); ++index) {
        (void)order.TryPushBack(static_cast<uint32>(index));
    }

    algo::Sort(Span<uint32>(order.Data(), order.Size()), [&outline](uint32 a, uint32 b) noexcept {
        const double lowA = outline.spans[a].Low(OutlineAxis::X);
        const double lowB = outline.spans[b].Low(OutlineAxis::X);
        return lowA != lowB ? lowA < lowB : a < b;
    });

    HitFinder finder(outline, out);
    for (usize i = 0; i < order.Size(); ++i) {
        const OutlineSpan& first = outline.spans[order[i]];
        const double right = first.High(OutlineAxis::X) + TouchTolerance;
        for (usize j = i + 1; j < order.Size(); ++j) {
            const OutlineSpan& second = outline.spans[order[j]];
            if (second.Low(OutlineAxis::X) > right) {
                break;
            }

            if (!RangesTouch(first.p0.y, first.p1.y, second.p0.y, second.p1.y)) {
                continue;
            }

            if (first.curve != second.curve &&
                IsSameCurve(outline.curves[first.curve], outline.curves[second.curve])) {
                if (!finder.Skip()) {
                    return Result<bool>::Success(false);
                }

                continue;
            }

            auto found = finder.Pair(first, second);
            if (!found || !found.Value()) {
                return found;
            }
        }
    }

    return Result<bool>::Success(true);
}

} // namespace rocks::text::detail

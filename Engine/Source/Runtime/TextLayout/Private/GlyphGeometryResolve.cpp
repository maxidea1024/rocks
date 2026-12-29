// 글리프 윤곽의 교차 풀기다(Docs/Design/Font 14.8절). 교점에서 곡선을 자르고, 한쪽만 채워진 조각을
// 남겨 다시 잇는다. 계산은 double이고, 조각은 좌표가 아니라 꼭짓점 번호로 잇는다.
#include "OutlineIntersections.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <TextLayout/GlyphGeometryResolve.h>

namespace rocks::text {

namespace detail {

namespace {

constexpr uint32 InvalidIndex = NumericLimits<uint32>::Max();

// 두 조각이 같은 자리를 지나는 것으로 보는 거리다. 꼭짓점을 묶는 거리의 두 배라, 묶인 끝에서
// 출발한 같은 조각을 놓치지 않는다.
constexpr double SamePathTolerance = OutlineVertexTolerance * 2.0;

// 검사에서 원본 경계로 보는 거리(글꼴 단위)다.
constexpr double BoundaryTolerance = 1.0 / 16.0;

// 검사하는 가로 줄의 상한이다. 더 많으면 고르게 건너뛴다.
constexpr usize MaxCheckRows = 128;

// 채움이 달라 보이는 자리를 원본과 다시 견주는 횟수의 상한이다. 한 번이 모든 구간을 훑는다.
constexpr uint32 MaxNearChecks = 1u << 10;

// 회전수를 세는 자리(조각 안의 비율)다. 대칭 모양의 꼭짓점과 같은 높이를 피한다.
constexpr double SampleFraction = 0.487;

// 넓이를 재려고 조각을 나누는 수다.
constexpr int32 AreaSteps = 8;

// 꼭짓점에서 나가는 방향을 재는 자리(조각 안의 비율)다.
constexpr double DirectionFraction = 1.0 / 16.0;

// 곡선이 한 꼭짓점을 지나는 자리다.
struct Cut {
    uint32 curve = 0;
    double t = 0.0;
    uint32 vertex = 0;
};

// 자른 곡선의 한 조각이다.
struct Piece {
    uint32 curve = 0;
    double t0 = 0.0;
    double t1 = 1.0;
    uint32 start = 0;
    uint32 end = 0;
    // 같은 자리를 지나는 조각의 고리다(자기뿐이면 자기 번호).
    uint32 nextSame = 0;
    // 묶음의 대표와 방향이 같은지다. 대표가 아니면 결과에 들어가지 않는다.
    bool sameDirection = true;
    bool representative = true;
    bool kept = false;
    // 채움이 오른쪽에 오려면 뒤집어야 하는지다.
    bool reversed = false;
};

// 가로 줄이 윤곽을 지나는 자리다.
struct RowCrossing {
    double x = 0.0;
    int32 before = 0;
    int32 after = 0;
};

struct Winding {
    int32 left = 0;
    int32 right = 0;
};

// 구간이 광선의 값(반열린 구간)을 지나는지다. 이어진 두 구간 가운데 하나만 참이다.
bool Straddles(const OutlineSpan& span, OutlineAxis axis, double value) noexcept {
    return span.Low(axis) <= value && value < span.High(axis);
}

// +X 광선이 위로 가는 구간을, +Y 광선이 왼쪽으로 가는 구간을 지나면 +1이다(반시계 방향이 +1).
int32 DirectionOf(bool increasing, OutlineAxis axis) noexcept {
    return increasing == (axis == OutlineAxis::Y) ? 1 : -1;
}

double Along(const OutlinePoint& point, OutlineAxis axis) noexcept {
    return point.Get(axis == OutlineAxis::Y ? OutlineAxis::X : OutlineAxis::Y);
}

// point의 회전수다. 경계 위의 점에서는 어느 쪽 값이어도 된다.
int32 WindingAt(const OutlineCurves& outline, const OutlinePoint& point) noexcept {
    int32 winding = 0;
    for (const OutlineSpan& span : outline.spans) {
        if (!Straddles(span, OutlineAxis::Y, point.y) || span.High(OutlineAxis::X) <= point.x) {
            continue;
        }

        const OutlineCurve& curve = outline.curves[span.curve];
        if (span.Low(OutlineAxis::X) > point.x ||
            curve.At(SolveOutlineSpan(curve, span, OutlineAxis::Y, point.y)).x > point.x) {
            winding += DirectionOf(span.p1.y > span.p0.y, OutlineAxis::Y);
        }
    }

    return winding;
}

// back에서 반시계 방향으로 dir까지 도는 각에 단조인 값(0 초과 4 이하)이다. 같은 방향이면 한 바퀴다.
double TurnFrom(const OutlinePoint& back, const OutlinePoint& direction) noexcept {
    constexpr double SameDirection = 1.0e-9;
    constexpr double FullTurn = 4.0;
    const double cross = Cross(back, direction);
    const double dot = Dot(back, direction);
    const double size = math::Abs(cross) + math::Abs(dot);
    if (size == 0.0) {
        return FullTurn;
    }

    const double ratio = dot / size;
    const double turn = cross >= 0.0 ? 1.0 - ratio : 3.0 + ratio;
    return turn < SameDirection ? FullTurn : turn;
}

class OutlineResolver {
public:
    explicit OutlineResolver(Allocator& allocator) noexcept
        : outline_(allocator), corners_(allocator), vertices_(allocator), hits_(allocator),
          cuts_(allocator), pieces_(allocator), order_(allocator), degrees_(allocator),
          used_(allocator), loop_(allocator), resolvedOutline_(allocator), rows_(allocator),
          crossings_(allocator) {
    }

    // 푼 윤곽을 out에 쓴다. out은 Resolved일 때만 쓸 수 있다.
    Result<GeometryResolution> Run(const GlyphGeometry& geometry, GlyphGeometry& out) noexcept {
        constexpr auto unresolved = GeometryResolution::Unresolved;
        auto built = BuildOutlineCurves(geometry, outline_);
        if (!built) {
            return Result<GeometryResolution>::Failure(built.Error());
        }

        if (!built.Value()) {
            return Result<GeometryResolution>::Success(unresolved);
        }

        if (outline_.curves.Size() == 0) {
            return Result<GeometryResolution>::Success(GeometryResolution::Unchanged);
        }

        auto found = FindOutlineHits(outline_, hits_);
        if (!found) {
            return Result<GeometryResolution>::Failure(found.Error());
        }

        if (!found.Value()) {
            return Result<GeometryResolution>::Success(unresolved);
        }

        for (const auto step : {&OutlineResolver::MakeVertices, &OutlineResolver::MakePieces,
                                &OutlineResolver::GroupPieces, &OutlineResolver::ChoosePieces}) {
            if (auto done = (this->*step)(); !done) {
                return Result<GeometryResolution>::Failure(done.Error());
            }
        }

        if (IsUnchanged()) {
            return Result<GeometryResolution>::Success(GeometryResolution::Unchanged);
        }

        out.unitsPerEm = geometry.unitsPerEm;
        auto joined = Join(out);
        if (!joined) {
            return Result<GeometryResolution>::Failure(joined.Error());
        }

        if (!joined.Value()) {
            return Result<GeometryResolution>::Success(unresolved);
        }

        auto same = HasSameFill(out);
        if (!same) {
            return Result<GeometryResolution>::Failure(same.Error());
        }

        return Result<GeometryResolution>::Success(same.Value() ? GeometryResolution::Resolved
                                                                : unresolved);
    }

private:
    static bool IsBefore(const OutlinePoint& a, const OutlinePoint& b) noexcept {
        return a.x != b.x ? a.x < b.x : a.y < b.y;
    }

    // 원본 끝점을 꼭짓점으로 만들고 교점을 곡선의 자를 자리로 바꾼다(3항).
    Result<void> MakeVertices() noexcept {
        for (const OutlineCurve& curve : outline_.curves) {
            for (const OutlinePoint& point : {curve.Start(), curve.End()}) {
                if (auto added = corners_.TryPushBack(point); !added) {
                    return added;
                }
            }
        }

        algo::Sort(Span<OutlinePoint>(corners_.Data(), corners_.Size()), IsBefore);
        for (const OutlinePoint& point : corners_) {
            const usize count = vertices_.Size();
            if (count != 0 && vertices_[count - 1].x == point.x &&
                vertices_[count - 1].y == point.y) {
                continue;
            }

            if (auto added = vertices_.TryPushBack(point); !added) {
                return added;
            }
        }

        cornerCount_ = vertices_.Size();
        for (const OutlineHit& hit : hits_) {
            auto vertex = VertexAt(hit.point);
            if (!vertex) {
                return Result<void>::Failure(vertex.Error());
            }

            if (auto added = AddCut(hit.curveA, hit.tA, vertex.Value()); !added) {
                return added;
            }

            if (auto added = AddCut(hit.curveB, hit.tB, vertex.Value()); !added) {
                return added;
            }
        }

        algo::Sort(Span<Cut>(cuts_.Data(), cuts_.Size()), [](const Cut& a, const Cut& b) noexcept {
            return a.curve != b.curve ? a.curve < b.curve : a.t < b.t;
        });
        return Result<void>::Success();
    }

    // 원본 끝점의 번호다. 없으면 InvalidIndex다.
    uint32 CornerAt(const OutlinePoint& point, double tolerance) const noexcept {
        const Span<const OutlinePoint> corners(vertices_.Data(), cornerCount_);
        const OutlinePoint low{point.x - tolerance, point.y - tolerance};
        for (usize index = algo::LowerBound(corners, low, IsBefore);
             index < cornerCount_ && corners[index].x <= point.x + tolerance; ++index) {
            if (IsWithin(corners[index], point, tolerance)) {
                return static_cast<uint32>(index);
            }
        }

        return InvalidIndex;
    }

    Result<uint32> VertexAt(const OutlinePoint& point) noexcept {
        if (const uint32 corner = CornerAt(point, OutlineVertexTolerance); corner != InvalidIndex) {
            return Result<uint32>::Success(corner);
        }

        for (usize index = cornerCount_; index < vertices_.Size(); ++index) {
            if (IsWithin(vertices_[index], point, OutlineVertexTolerance)) {
                return Result<uint32>::Success(static_cast<uint32>(index));
            }
        }

        if (auto added = vertices_.TryPushBack(point); !added) {
            return Result<uint32>::Failure(added.Error());
        }

        return Result<uint32>::Success(static_cast<uint32>(vertices_.Size() - 1));
    }

    Result<void> AddCut(uint32 curveIndex, double t, uint32 vertex) noexcept {
        const OutlineCurve& curve = outline_.curves[curveIndex];
        const OutlinePoint& point = vertices_[vertex];
        // 자기 끝점에서 만난 것은 자르지 않는다. 멀리 갔다가 끝점으로 돌아온 자리는 자른다.
        const bool atStart = IsWithin(curve.Start(), point, OutlineVertexTolerance) &&
                             IsWithin(curve.At(t * 0.5), point, SamePathTolerance);
        const bool atEnd = IsWithin(curve.End(), point, OutlineVertexTolerance) &&
                           IsWithin(curve.At((1.0 + t) * 0.5), point, SamePathTolerance);
        if (atStart || atEnd) {
            return Result<void>::Success();
        }

        return cuts_.TryPushBack(Cut{curveIndex, t, vertex});
    }

    // 곡선을 자른다(3항). 한 점으로 줄어든 조각만 버린다.
    Result<void> MakePieces() noexcept {
        usize cut = 0;
        for (usize index = 0; index < outline_.curves.Size(); ++index) {
            const OutlineCurve& curve = outline_.curves[index];
            Piece piece;
            piece.curve = static_cast<uint32>(index);
            piece.start = CornerAt(curve.Start(), 0.0);
            const uint32 last = CornerAt(curve.End(), 0.0);
            for (;;) {
                const bool inside = cut < cuts_.Size() && cuts_[cut].curve == index;
                piece.t1 = inside ? cuts_[cut].t : 1.0;
                piece.end = inside ? cuts_[cut].vertex : last;
                if (piece.start != piece.end || !IsCollapsed(piece)) {
                    piece.nextSame = static_cast<uint32>(pieces_.Size());
                    if (auto added = pieces_.TryPushBack(piece); !added) {
                        return added;
                    }

                    piece.t0 = piece.t1;
                    piece.start = piece.end;
                }

                if (!inside) {
                    break;
                }

                ++cut;
            }
        }

        return Result<void>::Success();
    }

    OutlinePoint PointOn(const Piece& piece, double fraction) const noexcept {
        return outline_.curves[piece.curve].At(math::Lerp(piece.t0, piece.t1, fraction));
    }

    bool IsCollapsed(const Piece& piece) const noexcept {
        const OutlinePoint& point = vertices_[piece.start];
        return IsWithin(PointOn(piece, 0.25), point, SamePathTolerance) &&
               IsWithin(PointOn(piece, 0.5), point, SamePathTolerance) &&
               IsWithin(PointOn(piece, 0.75), point, SamePathTolerance);
    }

    // 두 꼭짓점과 지나는 자리가 같은 조각을 묶는다(4항).
    Result<void> GroupPieces() noexcept {
        if (auto reserved = order_.TryReserve(pieces_.Size()); !reserved) {
            return reserved;
        }

        for (usize index = 0; index < pieces_.Size(); ++index) {
            (void)order_.TryPushBack(static_cast<uint32>(index));
        }

        const auto low = [this](uint32 index) noexcept {
            return math::Min(pieces_[index].start, pieces_[index].end);
        };
        const auto high = [this](uint32 index) noexcept {
            return math::Max(pieces_[index].start, pieces_[index].end);
        };
        algo::Sort(Span<uint32>(order_.Data(), order_.Size()), [&](uint32 a, uint32 b) noexcept {
            return low(a) != low(b) ? low(a) < low(b)
                                    : (high(a) != high(b) ? high(a) < high(b) : a < b);
        });
        for (usize i = 0; i < order_.Size(); ++i) {
            Piece& first = pieces_[order_[i]];
            if (!first.representative) {
                continue;
            }

            for (usize j = i + 1; j < order_.Size() && low(order_[j]) == low(order_[i]) &&
                                  high(order_[j]) == high(order_[i]);
                 ++j) {
                Piece& second = pieces_[order_[j]];
                if (!second.representative ||
                    !IsWithin(PointOn(first, 0.5), PointOn(second, 0.5), SamePathTolerance)) {
                    continue;
                }

                const bool forward =
                    first.start == second.start &&
                    IsWithin(PointOn(first, 0.25), PointOn(second, 0.25), SamePathTolerance);
                const bool backward =
                    first.start == second.end &&
                    IsWithin(PointOn(first, 0.25), PointOn(second, 0.75), SamePathTolerance);
                if (forward || backward) {
                    second.representative = false;
                    second.sameDirection = forward;
                    second.nextSame = first.nextSame;
                    first.nextSame = order_[j];
                }
            }
        }

        return Result<void>::Success();
    }

    bool IsAlone(uint32 index) const noexcept {
        return pieces_[index].nextSame == index;
    }

    // 채움의 경계인 조각을 고른다(5·6항). 갈림 없이 이어진 조각은 양쪽 회전수가 같다.
    Result<void> ChoosePieces() noexcept {
        if (auto sized = degrees_.TryResize(vertices_.Size()); !sized) {
            return sized;
        }

        for (const Piece& piece : pieces_) {
            ++degrees_[piece.start];
            ++degrees_[piece.end];
        }

        for (usize first = 0; first < pieces_.Size();) {
            usize end = first + 1;
            while (end < pieces_.Size() && IsAlone(static_cast<uint32>(end)) &&
                   IsAlone(static_cast<uint32>(end - 1)) &&
                   pieces_[end - 1].end == pieces_[end].start &&
                   degrees_[pieces_[end].start] == 2) {
                ++end;
            }

            usize longest = first;
            double length = -1.0;
            for (usize index = first; index < end; ++index) {
                const OutlinePoint chord =
                    PointOn(pieces_[index], 1.0) - PointOn(pieces_[index], 0.0);
                if (const double squared = Dot(chord, chord); squared > length) {
                    length = squared;
                    longest = index;
                }
            }

            const Winding winding = pieces_[longest].representative
                                        ? WindingBeside(static_cast<uint32>(longest))
                                        : Winding{};
            const bool kept = (winding.left != 0) != (winding.right != 0);
            for (usize index = first; index < end; ++index) {
                pieces_[index].kept = kept;
                pieces_[index].reversed = winding.left != 0;
            }

            first = end;
        }

        return Result<void>::Success();
    }

    // 조각이 가는 방향의 왼쪽과 오른쪽 회전수다.
    Winding WindingBeside(uint32 index) const noexcept {
        const Piece& piece = pieces_[index];
        const OutlineCurve& own = outline_.curves[piece.curve];
        const double t = math::Lerp(piece.t0, piece.t1, SampleFraction);
        const OutlinePoint sample = own.At(t);
        const OutlinePoint slope = own.DerivativeAt(t);
        // 접선과 더 직각인 쪽으로 쏜다. fixed는 광선에서 변하지 않는 좌표의 축이다.
        const OutlineAxis fixed =
            math::Abs(slope.y) >= math::Abs(slope.x) ? OutlineAxis::Y : OutlineAxis::X;
        const double value = sample.Get(fixed);
        const double from = Along(sample, fixed);
        const OutlineAxis ray = fixed == OutlineAxis::Y ? OutlineAxis::X : OutlineAxis::Y;
        int32 ahead = 0;
        for (const OutlineSpan& span : outline_.spans) {
            if (!Straddles(span, fixed, value) || span.High(ray) < from - SamePathTolerance) {
                continue;
            }

            // 같은 묶음이 이 자리를 지나는 것은 아래에서 방향의 합으로 더한다.
            if (span.Low(ray) <= from + SamePathTolerance) {
                const OutlineCurve& curve = outline_.curves[span.curve];
                if (IsSampledSpan(index, span) ||
                    Along(curve.At(SolveOutlineSpan(curve, span, fixed, value)), fixed) <= from) {
                    continue;
                }
            }

            ahead += DirectionOf(span.p1.Get(fixed) > span.p0.Get(fixed), fixed);
        }

        // 묶음을 지나며 바뀌는 회전수다.
        const int32 forward = DirectionOf(slope.Get(fixed) > 0.0, fixed);
        int32 crossing = 0;
        for (uint32 member = index;;) {
            crossing += pieces_[member].sameDirection ? forward : -forward;
            member = pieces_[member].nextSame;
            if (member == index) {
                break;
            }
        }

        // 광선 앞쪽은 위로 갈 때 오른쪽, 왼쪽으로 갈 때도 오른쪽이다.
        return forward > 0 ? Winding{.left = ahead + crossing, .right = ahead}
                           : Winding{.left = ahead, .right = ahead + crossing};
    }

    // 표본 자리에서 묶음의 조각이 지나는 구간인지다. 머리핀처럼 가까이 되돌아온 같은 조각의 다른
    // 구간은 아니다.
    bool IsSampledSpan(uint32 index, const OutlineSpan& span) const noexcept {
        for (uint32 member = index;;) {
            const Piece& piece = pieces_[member];
            const bool forward = piece.sameDirection == pieces_[index].sameDirection;
            const double t =
                math::Lerp(piece.t0, piece.t1, forward ? SampleFraction : 1.0 - SampleFraction);
            if (piece.curve == span.curve && t >= span.t0 && t <= span.t1) {
                return true;
            }

            member = piece.nextSame;
            if (member == index) {
                return false;
            }
        }
    }

    bool IsUnchanged() const noexcept {
        for (usize index = 0; index < pieces_.Size(); ++index) {
            if (!IsAlone(static_cast<uint32>(index)) || !pieces_[index].kept ||
                pieces_[index].reversed != pieces_[0].reversed) {
                return false;
            }
        }

        return true;
    }

    uint32 StartOf(uint32 index) const noexcept {
        return pieces_[index].reversed ? pieces_[index].end : pieces_[index].start;
    }

    uint32 EndOf(uint32 index) const noexcept {
        return pieces_[index].reversed ? pieces_[index].start : pieces_[index].end;
    }

    // 남은 조각을 꼭짓점 번호로 이어 out에 쓴다(7항). 닫히지 않으면 거짓이다.
    Result<bool> Join(GlyphGeometry& out) noexcept {
        order_.Clear();
        for (usize index = 0; index < pieces_.Size(); ++index) {
            const Piece& piece = pieces_[index];
            if (piece.kept && piece.representative) {
                (void)order_.TryPushBack(static_cast<uint32>(index));
            }
        }

        algo::Sort(Span<uint32>(order_.Data(), order_.Size()), [this](uint32 a, uint32 b) noexcept {
            return StartOf(a) != StartOf(b) ? StartOf(a) < StartOf(b) : a < b;
        });
        if (auto sized = used_.TryResize(pieces_.Size()); !sized) {
            return Result<bool>::Failure(sized.Error());
        }

        for (const uint32 first : order_) {
            if (used_[first]) {
                continue;
            }

            loop_.Clear();
            for (uint32 current = first;;) {
                used_[current] = true;
                if (auto added = loop_.TryPushBack(current); !added) {
                    return Result<bool>::Failure(added.Error());
                }

                const uint32 next = NextOf(current, first);
                if (next == InvalidIndex) {
                    return Result<bool>::Success(false);
                }

                if (next == first) {
                    break;
                }

                current = next;
            }

            if (!IsSliver()) {
                if (auto written = WriteLoop(out); !written) {
                    return Result<bool>::Failure(written.Error());
                }
            }
        }

        return Result<bool>::Success(true);
    }

    // current의 끝에서 나갈 조각이다. 채움(오른쪽) 안으로 가장 급히 도는 것을 고른다. 처음 조각도
    // 후보다(고르면 닫힌다).
    uint32 NextOf(uint32 current, uint32 first) const noexcept {
        const uint32 vertex = EndOf(current);
        const OutlinePoint back = DirectionAt(current, true);
        uint32 best = InvalidIndex;
        double bestTurn = 0.0;
        const auto startsBefore = [this](uint32 index, uint32 value) noexcept {
            return StartOf(index) < value;
        };
        for (usize index = algo::LowerBound(Span<const uint32>(order_.Data(), order_.Size()),
                                            vertex, startsBefore);
             index < order_.Size() && StartOf(order_[index]) == vertex; ++index) {
            const uint32 candidate = order_[index];
            if (used_[candidate] && candidate != first) {
                continue;
            }

            const double turn = TurnFrom(back, DirectionAt(candidate, false));
            if (best == InvalidIndex || turn < bestTurn) {
                best = candidate;
                bestTurn = turn;
            }
        }

        return best;
    }

    // 조각이 시작(또는 끝) 꼭짓점에서 뻗는 방향이다.
    OutlinePoint DirectionAt(uint32 index, bool atEnd) const noexcept {
        const Piece& piece = pieces_[index];
        const bool curveEnd = atEnd != piece.reversed;
        const double fraction = curveEnd ? 1.0 - DirectionFraction : DirectionFraction;
        return PointOn(piece, fraction) - PointOn(piece, curveEnd ? 1.0 : 0.0);
    }

    // 두께가 거의 없는 윤곽인지다. 거의 겹친 두 곡선 사이에서 나온다.
    bool IsSliver() const noexcept {
        double doubleArea = 0.0;
        double perimeter = 0.0;
        const OutlinePoint origin = vertices_[StartOf(loop_[0])];
        for (const uint32 index : loop_) {
            const Piece& piece = pieces_[index];
            OutlinePoint previous = vertices_[StartOf(index)] - origin;
            for (int32 step = 1; step <= AreaSteps; ++step) {
                const double fraction = static_cast<double>(step) / AreaSteps;
                const OutlinePoint point =
                    (step == AreaSteps
                         ? vertices_[EndOf(index)]
                         : PointOn(piece, piece.reversed ? 1.0 - fraction : fraction)) -
                    origin;
                const OutlinePoint moved = point - previous;
                doubleArea += Cross(previous, point);
                perimeter += platform::PlatformMath::Sqrt(Dot(moved, moved));
                previous = point;
            }
        }

        // 폭 w의 긴 띠는 넓이가 둘레의 w/2배다.
        return math::Abs(doubleArea) <= perimeter * SamePathTolerance;
    }

    // 이어진 두 조각이 한 곡선에서 잘린 이웃인지다.
    bool Continues(uint32 previous, uint32 next) const noexcept {
        const Piece& a = pieces_[previous];
        const Piece& b = pieces_[next];
        return a.curve == b.curve && a.reversed == b.reversed &&
               (a.reversed ? a.t0 == b.t1 : a.t1 == b.t0);
    }

    Result<void> WriteLoop(GlyphGeometry& out) noexcept {
        // 한 곡선의 가운데에서 시작하지 않게 돌린다.
        const usize count = loop_.Size();
        usize first = 0;
        while (first + 1 < count && Continues(loop_[(first + count - 1) % count], loop_[first])) {
            ++first;
        }

        for (usize done = 0; done < count;) {
            const uint32 start = loop_[(first + done) % count];
            uint32 end = start;
            for (++done; done < count; ++done) {
                const uint32 next = loop_[(first + done) % count];
                if (!Continues(end, next)) {
                    break;
                }

                end = next;
            }

            if (auto written = WriteEdge(out, start, end); !written) {
                return written;
            }
        }

        return out.contourEdgeEnds.TryPushBack(static_cast<uint32>(out.edgeKinds.Size()));
    }

    // 한 곡선의 이어진 조각 start부터 end까지를 edge 하나로 쓴다.
    Result<void> WriteEdge(GlyphGeometry& out, uint32 start, uint32 end) noexcept {
        const Piece& first = pieces_[start];
        const Piece& last = pieces_[end];
        const OutlineCurve& curve = outline_.curves[first.curve];
        const double t0 = first.reversed ? last.t0 : first.t0;
        const double t1 = first.reversed ? first.t1 : last.t1;
        OutlinePoint points[4];
        if (t0 == 0.0 && t1 == 1.0) {
            for (uint32 index = 0; index <= curve.degree; ++index) {
                points[index] = curve.points[index];
            }
        } else {
            curve.Section(t0, t1, points);
            points[0] = vertices_[first.reversed ? last.start : first.start];
            points[curve.degree] = vertices_[first.reversed ? first.end : last.end];
        }

        if (auto added = out.edgeKinds.TryPushBack(static_cast<GeometryEdgeKind>(curve.degree));
            !added) {
            return added;
        }

        for (uint32 index = 0; index <= curve.degree; ++index) {
            const OutlinePoint& point = points[first.reversed ? curve.degree - index : index];
            if (auto added = out.points.TryPushBack(
                    GeometryPoint{static_cast<float>(point.x), static_cast<float>(point.y)});
                !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 푼 윤곽의 채움이 원본과 같은지 본다(8항).
    Result<bool> HasSameFill(const GlyphGeometry& resolved) noexcept {
        auto built = BuildOutlineCurves(resolved, resolvedOutline_);
        if (!built || !built.Value()) {
            return built;
        }

        for (const OutlineCurves* outline : {&outline_, &resolvedOutline_}) {
            for (const OutlineSpan& span : outline->spans) {
                for (const double y : {span.p0.y, span.p1.y}) {
                    if (auto added = rows_.TryPushBack(y); !added) {
                        return Result<bool>::Failure(added.Error());
                    }
                }
            }
        }

        // 풀기가 결과에서 빠뜨린 교점도 본다.
        for (const OutlinePoint& vertex : vertices_) {
            if (auto added = rows_.TryPushBack(vertex.y); !added) {
                return Result<bool>::Failure(added.Error());
            }
        }

        // 꼭짓점 높이 사이의 가운데만 남긴다.
        algo::Sort(Span<double>(rows_.Data(), rows_.Size()));
        usize count = 0;
        for (usize index = 1; index < rows_.Size(); ++index) {
            const double low = rows_[index - 1];
            if (rows_[index] - low > BoundaryTolerance) {
                rows_[count++] = (low + rows_[index]) * 0.5;
            }
        }

        const usize stride = math::Max((count + MaxCheckRows - 1) / MaxCheckRows, usize{1});
        for (usize index = 0; index < count; index += stride) {
            auto same = IsSameRow(rows_[index]);
            if (!same || !same.Value()) {
                return same;
            }
        }

        return Result<bool>::Success(true);
    }

    Result<bool> IsSameRow(double y) noexcept {
        crossings_.Clear();
        for (const OutlineCurves* outline : {&outline_, &resolvedOutline_}) {
            for (const OutlineSpan& span : outline->spans) {
                if (!Straddles(span, OutlineAxis::Y, y)) {
                    continue;
                }

                const OutlineCurve& curve = outline->curves[span.curve];
                const int32 direction = span.p1.y > span.p0.y ? 1 : -1;
                const bool original = outline == &outline_;
                if (auto added = crossings_.TryPushBack(
                        RowCrossing{curve.At(SolveOutlineSpan(curve, span, OutlineAxis::Y, y)).x,
                                    original ? direction : 0, original ? 0 : direction});
                    !added) {
                    return Result<bool>::Failure(added.Error());
                }
            }
        }

        algo::Sort(Span<RowCrossing>(crossings_.Data(), crossings_.Size()),
                   [](const RowCrossing& a, const RowCrossing& b) noexcept { return a.x < b.x; });
        int32 before = 0;
        int32 after = 0;
        for (usize index = 0; index + 1 < crossings_.Size(); ++index) {
            before += crossings_[index].before;
            after += crossings_[index].after;
            // 꼭짓점을 묶는 거리보다 좁은 구간은 반올림으로 차례가 바뀐 것이다.
            const double left = crossings_[index].x;
            const double right = crossings_[index + 1].x;
            if ((before != 0) == (after != 0) || right - left <= OutlineVertexTolerance) {
                continue;
            }

            const OutlinePoint middle{(left + right) * 0.5, y};
            if (++nearChecks_ > MaxNearChecks || !IsNearFill(middle, after != 0)) {
                return Result<bool>::Success(false);
            }
        }

        return Result<bool>::Success(true);
    }

    // point 가까이에서 원본의 채움이 filled인지다.
    bool IsNearFill(const OutlinePoint& point, bool filled) const noexcept {
        for (const OutlinePoint& offset :
             {OutlinePoint{BoundaryTolerance, 0.0}, OutlinePoint{-BoundaryTolerance, 0.0},
              OutlinePoint{0.0, BoundaryTolerance}, OutlinePoint{0.0, -BoundaryTolerance}}) {
            if ((WindingAt(outline_, point + offset) != 0) == filled) {
                return true;
            }
        }

        return false;
    }

    OutlineCurves outline_;
    Array<OutlinePoint> corners_;
    // 앞의 cornerCount_개는 원본 끝점(x·y 차례)이고 뒤는 교점이다.
    Array<OutlinePoint> vertices_;
    usize cornerCount_ = 0;
    Array<OutlineHit> hits_;
    Array<Cut> cuts_;
    Array<Piece> pieces_;
    Array<uint32> order_;
    Array<uint32> degrees_;
    Array<bool> used_;
    Array<uint32> loop_;
    OutlineCurves resolvedOutline_;
    Array<double> rows_;
    Array<RowCrossing> crossings_;
    uint32 nearChecks_ = 0;
};

} // namespace

} // namespace detail

Result<GeometryResolution> ResolveGlyphGeometry(GlyphGeometry& geometry) noexcept {
    Allocator& allocator = geometry.points.GetAllocator();
    GlyphGeometry resolved(allocator);
    detail::OutlineResolver resolver(allocator);
    auto done = resolver.Run(geometry, resolved);
    if (done && done.Value() == GeometryResolution::Resolved) {
        geometry = Move(resolved);
    }

    return done;
}

} // namespace rocks::text

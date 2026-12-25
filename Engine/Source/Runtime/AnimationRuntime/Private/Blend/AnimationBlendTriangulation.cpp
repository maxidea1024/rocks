#include "AnimationBlendTriangulation.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>

namespace rocks::animation_blend_detail {
namespace animation_blend_triangulation {

constexpr uint32 NoTriangle = NumericLimits<uint32>::Max();

// 외접원 판정에서 원 위로 보는 행렬식의 크기다(UE UE_DOUBLE_SMALL_NUMBER).
constexpr double OnCircleTolerance = 1.0e-8;

// 변을 뒤집은 뒤에 남는 삼각형의 수다.
constexpr uint32 FlippedCount = 2;

enum class CircleSide : uint8 {
    Outside,
    On,
    Inside
};

struct WorkTriangle {
    TriangleVertices vertices;
    // 지금 이웃과의 변을 모두 검사했고 뒤집을 것이 없었다. 이웃이 바뀌면 새 이웃 쪽에서 검사한다.
    bool settled = false;
    // 변을 뒤집어 없어졌다. 번호가 밀리지 않게 자리만 남기고 Compact가 지운다.
    bool removed = false;
};

double Cross(Vec2d left, Vec2d right) noexcept {
    return left.x * right.y - left.y * right.x;
}

class Triangulator {
public:
    Triangulator(Span<TriangulationPoint> points, Allocator& allocator) noexcept
        : points_(points), triangles_(allocator), edges_(allocator) {
    }

    Result<void> Run() noexcept {
        if (auto sized = edges_.TryResize(points_.Size() * points_.Size()); !sized) {
            return sized;
        }

        for (uint32 count = TriangleVertices::Count; count <= points_.Size(); ++count) {
            if (auto added = AddPoint(static_cast<uint16>(count - 1)); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    void AlignDiagonals(AnimationBlendDiagonal diagonal) noexcept;

    Span<const WorkTriangle> Triangles() const noexcept {
        return triangles_.View();
    }

private:
    // 세 점이 이루는 넓이의 두 배다. 반시계 방향이면 양수다. 축 값은 float라서 double의 곱과 차이가
    // 거의 늘 정확하고, 부호가 흔들리지 않는다.
    double SignedArea(uint16 a, uint16 b, uint16 c) const noexcept {
        const Vec2d origin = points_[a].position;
        return Cross(points_[b].position - origin, points_[c].position - origin);
    }

    // 세 점을 반시계 방향으로 놓는다. 시계 방향이면 뒤의 둘을 바꾼다(UE FTriangle::MakeCCW).
    TriangleVertices MakeTriangle(uint16 a, uint16 b, uint16 c) const noexcept {
        return SignedArea(a, b, c) < 0.0 ? TriangleVertices{{a, c, b}}
                                         : TriangleVertices{{a, b, c}};
    }

    usize EdgeIndex(uint16 from, uint16 to) const noexcept {
        return static_cast<usize>(from) * points_.Size() + to;
    }

    bool HasEdge(uint16 from, uint16 to) const noexcept {
        return edges_[EdgeIndex(from, to)] != 0;
    }

    // 삼각형 index의 변마다 번호를 적는다.
    void MarkEdges(uint32 index) noexcept {
        SetEdges(triangles_[index].vertices, index + 1);
    }

    void ClearEdges(uint32 index) noexcept {
        SetEdges(triangles_[index].vertices, 0);
    }

    void SetEdges(const TriangleVertices& triangle, uint32 value) noexcept {
        for (uint32 edge = 0; edge < TriangleVertices::Count; ++edge) {
            edges_[EdgeIndex(triangle.points[edge],
                             triangle.points[(edge + 1) % TriangleVertices::Count])] = value;
        }
    }

    // 같은 방향의 변을 가진 삼각형이 이미 있으면 겹치므로 더하지 않는다.
    Result<void> AddTriangle(const TriangleVertices& triangle) noexcept {
        for (uint32 edge = 0; edge < TriangleVertices::Count; ++edge) {
            if (HasEdge(triangle.points[edge],
                        triangle.points[(edge + 1) % TriangleVertices::Count])) {
                return Result<void>::Success();
            }
        }

        return PushTriangle(triangle);
    }

    Result<void> PushTriangle(const TriangleVertices& triangle) noexcept {
        if (auto pushed = triangles_.TryPushBack(WorkTriangle{triangle}); !pushed) {
            return pushed;
        }

        MarkEdges(static_cast<uint32>(triangles_.Size() - 1));
        return Result<void>::Success();
    }

    // 뒤집어 없어진 삼각형을 순서를 지키며 지운다.
    void Compact() noexcept {
        uint32 count = 0;
        for (uint32 index = 0; index < triangles_.Size(); ++index) {
            if (triangles_[index].removed) {
                continue;
            }

            triangles_[count] = triangles_[index];
            MarkEdges(count);
            ++count;
        }

        // 줄이기만 하므로 실패하지 않는다.
        (void)triangles_.TryResize(count);
    }

    // a와 b를 이은 변에 point를 잇는다. 한 직선이면 건너뛴다.
    Result<void> Connect(uint16 a, uint16 b, uint16 point) noexcept {
        return SignedArea(a, b, point) == 0.0 ? Result<void>::Success()
                                              : AddTriangle(MakeTriangle(a, b, point));
    }

    // 앞의 점들은 정렬한 순서로 모두 들어가 있다. 새 점은 늘 그 바깥에 있다.
    Result<void> AddPoint(uint16 point) noexcept {
        if (triangles_.IsEmpty()) {
            // 앞의 점들이 한 직선 위에 있었다.
            for (uint16 index = 0; index + 1 < point; ++index) {
                if (auto added = Connect(index, static_cast<uint16>(index + 1), point); !added) {
                    return added;
                }
            }

            return Result<void>::Success();
        }

        // 새로 붙은 삼각형의 변은 이 점을 지나거나 이미 양쪽이 차 있어 볼 필요가 없다.
        const usize existing = triangles_.Size();
        for (usize index = 0; index < existing; ++index) {
            const TriangleVertices triangle = triangles_[index].vertices;
            constexpr uint32 Pairs[TriangleVertices::Count][2] = {{0, 1}, {0, 2}, {1, 2}};
            for (const auto& pair : Pairs) {
                if (auto added = Connect(triangle.points[pair[0]], triangle.points[pair[1]], point);
                    !added) {
                    return added;
                }
            }
        }

        for (;;) {
            auto flipped = FlipFirst();
            if (!flipped) {
                return Result<void>::Failure(flipped.Error());
            }

            if (!flipped.Value()) {
                break;
            }
        }

        Compact();
        return Result<void>::Success();
    }

    // test가 triangle의 외접원 안에 있는지다.
    CircleSide TestCircle(const TriangleVertices& triangle, uint16 test) const noexcept {
        const Vec2d t = points_[test].normalized;
        const double testSquared = t.x * t.x + t.y * t.y;
        double x[TriangleVertices::Count];
        double y[TriangleVertices::Count];
        double z[TriangleVertices::Count];
        for (uint32 index = 0; index < TriangleVertices::Count; ++index) {
            const Vec2d p = points_[triangle.points[index]].normalized;
            x[index] = p.x - t.x;
            y[index] = p.y - t.y;
            z[index] = p.x * p.x + p.y * p.y - testSquared;
        }

        const double determinant = x[0] * (y[1] * z[2] - z[1] * y[2]) -
                                   y[0] * (x[1] * z[2] - z[1] * x[2]) +
                                   z[0] * (x[1] * y[2] - y[1] * x[2]);
        if (determinant < 0.0) {
            return CircleSide::Outside;
        }

        return determinant <= OnCircleTolerance ? CircleSide::On : CircleSide::Inside;
    }

    // first와 이웃한 삼각형의 변을 뒤집을 수 있으면 새 삼각형 둘을 채우고 참이다. opposite는 이웃의
    // 꼭짓점 가운데 first에 없는 것이다.
    bool TryFlip(const TriangleVertices& first, uint16 opposite,
                 TriangleVertices (&flipped)[FlippedCount]) const noexcept {
        if (TestCircle(first, opposite) != CircleSide::Inside) {
            return false;
        }

        uint32 count = 0;
        constexpr uint32 Splits[TriangleVertices::Count][3] = {{0, 1, 2}, {0, 2, 1}, {1, 2, 0}};
        for (const auto& split : Splits) {
            const uint16 a = first.points[split[0]];
            const uint16 b = first.points[split[1]];
            if (SignedArea(a, b, opposite) == 0.0) {
                continue;
            }

            const TriangleVertices candidate = MakeTriangle(a, b, opposite);
            if (TestCircle(candidate, first.points[split[2]]) != CircleSide::Outside) {
                continue;
            }

            if (count == FlippedCount) {
                return false;
            }

            flipped[count++] = candidate;
        }

        return count == FlippedCount;
    }

    // 변 from → to를 가진 삼각형의 번호다. 없으면 NoTriangle이다.
    uint32 FindTriangle(uint16 from, uint16 to) const noexcept {
        const uint32 value = edges_[EdgeIndex(from, to)];
        return value != 0 ? value - 1 : NoTriangle;
    }

    // 뒤집을 두 삼각형과 그 자리에 놓을 두 삼각형이다. 번호가 작은 쌍이 먼저다.
    struct Flip {
        uint32 first = NoTriangle;
        uint32 second = NoTriangle;
        TriangleVertices flipped[FlippedCount];
    };

    // 삼각형 index의 변마다 뒤집을 수 있는지 보고, best보다 앞선 쌍이면 best를 바꾼다. 뒤집을 변이
    // 없음을 모두 확인했으면 참이다.
    bool CheckTriangle(uint32 index, Flip& best) const noexcept {
        const TriangleVertices& triangle = triangles_[index].vertices;
        bool settled = true;
        for (uint32 edge = 0; edge < TriangleVertices::Count; ++edge) {
            const uint32 other = FindTriangle(triangle.points[(edge + 1) % TriangleVertices::Count],
                                              triangle.points[edge]);
            if (other == NoTriangle) {
                continue;
            }

            Flip flip;
            flip.first = math::Min(index, other);
            flip.second = math::Max(index, other);
            if (flip.first > best.first ||
                (flip.first == best.first && flip.second >= best.second)) {
                // 지금은 차례가 아니라 검사하지 않는다.
                settled = false;
                continue;
            }

            if (TryFlip(triangles_[flip.first].vertices, OppositePoint(flip.first, flip.second),
                        flip.flipped)) {
                settled = false;
                best = flip;
            }
        }

        return settled;
    }

    // 뒤집을 수 있는 쌍 가운데 번호가 가장 작은 것을 뒤집는다. 없으면 거짓이다. UE는 뒤집을 때마다
    // 모든 쌍을 처음부터 다시 보지만, 이미 본 쌍의 결과는 같으므로 새 삼각형이 낀 쌍만 본다.
    //
    // 끝나는 까닭: 뒤집을 때마다 점을 포물면에 올린 면의 부피가 OnCircleTolerance에 비례해 준다.
    Result<bool> FlipFirst() noexcept {
        Flip best;
        for (uint32 index = 0; index < triangles_.Size(); ++index) {
            WorkTriangle& triangle = triangles_[index];
            if (!triangle.removed && !triangle.settled) {
                triangle.settled = CheckTriangle(index, best);
            }
        }

        if (best.first == NoTriangle) {
            return Result<bool>::Success(false);
        }

        // 뒤에 둘을 붙이고 앞의 둘을 없앤다. 순서가 다음에 뒤집을 쌍을 정한다.
        for (const uint32 index : {best.first, best.second}) {
            ClearEdges(index);
            triangles_[index].removed = true;
        }

        for (const TriangleVertices& triangle : best.flipped) {
            if (auto pushed = PushTriangle(triangle); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }
        }

        return Result<bool>::Success(true);
    }

    // second의 꼭짓점 가운데 first에 없는 것이다. 둘은 변 하나를 함께 쓴다.
    uint16 OppositePoint(uint32 first, uint32 second) const noexcept {
        const TriangleVertices& shared = triangles_[first].vertices;
        for (uint16 point : triangles_[second].vertices.points) {
            if (point != shared.points[0] && point != shared.points[1] &&
                point != shared.points[2]) {
                return point;
            }
        }

        ROCKS_ASSERT(false);
        return 0;
    }

    uint32 FindSlopedEdge(const TriangleVertices& triangle) const noexcept;

    Span<TriangulationPoint> points_;
    Array<WorkTriangle> triangles_;
    // 방향이 있는 변마다 그것을 가진 삼각형의 번호 + 1이다. 없으면 0이다.
    Array<uint32> edges_;
};

// 두 변이 축과 나란한 직각삼각형이면 빗변의 번호, 아니면 TriangleVertices::Count다.
uint32 Triangulator::FindSlopedEdge(const TriangleVertices& triangle) const noexcept {
    bool vertical = false;
    bool horizontal = false;
    uint32 sloped = TriangleVertices::Count;
    for (uint32 edge = 0; edge < TriangleVertices::Count; ++edge) {
        const Vec2d start = points_[triangle.points[edge]].position;
        const Vec2d end = points_[triangle.points[(edge + 1) % TriangleVertices::Count]].position;
        if (start.x == end.x) {
            vertical = true;
        } else if (start.y == end.y) {
            horizontal = true;
        } else {
            sloped = edge;
        }
    }

    return vertical && horizontal ? sloped : TriangleVertices::Count;
}

// UE AdjustEdgeDirections와 같다.
void Triangulator::AlignDiagonals(AnimationBlendDiagonal diagonal) noexcept {
    if (diagonal == AnimationBlendDiagonal::None) {
        return;
    }

    constexpr uint32 Count = TriangleVertices::Count;
    for (uint32 index = 0; index < triangles_.Size(); ++index) {
        TriangleVertices& first = triangles_[index].vertices;
        const uint32 firstEdge = FindSlopedEdge(first);
        if (firstEdge == Count) {
            continue;
        }

        const uint16 startPoint = first.points[firstEdge];
        const uint16 endPoint = first.points[(firstEdge + 1) % Count];
        const Vec2d start = points_[startPoint].position;
        const Vec2d end = points_[endPoint].position;
        const bool rising = (end.x - start.x) * (end.y - start.y) > 0.0;
        const double quadrant = (start.x + end.x) * (start.y + end.y);
        const bool wanted =
            diagonal == AnimationBlendDiagonal::Tangential ? quadrant < 0.0 : quadrant >= 0.0;
        if (rising == wanted) {
            continue;
        }

        const uint32 other = FindTriangle(endPoint, startPoint);
        if (other == NoTriangle) {
            continue;
        }

        TriangleVertices& second = triangles_[other].vertices;
        const uint32 secondEdge = FindSlopedEdge(second);
        if (secondEdge == Count || second.points[secondEdge] != endPoint) {
            continue;
        }

        ClearEdges(index);
        ClearEdges(other);
        first.points[(firstEdge + 1) % Count] = second.points[(secondEdge + 2) % Count];
        second.points[(secondEdge + 1) % Count] = first.points[(firstEdge + 2) % Count];
        MarkEdges(index);
        MarkEdges(other);
    }
}

} // namespace animation_blend_triangulation

Result<void> TriangulateAnimationBlend(Span<TriangulationPoint> points,
                                       AnimationBlendDiagonal diagonal,
                                       Array<TriangleVertices>& triangles) noexcept {
    using namespace animation_blend_triangulation;
    ROCKS_ASSERT(points.Size() >= TriangleVertices::Count && triangles.IsEmpty());
    algo::Sort(points,
               [](const TriangulationPoint& left, const TriangulationPoint& right) noexcept {
                   return left.position.y != right.position.y ? left.position.y < right.position.y
                                                              : left.position.x < right.position.x;
               });
    Triangulator triangulator(points, triangles.GetAllocator());
    if (auto done = triangulator.Run(); !done) {
        return done;
    }

    triangulator.AlignDiagonals(diagonal);
    if (auto reserved = triangles.TryReserve(triangulator.Triangles().Size()); !reserved) {
        return reserved;
    }

    for (const WorkTriangle& triangle : triangulator.Triangles()) {
        // 자리를 이미 잡아 실패하지 않는다.
        (void)triangles.TryPushBack(triangle.vertices);
    }

    return Result<void>::Success();
}

} // namespace rocks::animation_blend_detail

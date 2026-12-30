// 볼록체 자르기다(Docs/Design/DynamicMesh 3.6절).
#include "MeshInputChecks.h"
#include "PolygonMath.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <Core/Move.h>
#include <ProceduralMesh/ConvexSlice.h>

namespace rocks {
namespace {

// 부피가 있는 볼록체의 가장 적은 점 수다(UE SliceConvexElem).
constexpr usize MinimumConvexPoints = 4;

// 평면과 만나는 점 하나다.
struct ConvexCrossing {
    Vec2d planePosition;
    Vec3 position;
};

class ConvexSlicer {
public:
    ConvexSlicer(const Plane<double>& plane, Array<Vec3>& out) noexcept
        : plane_(plane), out_(out), removed_(out.GetAllocator()), crossings_(out.GetAllocator()),
          hull_(out.GetAllocator()) {
        math::FindBestAxisVectors(plane.normal, axisX_, axisY_);
    }

    Result<void> Run(Span<const Vec3> points) noexcept {
        for (const Vec3& point : points) {
            Array<Vec3>& side = plane_.SignedDistance(Vec3d(point)) > 0.0 ? out_ : removed_;
            if (auto pushed = side.TryPushBack(point); !pushed) {
                return pushed;
            }
        }

        const usize keptCount = out_.Size();
        for (usize kept = 0; kept < keptCount; ++kept) {
            for (const Vec3& removed : removed_) {
                if (auto pushed = crossings_.TryPushBack(CrossPlane(out_[kept], removed));
                    !pushed) {
                    return pushed;
                }
            }
        }

        return AppendOuterCrossings();
    }

private:
    ConvexCrossing CrossPlane(const Vec3& kept, const Vec3& removed) const noexcept {
        const Vec3d from(kept);
        const Vec3d to(removed);
        const double keptDistance = plane_.SignedDistance(from);
        const double ratio = keptDistance / (keptDistance - plane_.SignedDistance(to));

        ConvexCrossing crossing;
        const Vec3d position = from + (to - from) * math::Clamp(ratio, 0.0, 1.0);
        crossing.planePosition = Vec2d(Dot(position, axisX_), Dot(position, axisY_));
        crossing.position = Vec3(position);
        return crossing;
    }

    // 평면 위의 볼록 껍질을 이루는 점만 더한다. 자리로 정렬해 아래쪽과 위쪽을 따로 훑는다. Core의
    // ComputeConvexHull2D는 UE 결과를 그대로 재현하느라 겹친 점에서 멈추므로 쓰지 않는다.
    Result<void> AppendOuterCrossings() noexcept {
        algo::Sort(crossings_.View(), [](const ConvexCrossing& a,
                                         const ConvexCrossing& b) noexcept {
            return a.planePosition.x != b.planePosition.x ? a.planePosition.x < b.planePosition.x
                                                          : a.planePosition.y < b.planePosition.y;
        });

        const usize count = crossings_.Size();
        for (usize index = 0; index < count; ++index) {
            if (auto added = AddToHull(index, 0); !added) {
                return added;
            }
        }

        const usize lowerCount = hull_.Size();
        for (usize index = count; index-- > 0;) {
            if (auto added = AddToHull(index, lowerCount == 0 ? 0 : lowerCount - 1); !added) {
                return added;
            }
        }

        if (hull_.IsEmpty()) {
            return Result<void>::Success();
        }

        // 마지막 점은 처음 점과 같다. 기운 평면에서는 한 직선 위의 점도 반올림만큼 튀어나와 껍질에
        // 남으므로 꺾이는 점만 넣는다.
        return detail::VisitBentCorners(
            hull_.Size() - 1,
            [&](usize index) noexcept { return crossings_[hull_[index]].planePosition; },
            [&](usize index) noexcept {
                return out_.TryPushBack(crossings_[hull_[index]].position);
            });
    }

    // 왼쪽으로 돌지 않는 점을 빼고 index를 더한다. first보다 앞의 점은 건드리지 않는다.
    Result<void> AddToHull(usize index, usize first) noexcept {
        const Vec2d& point = crossings_[index].planePosition;
        if (hull_.Size() > first && crossings_[hull_.Last()].planePosition == point) {
            return Result<void>::Success();
        }

        while (hull_.Size() >= first + 2 &&
               detail::SignedDoubleArea(crossings_[hull_.Last(1)].planePosition,
                                        crossings_[hull_.Last()].planePosition, point) <= 0.0) {
            (void)hull_.TryPopBack();
        }
        return hull_.TryPushBack(index);
    }

    const Plane<double>& plane_;
    Array<Vec3>& out_;
    Array<Vec3> removed_;
    Array<ConvexCrossing> crossings_;
    Array<usize> hull_;
    Vec3d axisX_;
    Vec3d axisY_;
};

} // namespace

Result<void> SliceConvexPoints(Span<const Vec3> points, const Plane<double>& plane,
                               Array<Vec3>& out) noexcept {
    if (!plane.IsValid() || !detail::AreFinite(points)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<Vec3> sliced(out.GetAllocator());
    if (auto run = ConvexSlicer(plane, sliced).Run(points); !run) {
        return run;
    }
    if (sliced.Size() < MinimumConvexPoints) {
        sliced.Clear();
    }

    out = Move(sliced);
    return Result<void>::Success();
}

} // namespace rocks

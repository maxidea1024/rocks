#include <IgnisCore/Estimate/BakeTexelPoints.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>

#include "BakeTexelPointMaker.h"
#include "BakeTexelRange.h"
#include "BakeTexelWeights.h"

namespace rocks::ignis {

namespace BakeTexelPoints_cpp {

constexpr uint32 SubPositionCount = 4;
constexpr uint32 NoIndex = NumericLimits<uint32>::Max();
// 부분 위치다. 2 × 2 칸마다 하나씩이고 평균이 texel 중심이다.
constexpr Vec2d SubPositions[SubPositionCount] = {
    {3.0 / 8, 1.0 / 8}, {7.0 / 8, 3.0 / 8}, {1.0 / 8, 5.0 / 8}, {5.0 / 8, 7.0 / 8}};
constexpr uint8 SubPositionCoverage = BakeTexelCoverageUnits / SubPositionCount;
constexpr uint8 NearestCoverage = 1;
// 할당 안 사각형 하나의 표본점을 만드는 상태다.
class TexelPointBuilder {
public:
    // triangles는 rect와 겹칠 수 있는 삼각형 번호(오름차순)다. nullptr이면 메시 전체다.
    TexelPointBuilder(const BakeMesh& mesh, const BakeInstance& instance, uint32 resolution,
                      const BakeTexelRect& rect, const Span<const uint32>* triangles,
                      Allocator& allocator) noexcept
        : maker_(mesh, instance, resolution), resolution_(resolution), rect_(rect),
          triangles_(triangles), owners_(allocator), nearestSlots_(allocator), nearest_(allocator),
          result_(allocator) {
    }

    Result<BakeTexelPoints> Build() noexcept {
        const usize texelCount = rect_.TexelCount();
        if (!owners_.TryResize(texelCount * SubPositionCount) ||
            !nearestSlots_.TryResize(texelCount)) {
            return Result<BakeTexelPoints>::Failure(ErrorCode::OutOfMemory);
        }

        for (uint32& owner : owners_) {
            owner = NoIndex;
        }

        for (uint32& slot : nearestSlots_) {
            slot = NoIndex;
        }

        const usize candidateCount =
            triangles_ != nullptr ? triangles_->Size() : maker_.Reader().TriangleCount();
        for (usize index = 0; index < candidateCount; ++index) {
            RasterizeSubPositions(CandidateAt(index));
        }

        for (usize index = 0; index < candidateCount; ++index) {
            if (auto found = CollectNearest(CandidateAt(index)); !found) {
                return Result<BakeTexelPoints>::Failure(found.Error());
            }
        }

        if (auto emitted = EmitPoints(texelCount); !emitted) {
            return Result<BakeTexelPoints>::Failure(emitted.Error());
        }

        return Result<BakeTexelPoints>::Success(static_cast<BakeTexelPoints&&>(result_));
    }

private:
    uint32 CandidateAt(usize index) const noexcept {
        return triangles_ != nullptr ? (*triangles_)[index] : static_cast<uint32>(index);
    }

    static Vec2d SubPositionOf(uint32 x, uint32 y, uint32 sub) noexcept {
        return Vec2d(x + SubPositions[sub].x, y + SubPositions[sub].y);
    }

    usize TexelOf(uint32 x, uint32 y) const noexcept {
        return static_cast<usize>(y - rect_.y) * rect_.width + (x - rect_.x);
    }

    // 삼각형 상자와 만들 사각형이 겹친 범위다.
    BakeTexelRange RangeInRect(const BakeTexelTriangle& triangle) const noexcept {
        BakeTexelRange out = BakeTexelRangeOf(triangle, resolution_);
        out.minX = math::Max(out.minX, rect_.x);
        out.minY = math::Max(out.minY, rect_.y);
        out.endX = math::Min(out.endX, rect_.EndX());
        out.endY = math::Min(out.endY, rect_.EndY());
        return out;
    }

    // 삼각형을 번호 순서로 부르므로 먼저 적은 번호가 가장 작다.
    void RasterizeSubPositions(uint32 triangle) noexcept {
        BakeTexelTriangle texels;
        if (!maker_.Reader().Read(triangle, texels)) {
            return;
        }

        const BakeTexelRange range = RangeInRect(texels);
        for (uint32 y = range.minY; y < range.endY; ++y) {
            for (uint32 x = range.minX; x < range.endX; ++x) {
                const usize first = TexelOf(x, y) * SubPositionCount;
                for (uint32 sub = 0; sub < SubPositionCount; ++sub) {
                    uint32& owner = owners_[first + sub];
                    if (owner == NoIndex &&
                        BakeTexelWeightsAt(texels, SubPositionOf(x, y, sub)).IsInside()) {
                        owner = triangle;
                    }
                }
            }
        }
    }

    bool HasSubPosition(usize texel) const noexcept {
        for (uint32 sub = 0; sub < SubPositionCount; ++sub) {
            if (owners_[texel * SubPositionCount + sub] != NoIndex) {
                return true;
            }
        }

        return false;
    }

    Result<void> CollectNearest(uint32 triangle) noexcept {
        BakeTexelTriangle texels;
        if (!maker_.Reader().Read(triangle, texels)) {
            return Result<void>::Success();
        }

        const BakeTexelRange range = RangeInRect(texels);
        for (uint32 y = range.minY; y < range.endY; ++y) {
            for (uint32 x = range.minX; x < range.endX; ++x) {
                const usize texel = TexelOf(x, y);
                BakeNearestTexelPoint candidate;
                candidate.triangle = triangle;
                if (HasSubPosition(texel) || !FindNearestBakeTexelPoint(texels, x, y, candidate)) {
                    continue;
                }

                uint32& slot = nearestSlots_[texel];
                if (slot == NoIndex) {
                    if (!nearest_.TryPushBack(candidate)) {
                        return Result<void>::Failure(ErrorCode::OutOfMemory);
                    }

                    slot = static_cast<uint32>(nearest_.Size() - 1);
                } else if (candidate.distanceSquared < nearest_[slot].distanceSquared) {
                    nearest_[slot] = candidate;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> EmitPoints(usize texelCount) noexcept {
        result_.rect = rect_;
        if (!result_.firstPoint.TryResize(texelCount + 1) ||
            !result_.coverage.TryResize(texelCount)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize texel = 0; texel < texelCount; ++texel) {
            const uint32 x = rect_.x + static_cast<uint32>(texel % rect_.width);
            const uint32 y = rect_.y + static_cast<uint32>(texel / rect_.width);
            for (uint32 sub = 0; sub < SubPositionCount; ++sub) {
                const uint32 owner = owners_[texel * SubPositionCount + sub];
                if (owner == NoIndex) {
                    continue;
                }

                if (!result_.points.TryPushBack(
                        maker_.MakePoint(owner, SubPositionOf(x, y, sub), BakeTexelEdgeInset))) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                result_.coverage[texel] =
                    static_cast<uint8>(result_.coverage[texel] + SubPositionCoverage);
            }

            if (const uint32 slot = nearestSlots_[texel]; slot != NoIndex) {
                const BakeNearestTexelPoint& found = nearest_[slot];
                if (!result_.points.TryPushBack(
                        maker_.MakePoint(found.triangle, found.point, BakeTexelEdgeInset))) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                result_.coverage[texel] = NearestCoverage;
            }

            result_.firstPoint[texel + 1] = static_cast<uint32>(result_.points.Size());
        }

        return Result<void>::Success();
    }

    BakeTexelPointMaker maker_;
    uint32 resolution_;
    BakeTexelRect rect_;
    const Span<const uint32>* triangles_;
    // texel × 부분 위치마다 덮은 삼각형 번호다.
    Array<uint32> owners_;
    // texel마다 nearest_ 번호다.
    Array<uint32> nearestSlots_;
    Array<BakeNearestTexelPoint> nearest_;
    BakeTexelPoints result_;
};

Result<BakeTexelPoints> Build(const BakeScene& scene, uint32 allocation, const BakeTexelRect& rect,
                              const Span<const uint32>* triangles, Allocator& allocator) noexcept {
    if (allocation >= scene.allocations.Size()) {
        return Result<BakeTexelPoints>::Failure(ErrorCode::InvalidArgument);
    }

    const BakeAllocation& target = scene.allocations[allocation];
    const BakeInstance& instance = scene.instances[target.instance];
    const BakeMesh& mesh = scene.meshes[instance.mesh];
    const bool isInside = rect.x <= target.resolution && rect.y <= target.resolution &&
                          rect.width <= target.resolution - rect.x &&
                          rect.height <= target.resolution - rect.y;
    if (!isInside || rect.TexelCount() == 0 || mesh.lightmapUvs.Size() != mesh.positions.Size()) {
        return Result<BakeTexelPoints>::Failure(ErrorCode::InvalidArgument);
    }

    TexelPointBuilder builder(mesh, instance, target.resolution, rect, triangles, allocator);
    return builder.Build();
}

} // namespace BakeTexelPoints_cpp

Result<BakeTexelPoints> BuildTexelSamplePoints(const BakeScene& scene, uint32 allocation,
                                               const BakeTexelRect& rect,
                                               Allocator& allocator) noexcept {
    return BakeTexelPoints_cpp::Build(scene, allocation, rect, nullptr, allocator);
}

Result<BakeTexelPoints> BuildTexelSamplePoints(const BakeScene& scene, uint32 allocation,
                                               const BakeTexelRect& rect,
                                               Span<const uint32> triangles,
                                               Allocator& allocator) noexcept {
    return BakeTexelPoints_cpp::Build(scene, allocation, rect, &triangles, allocator);
}

} // namespace rocks::ignis

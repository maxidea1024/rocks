#include "BakeShadowTexels.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Estimate/BakeOpenPoints.h>

#include "../Estimate/BakeTexelRange.h"
#include "../Estimate/BakeTexelWeights.h"

namespace rocks::ignis {

namespace BakeShadowTexels_cpp {

// 중심점을 살피는 광선의 점 번호다. 라이트맵 표본점(0–3)과 겹치지 않는다.
constexpr uint32 CenterProbeIndex = BakeMaxTexelPoints;

// tile의 texel마다 중심이 놓인 삼각형의 점이나 중심과 가장 가까운 점을 찾는다.
class CenterFinder {
public:
    CenterFinder(const BakeShadowContext& context, const BakeTexelRect& tile) noexcept
        : context_(&context), tile_(tile), nearest_(context.Memory()) {
    }

    ErrorCode Find() noexcept {
        if (!nearest_.TryResize(tile_.TexelCount())) {
            return ErrorCode::OutOfMemory;
        }

        for (BakeNearestTexelPoint& point : nearest_) {
            point.triangle = BakeNoIndex;
        }

        const Span<const uint32> triangles = context_->TrianglesIn(tile_);
        for (const uint32 triangle : triangles) {
            ForEachTexel(triangle, [&](const BakeTexelTriangle& texels, uint32 x, uint32 y,
                                       BakeNearestTexelPoint& found) noexcept {
                const Vec2d center(x + 0.5, y + 0.5);
                if (found.triangle == BakeNoIndex &&
                    BakeTexelWeightsAt(texels, center).IsInside()) {
                    found = BakeNearestTexelPoint{InsideDistance, triangle, center};
                }
            });
        }

        for (const uint32 triangle : triangles) {
            ForEachTexel(triangle, [&](const BakeTexelTriangle& texels, uint32 x, uint32 y,
                                       BakeNearestTexelPoint& found) noexcept {
                BakeNearestTexelPoint candidate;
                if (found.distanceSquared == InsideDistance ||
                    !FindNearestBakeTexelPoint(texels, x, y, candidate)) {
                    return;
                }

                if (found.triangle == BakeNoIndex ||
                    candidate.distanceSquared < found.distanceSquared) {
                    candidate.triangle = triangle;
                    found = candidate;
                }
            });
        }

        return ErrorCode::None;
    }

    // 없으면 triangle이 BakeNoIndex다.
    const BakeNearestTexelPoint& At(usize local) const noexcept {
        return nearest_[local];
    }

private:
    // 중심이 안쪽인 texel은 더 찾지 않는다.
    static constexpr double InsideDistance = -1.0;

    template <class Action>
    void ForEachTexel(uint32 triangle, const Action& action) noexcept {
        BakeTexelTriangle texels;
        if (!context_->Maker().Reader().Read(triangle, texels)) {
            return;
        }

        const BakeTexelRange range = BakeTexelRangeOf(texels, context_->Resolution());
        const uint32 endX = math::Min(range.endX, tile_.EndX());
        const uint32 endY = math::Min(range.endY, tile_.EndY());
        for (uint32 y = math::Max(range.minY, tile_.y); y < endY; ++y) {
            for (uint32 x = math::Max(range.minX, tile_.x); x < endX; ++x) {
                action(texels, x, y,
                       nearest_[static_cast<usize>(y - tile_.y) * tile_.width + (x - tile_.x)]);
            }
        }
    }

    const BakeShadowContext* context_;
    BakeTexelRect tile_;
    Array<BakeNearestTexelPoint> nearest_;
};

// 모아 둔 점이 묻혔는지 BakeMaxProbeBatch개씩 묻는다.
class BuriedQuestions {
public:
    explicit BuriedQuestions(const BakeShadowContext& context) noexcept
        : context_(&context), probes_(context.Memory()), answers_(context.Memory()) {
    }

    bool Add(const BakeTexelPoint& point, usize texel, uint32 index) noexcept {
        return static_cast<bool>(probes_.TryPushBack(BakeBuriedProbe{
            context_->StartOf(point), BakeOpenPointSeed(context_->SeedAt(texel), index)}));
    }

    ErrorCode Ask() noexcept {
        if (!answers_.TryResize(probes_.Size())) {
            return ErrorCode::OutOfMemory;
        }

        for (usize first = 0; first < probes_.Size(); first += BakeMaxProbeBatch) {
            const usize count = math::Min<usize>(BakeMaxProbeBatch, probes_.Size() - first);
            auto asked = context_->Backend().FindBuriedPoints(
                probes_.View().Slice(first, count), Span<uint8>(answers_.Data() + first, count),
                context_->Cancel());
            if (!asked) {
                return asked.Error();
            }
        }

        return ErrorCode::None;
    }

    // 넣은 순서의 답이다.
    bool IsBuried(usize question) const noexcept {
        return answers_[question] != 0;
    }

private:
    const BakeShadowContext* context_;
    Array<BakeBuriedProbe> probes_;
    Array<uint8> answers_;
};

} // namespace BakeShadowTexels_cpp

ErrorCode BakeShadowTexels::Build(const BakeShadowContext& context, bool needsOpenPoints) noexcept {
    if (!points_.TryResize(context.TexelCount()) || !flags_.TryResize(context.TexelCount()) ||
        (needsOpenPoints && !openPoints_.TryResize(context.TexelCount()))) {
        return ErrorCode::OutOfMemory;
    }

    const ErrorCode error =
        context.Splitter().ForEach(context.TileCount(), [&](usize tile) noexcept {
            return BuildTile(context, context.TileAt(tile), needsOpenPoints);
        });
    for (usize texel = 0; texel < flags_.Size(); ++texel) {
        pointCount_ += HasPoint(texel) ? 1 : 0;
    }

    return error;
}

ErrorCode BakeShadowTexels::BuildTile(const BakeShadowContext& context, const BakeTexelRect& tile,
                                      bool needsOpenPoints) noexcept {
    using namespace BakeShadowTexels_cpp;
    CenterFinder centers(context, tile);
    if (const ErrorCode error = centers.Find(); error != ErrorCode::None) {
        return error;
    }

    const auto texelOf = [&](usize local) noexcept {
        return context.TexelAt(tile.x + static_cast<uint32>(local % tile.width),
                               tile.y + static_cast<uint32>(local / tile.width));
    };
    const auto setPoint = [&](usize texel, const BakeTexelPoint& point) noexcept {
        points_[texel] = BakeShadowPoint{point.position, point.geometricNormal};
        flags_[texel] = static_cast<uint8>(HasPointFlag |
                                           (context.IsTwoSided(point.triangle) ? TwoSidedFlag : 0));
    };
    BuriedQuestions centerQuestions(context);
    for (usize local = 0; local < tile.TexelCount(); ++local) {
        const BakeNearestTexelPoint& found = centers.At(local);
        if (found.triangle == BakeNoIndex) {
            continue;
        }

        const BakeTexelPoint point =
            context.Maker().MakePoint(found.triangle, found.point, BakeTexelEdgeInset);
        setPoint(texelOf(local), point);
        if (!centerQuestions.Add(point, texelOf(local), CenterProbeIndex)) {
            return ErrorCode::OutOfMemory;
        }
    }

    if (const ErrorCode error = centerQuestions.Ask(); error != ErrorCode::None) {
        return error;
    }

    // 묻힌 중심점이 있거나 면적 그림자가 쓸 때만 라이트맵 표본점을 살핀다.
    Array<uint8> isBuried(context.Memory());
    if (!isBuried.TryResize(tile.TexelCount())) {
        return ErrorCode::OutOfMemory;
    }

    bool isAnyBuried = false;
    usize question = 0;
    for (usize local = 0; local < tile.TexelCount(); ++local) {
        if (centers.At(local).triangle != BakeNoIndex) {
            isBuried[local] = centerQuestions.IsBuried(question) ? 1 : 0;
            isAnyBuried = isAnyBuried || isBuried[local] != 0;
            ++question;
        }
    }

    if (!isAnyBuried && !needsOpenPoints) {
        return ErrorCode::None;
    }

    auto samples = BuildTexelSamplePoints(context.Scene(), context.AllocationIndex(), tile,
                                          context.TrianglesIn(tile), context.Memory());
    if (!samples) {
        return samples.Error();
    }

    const BakeTexelPoints& lightmap = samples.Value();
    // 점이 하나뿐인 texel은 묻혔는지와 관계없이 그 점을 쓴다.
    const auto isAsked = [&](usize local) noexcept {
        return lightmap.PointsOf(static_cast<uint32>(local)).Size() > 1 &&
               (needsOpenPoints || isBuried[local] != 0);
    };
    BuriedQuestions questions(context);
    for (usize local = 0; local < tile.TexelCount(); ++local) {
        const Span<const BakeTexelPoint> points = lightmap.PointsOf(static_cast<uint32>(local));
        for (uint32 index = 0; index < points.Size() && isAsked(local); ++index) {
            if (!questions.Add(points[index], texelOf(local), index)) {
                return ErrorCode::OutOfMemory;
            }
        }
    }

    if (const ErrorCode error = questions.Ask(); error != ErrorCode::None) {
        return error;
    }

    question = 0;
    for (usize local = 0; local < tile.TexelCount(); ++local) {
        const Span<const BakeTexelPoint> points = lightmap.PointsOf(static_cast<uint32>(local));
        const uint32 all = (1u << points.Size()) - 1;
        uint32 open = isAsked(local) ? 0 : all;
        for (uint32 index = 0; index < points.Size() && isAsked(local); ++index) {
            const bool isOpen = !questions.IsBuried(question);
            ++question;
            if (isOpen && open == 0 && isBuried[local] != 0) {
                setPoint(texelOf(local), points[index]);
            }

            open |= isOpen ? 1u << index : 0u;
        }

        if (needsOpenPoints) {
            openPoints_[texelOf(local)] = static_cast<uint8>(open == 0 ? all : open);
        }
    }

    return ErrorCode::None;
}

} // namespace rocks::ignis

#include "BakeAreaShadow.h"

#include <Core/Math/MathUtility.h>
#include <IgnisCore/Backend/BakeShadowUnitData.h>
#include <IgnisCore/Estimate/BakeLightReach.h>

#include "BakeOccluderBatch.h"
#include "BakeShadowDistance.h"
#include "BakeShadowWidth.h"

namespace rocks::ignis {

namespace BakeAreaShadow_cpp {

// 라이트맵 경로와 다른 열을 쓰게 하는 값이다(ASCII "AREA").
constexpr uint32 AreaSalt = 0x41524541u;

// texel에서 이 광원의 표본열 seed다.
uint32 SeedOf(uint32 texelSeed, const LightBakeKey& light) noexcept {
    constexpr uint32 WordBits = 32;
    const uint32 words[] = {
        AreaSalt, static_cast<uint32>(light.low), static_cast<uint32>(light.low >> WordBits),
        static_cast<uint32>(light.high), static_cast<uint32>(light.high >> WordBits)};
    uint32 state = texelSeed;
    for (const uint32 word : words) {
        state = bake_sequence::HashCombine(state, word);
    }

    return state;
}

// 표면 점 하나와 양면인지다.
struct SurfacePoint {
    BakeShadowPoint point;
    bool isTwoSided = false;
};

// texel 하나가 쓰는 점들이다.
struct SurfacePoints {
    const SurfacePoint& For(uint32 sample) const noexcept {
        return values[sample % count];
    }

    SurfacePoint values[BakeMaxTexelPoints];
    uint32 count = 0;
};

SurfacePoints PointsOf(const BakeShadowContext& context, const BakeShadowTexels& texels,
                       Span<const BakeTexelPoint> points, usize texel) noexcept {
    SurfacePoints out;
    for (uint32 index = 0; index < points.Size(); ++index) {
        if ((texels.OpenPointsOf(texel) & (1u << index)) != 0) {
            out.values[out.count] =
                SurfacePoint{BakeShadowPoint{points[index].position, points[index].geometricNormal},
                             context.IsTwoSided(points[index].triangle)};
            ++out.count;
        }
    }

    if (out.count == 0) {
        out.values[0] = SurfacePoint{texels.PointAt(texel), texels.IsTwoSided(texel)};
        out.count = 1;
    }

    return out;
}

// texel 하나의 표본 합이다.
struct Sums {
    double weight = 0.0;
    double visible = 0.0;
};

// 광선이 속한 texel(tile 안 번호)과 표본의 가중이다.
struct SampleTag {
    uint32 local = 0;
    double weight = 0.0;
};

} // namespace BakeAreaShadow_cpp

ErrorCode BakeAreaShadow::FindVisibility() noexcept {
    if (!fractions_.TryResize(context_->TexelCount())) {
        return ErrorCode::OutOfMemory;
    }

    return context_->Splitter().ForEach(context_->TileCount(), [&](usize tile) noexcept {
        const BakeTexelRect rect = context_->TileAt(tile);
        const ErrorCode error = TraceTile(rect);
        context_->Splitter().AddProgress(rect.TexelCount() * uint64{sampleCount_});
        return error;
    });
}

ErrorCode BakeAreaShadow::TraceTile(const BakeTexelRect& tile) noexcept {
    using namespace BakeAreaShadow_cpp;
    auto samplePoints = BuildTexelSamplePoints(context_->Scene(), context_->AllocationIndex(), tile,
                                               context_->TrianglesIn(tile), context_->Memory());
    if (!samplePoints) {
        return samplePoints.Error();
    }

    Array<Sums> sums(context_->Memory());
    if (!sums.TryResize(tile.TexelCount())) {
        return ErrorCode::OutOfMemory;
    }

    BakeOccluderBatch<SampleTag> batch(*context_);
    const auto answer = [&](const SampleTag& tag, float distance) noexcept {
        if (distance < 0.0f) {
            sums[tag.local].visible += tag.weight;
        }
    };
    const auto texelOf = [&](uint32 local) noexcept {
        return context_->TexelAt(tile.x + local % tile.width, tile.y + local / tile.width);
    };
    const uint32 texelCount = static_cast<uint32>(tile.TexelCount());
    for (uint32 local = 0; local < texelCount; ++local) {
        const usize texel = texelOf(local);
        fractions_[texel] = BakeShadowNotCovered;
        if (!texels_->HasPoint(texel) ||
            !DoesBakeLightReach(*emitter_, texels_->PointAt(texel).position)) {
            continue;
        }

        fractions_[texel] = 0.0f;
        const SurfacePoints points =
            PointsOf(*context_, *texels_, samplePoints.Value().PointsOf(local), texel);
        const uint32 seed = SeedOf(context_->SeedAt(texel), emitter_->light->key);
        uint32 count = sampleCount_;
        for (uint32 sample = 0; sample < count; ++sample) {
            BakeSequence sequence(seed, sample);
            const BakeSample4 random = sequence.Next4D();
            const SurfacePoint& from = points.For(sample);
            const BakeLightSample light = SampleBakeLight(*emitter_, from.point.position, random.y,
                                                          random.z, BakeLightUse::Direct);
            if (light.isDelta) {
                // 크기가 없는 광원은 어느 표본이나 같은 점이다.
                count = 1;
            }

            if ((!light.isDelta && !(light.pdf > 0.0f)) ||
                !DoesBakeLightReach(*emitter_, from.point.position)) {
                continue;
            }

            const double weight = light.isDelta ? 1.0 : 1.0 / light.pdf;
            sums[local].weight += weight;
            if (!from.isTwoSided && !(Dot(light.direction, from.point.normal) > 0.0f)) {
                continue;
            }

            const Vec3d direction(light.direction);
            const bool isDirectional = emitter_->light->type == BakeLightType::Directional;
            const BakeLightTarget target{
                isDirectional ? direction : Vec3d(from.point.position) + direction * light.distance,
                isDirectional};
            const BakeRay ray = context_->RayTo(from.point, from.isTwoSided, target);
            if (const ErrorCode error = batch.Add(ray, SampleTag{local, weight}, answer);
                error != ErrorCode::None) {
                return error;
            }
        }
    }

    if (const ErrorCode error = batch.Flush(answer); error != ErrorCode::None) {
        return error;
    }

    for (uint32 local = 0; local < texelCount; ++local) {
        if (sums[local].weight > 0.0) {
            // 더하는 순서가 달라 반올림으로 1을 조금 넘을 수 있다.
            fractions_[texelOf(local)] =
                static_cast<float>(math::Min(sums[local].visible / sums[local].weight, 1.0));
        }
    }

    return ErrorCode::None;
}

bool BakeAreaShadow::IsRelevant() const noexcept {
    constexpr float MinimumFraction = 0.0001f;
    usize coveredCount = 0;
    usize visibleCount = 0;
    bool isAnyVisible = false;
    for (const float fraction : fractions_) {
        coveredCount += fraction >= 0.0f ? 1 : 0;
        visibleCount += fraction > 0.0f ? 1 : 0;
        isAnyVisible = isAnyVisible || fraction > MinimumFraction;
    }

    return isAnyVisible && visibleCount * BakeShadowUnoccludedDivisor >= coveredCount;
}

ErrorCode BakeAreaShadow::WriteTo(Array<float>& channel, float gain) const noexcept {
    return context_->Splitter().ForEach(context_->Resolution(), [&](usize row) noexcept {
        for (uint32 x = 0; x < context_->Resolution(); ++x) {
            const usize texel = context_->TexelAt(x, static_cast<uint32>(row));
            if (fractions_[texel] >= 0.0f && channel[texel] == BakeShadowNotCovered) {
                channel[texel] = SteepenBakeShadow(math::Sqrt(fractions_[texel]), gain);
            }
        }

        return ErrorCode::None;
    });
}

} // namespace rocks::ignis

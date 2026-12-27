#include "AnimationBlendGeometry.h"

#include <AnimationRuntime/Blend/AnimationBlendInput.h>
#include <Core/Algorithms.h>
#include <Core/Assert.h>

// 입력에서 표본 가중을 구한다(Docs/Design/AnimationBlend 4.3–4.5절).
namespace rocks {
namespace animation_blend_sampling {

using namespace animation_blend_detail;

// 같은 표본의 가중은 더한다.
void AddWeight(const AnimationBlendLayout& layout, uint16 sample, float weight,
               AnimationBlendWeights& out) noexcept {
    // 가중이 0인 칸의 표본 번호는 뜻이 없다.
    if (weight <= 0.0f) {
        return;
    }

    const uint32 merged = layout.mergedSamples[sample];
    for (AnimationBlendWeight& existing : out) {
        if (existing.sample == merged) {
            existing.weight += weight;
            return;
        }
    }

    out.PushBack(AnimationBlendWeight{merged, weight});
}

// 격자의 한 축에서 입력을 둘러싼 두 점이다.
struct GridSpan {
    uint32 before = 0;
    uint32 after = 0;
    // after에 가까울수록 1이다.
    float fraction = 0.0f;
};

GridSpan FindGridSpan(double coordinate, uint32 count) noexcept {
    GridSpan out;
    if (count == 1) {
        return out;
    }

    const uint32 divisions = count - 1;
    const double scaled = math::Clamp(coordinate, 0.0, 1.0) * static_cast<double>(divisions);
    out.before = math::Min(static_cast<uint32>(scaled), divisions - 1);
    out.after = out.before + 1;
    out.fraction = static_cast<float>(scaled - static_cast<double>(out.before));
    return out;
}

void AddGridPoint(const AnimationBlendLayout& layout, uint32 x, uint32 y, float weight,
                  AnimationBlendWeights& out) noexcept {
    const AnimationBlendGridPoint& point = layout.grid[y * layout.gridCounts[0] + x];
    for (uint32 index = 0; index < AnimationBlendGridPoint::SampleCount; ++index) {
        AddWeight(layout, point.samples[index], point.weights[index] * weight, out);
    }
}

void BlendGrid(const AnimationBlendLayout& layout, Vec2d point,
               AnimationBlendWeights& out) noexcept {
    const GridSpan x = FindGridSpan(point.x, layout.gridCounts[0]);
    const GridSpan y = FindGridSpan(point.y, layout.gridCounts[1]);
    AddGridPoint(layout, x.before, y.before, (1.0f - x.fraction) * (1.0f - y.fraction), out);
    AddGridPoint(layout, x.after, y.before, x.fraction * (1.0f - y.fraction), out);
    AddGridPoint(layout, x.before, y.after, (1.0f - x.fraction) * y.fraction, out);
    AddGridPoint(layout, x.after, y.after, x.fraction * y.fraction, out);
}

// 가중이 큰 순서로 놓고, 0으로 보는 것을 빼고, 합이 1이 되게 나눈다.
void FinishWeights(AnimationBlendWeights& out) noexcept {
    algo::Sort(out.View(),
               [](const AnimationBlendWeight& left, const AnimationBlendWeight& right) noexcept {
                   return left.weight != right.weight ? left.weight > right.weight
                                                      : left.sample < right.sample;
               });
    while (out.Size() > 1 && out[out.Size() - 1].weight <= ZeroAnimationBlendWeight) {
        (void)out.PopBack();
    }

    float total = 0.0f;
    for (const AnimationBlendWeight& weight : out) {
        total += weight.weight;
    }

    for (AnimationBlendWeight& weight : out) {
        weight.weight /= total;
    }
}

} // namespace animation_blend_sampling

void FindAnimationBlendWeights(Span<const AnimationBlendAxis> axes,
                               const AnimationBlendLayout& layout, Vec2d input, uint32& triangle,
                               AnimationBlendWeights& out) noexcept {
    using namespace animation_blend_sampling;
    ROCKS_ASSERT(math::IsFinite(input.x) && math::IsFinite(input.y));
    out.Clear();
    const Vec2d point = NormalizeAnimationBlendInput(axes, ClampAnimationBlendInput(axes, input));
    if (!layout.grid.IsEmpty()) {
        BlendGrid(layout, point, out);
        FinishWeights(out);
        return;
    }

    const BlendedSamples blended =
        layout.triangles.IsEmpty()
            ? BlendOnLine(layout, Dot(point - layout.lineOrigin, layout.lineStep))
            : BlendInTriangles(layout, point, Vec2d::One(), triangle);
    for (uint32 index = 0; index < blended.count; ++index) {
        AddWeight(layout, blended.samples[index], static_cast<float>(blended.weights[index]), out);
    }

    FinishWeights(out);
}

} // namespace rocks

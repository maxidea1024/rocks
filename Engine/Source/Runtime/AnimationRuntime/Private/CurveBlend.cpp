#include "CurveSetAccess.h"
#include "PoseMath.h"
#include <Animation/ClipSource.h>
#include <AnimationRuntime/CurveBlend.h>
#include <Core/Algorithms.h>
#include <Core/Assert.h>

namespace rocks {

namespace {

// weight를 1로 보는 허용 오차다(UE FMath::IsNearlyEqual 기본 UE_SMALL_NUMBER — Override).
constexpr float CurveUnitWeightTolerance = 1.0e-8f;

// 합집합에서 값이 있는 쪽이다(UE ENamedValueUnionFlags).
enum class CurveUnion : uint8 {
    First = 1,
    Second = 2,
    Both = 3
};

bool CurveUnionHasSecond(CurveUnion which) noexcept {
    return which != CurveUnion::First;
}

bool CurveUnionHasFirst(CurveUnion which) noexcept {
    return which != CurveUnion::Second;
}

usize CurveUnionSize(Span<const CurveValue> first, Span<const CurveValue> second) noexcept {
    usize i = 0;
    usize j = 0;
    usize count = 0;
    while (i < first.Size() && j < second.Size()) {
        if (first[i].name == second[j].name) {
            ++i;
            ++j;
        } else if (animation_runtime_detail::CurveNameLess(first[i].name, second[j].name)) {
            ++i;
        } else {
            ++j;
        }

        ++count;
    }

    return count + (first.Size() - i) + (second.Size() - j);
}

// target ∪= other, 원소마다 predicate(target 값, other 값, 있는 쪽)를 부른다(UE Union 2인자).
template <typename Predicate>
Result<void> UnionInPlace(CurveSet& target, const CurveSet& other, Predicate predicate) noexcept {
    ROCKS_ASSERT(&target != &other);
    Array<CurveValue>& values = animation_runtime_detail::CurveSetAccess::Values(target);
    const Span<const CurveValue> source = other.Values();
    const usize firstCount = values.Size();
    const usize count = CurveUnionSize(values.View(), source);
    if (auto resized = values.TryResize(count); !resized) {
        return resized;
    }

    // 뒤에서부터 합친다(쓰는 칸 k는 늘 읽는 칸 i 이상이다).
    usize i = firstCount;
    usize j = source.Size();
    usize k = count;
    while (k > 0) {
        --k;
        CurveValue merged;
        if (i > 0 && j > 0 && values[i - 1].name == source[j - 1].name) {
            merged = values[i - 1];
            predicate(merged.value, source[j - 1].value, CurveUnion::Both);
            --i;
            --j;
        } else if (i > 0 && (j == 0 || animation_runtime_detail::CurveNameLess(
                                           source[j - 1].name, values[i - 1].name))) {
            merged = values[i - 1];
            predicate(merged.value, 0.0f, CurveUnion::First);
            --i;
        } else {
            merged.name = source[j - 1].name;
            predicate(merged.value, source[j - 1].value, CurveUnion::Second);
            --j;
        }

        values[k] = merged;
    }

    return Result<void>::Success();
}

// out = a ∪ b, 원소마다 predicate(out 값, a 값, b 값, 있는 쪽)를 부른다(UE Union 3인자).
template <typename Predicate>
Result<void> UnionInto(CurveSet& out, const CurveSet& a, const CurveSet& b,
                       Predicate predicate) noexcept {
    ROCKS_ASSERT(&out != &a && &out != &b);
    Array<CurveValue>& values = animation_runtime_detail::CurveSetAccess::Values(out);
    const Span<const CurveValue> first = a.Values();
    const Span<const CurveValue> second = b.Values();
    if (auto reserved = values.TryReserve(CurveUnionSize(first, second)); !reserved) {
        return reserved;
    }

    values.Clear();
    usize i = 0;
    usize j = 0;
    while (i < first.Size() || j < second.Size()) {
        CurveValue merged;
        if (i < first.Size() && j < second.Size() && first[i].name == second[j].name) {
            merged.name = first[i].name;
            predicate(merged.value, first[i].value, second[j].value, CurveUnion::Both);
            ++i;
            ++j;
        } else if (i < first.Size() &&
                   (j == second.Size() ||
                    animation_runtime_detail::CurveNameLess(first[i].name, second[j].name))) {
            merged.name = first[i].name;
            predicate(merged.value, first[i].value, 0.0f, CurveUnion::First);
            ++i;
        } else {
            merged.name = second[j].name;
            predicate(merged.value, 0.0f, second[j].value, CurveUnion::Second);
            ++j;
        }

        // 용량을 미리 잡았으므로 실패하지 않는다.
        (void)values.TryPushBack(merged);
    }

    return Result<void>::Success();
}

float CurveLerp(float a, float b, float alpha) noexcept {
    return a + (b - a) * alpha;
}

bool IsZeroCurveAlpha(float alpha) noexcept {
    return !animation_runtime_detail::IsRelevantWeight(math::Abs(alpha));
}

bool IsUnitCurveAlpha(float alpha) noexcept {
    return !animation_runtime_detail::IsRelevantWeight(math::Abs(alpha - 1.0f));
}

} // namespace

Result<void> EvaluateClipCurveSet(const ClipPlayback& playback, double seconds,
                                  CurveSet& out) noexcept {
    Array<CurveValue>& values = animation_runtime_detail::CurveSetAccess::Values(out);
    if (auto reserved = values.TryReserve(playback.curves.Size()); !reserved) {
        return reserved;
    }

    values.Clear();
    const float time = static_cast<float>(seconds);
    for (const ClipCurve& curve : playback.curves) {
        CurveValue entry;
        entry.name = curve.name;
        entry.value = curve.curve.Evaluate(time);
        (void)values.TryPushBack(entry);
    }

    algo::Sort(values.View(), [](const CurveValue& left, const CurveValue& right) noexcept {
        return animation_runtime_detail::CurveNameLess(left.name, right.name);
    });
    // 재생 데이터 커브 이름은 겹치지 않는다(쿠킹 검증 — 7.5절).
    for (usize index = 1; index < values.Size(); ++index) {
        ROCKS_ASSERT(!(values[index - 1].name == values[index].name));
    }

    return Result<void>::Success();
}

Result<void> OverrideCurves(CurveSet& out, const CurveSet& source, float weight) noexcept {
    ROCKS_ASSERT(&out != &source);
    Array<CurveValue>& values = animation_runtime_detail::CurveSetAccess::Values(out);
    if (auto reserved = values.TryReserve(source.Size()); !reserved) {
        return reserved;
    }

    values.Clear();
    const bool scale = math::Abs(weight - 1.0f) > CurveUnitWeightTolerance;
    for (const CurveValue& entry : source.Values()) {
        CurveValue copied = entry;
        if (scale) {
            copied.value *= weight;
        }

        (void)values.TryPushBack(copied);
    }

    return Result<void>::Success();
}

Result<void> AccumulateCurves(CurveSet& target, const CurveSet& additive, float weight) noexcept {
    if (!animation_runtime_detail::IsRelevantWeight(weight)) {
        return Result<void>::Success();
    }

    return UnionInPlace(target, additive, [weight](float& value, float other, CurveUnion) noexcept {
        value += other * weight;
    });
}

Result<void> LerpCurves(CurveSet& out, const CurveSet& a, const CurveSet& b, float alpha) noexcept {
    if (IsZeroCurveAlpha(alpha)) {
        return OverrideCurves(out, a);
    }

    if (IsUnitCurveAlpha(alpha)) {
        return OverrideCurves(out, b);
    }

    return UnionInto(out, a, b, [alpha](float& value, float first, float second, CurveUnion) {
        value = CurveLerp(first, second, alpha);
    });
}

Result<void> LerpCurvesTo(CurveSet& target, const CurveSet& other, float alpha) noexcept {
    if (IsZeroCurveAlpha(alpha)) {
        return Result<void>::Success();
    }

    if (IsUnitCurveAlpha(alpha)) {
        return OverrideCurves(target, other);
    }

    return UnionInPlace(target, other, [alpha](float& value, float second, CurveUnion) noexcept {
        value = CurveLerp(value, second, alpha);
    });
}

Result<void> LerpValidCurves(CurveSet& out, const CurveSet& a, const CurveSet& b,
                             float alpha) noexcept {
    return UnionInto(out, a, b,
                     [alpha](float& value, float first, float second, CurveUnion which) noexcept {
                         if (which == CurveUnion::Both) {
                             value = CurveLerp(first, second, alpha);
                         } else {
                             value = CurveUnionHasFirst(which) ? first : second;
                         }
                     });
}

Result<void> LerpValidCurvesTo(CurveSet& target, const CurveSet& other, float alpha) noexcept {
    return UnionInPlace(target, other,
                        [alpha](float& value, float second, CurveUnion which) noexcept {
                            if (which == CurveUnion::Both) {
                                value = CurveLerp(value, second, alpha);
                            } else if (which == CurveUnion::Second) {
                                value = second;
                            }
                        });
}

Result<void> ConvertCurvesToAdditive(CurveSet& target, const CurveSet& base) noexcept {
    return UnionInPlace(target, base,
                        [](float& value, float other, CurveUnion) noexcept { value -= other; });
}

Result<void> MaxCurves(CurveSet& target, const CurveSet& other) noexcept {
    return UnionInPlace(target, other, [](float& value, float second, CurveUnion which) noexcept {
        if (which == CurveUnion::Both) {
            value = value > second ? value : second;
        } else if (which == CurveUnion::Second) {
            value = second;
        }
    });
}

Result<void> MinCurves(CurveSet& target, const CurveSet& other) noexcept {
    return UnionInPlace(target, other, [](float& value, float second, CurveUnion which) noexcept {
        if (which == CurveUnion::Both) {
            value = value < second ? value : second;
        } else if (which == CurveUnion::Second) {
            value = second;
        }
    });
}

Result<void> CombineCurves(CurveSet& target, const CurveSet& other) noexcept {
    return UnionInPlace(target, other, [](float& value, float second, CurveUnion which) noexcept {
        if (CurveUnionHasSecond(which)) {
            value = second;
        }
    });
}

Result<void> CombinePreservedCurves(CurveSet& target, const CurveSet& other) noexcept {
    return UnionInPlace(target, other, [](float& value, float second, CurveUnion which) noexcept {
        if (!CurveUnionHasFirst(which)) {
            value = second;
        }
    });
}

namespace {

void CheckCurveSources(Span<const CurveSet* const> sources, Span<const float> weights,
                       const CurveSet& out) noexcept {
    ROCKS_ASSERT(sources.Size() == weights.Size());
    for (const CurveSet* source : sources) {
        ROCKS_ASSERT(source != nullptr && source != &out);
        (void)source;
    }

    (void)out;
}

// out = Σ source(i) · (weight(i) / divisor)(UE BlendCurves — NormalizeByWeight는 나눈 가중 배열을
// 따로 만들지만 값은 같다). count ≥ 1이다.
template <typename SourceAt, typename WeightAt>
Result<void> BlendCurvesDivided(usize count, const SourceAt& sourceAt, const WeightAt& weightAt,
                                float divisor, CurveSet& out) noexcept {
    if (auto overridden = OverrideCurves(out, sourceAt(0), weightAt(0) / divisor); !overridden) {
        return overridden;
    }

    for (usize index = 1; index < count; ++index) {
        if (auto accumulated = AccumulateCurves(out, sourceAt(index), weightAt(index) / divisor);
            !accumulated) {
            return accumulated;
        }
    }

    return Result<void>::Success();
}

// UE BlendCurves(…, ECurveBlendOption). 묶음·가중을 번호로 읽어 목록을 따로 만들지 않는다(본별
// 커브가 [base, blend…] 목록을 할당·상한 없이 쓴다). count ≥ 1이다.
template <typename SourceAt, typename WeightAt>
Result<void> BlendCurvesWithOptionAt(usize count, const SourceAt& sourceAt,
                                     const WeightAt& weightAt, CurveBlendOption option,
                                     CurveSet& out) noexcept {
    switch (option) {
    case CurveBlendOption::BlendByWeight:
        return BlendCurvesDivided(count, sourceAt, weightAt, 1.0f, out);
    case CurveBlendOption::NormalizeByWeight: {
        float sum = 0.0f;
        for (usize index = 0; index < count; ++index) {
            sum += weightAt(index);
        }

        return BlendCurvesDivided(count, sourceAt, weightAt,
                                  animation_runtime_detail::IsRelevantWeight(sum) ? sum : 1.0f,
                                  out);
    }
    case CurveBlendOption::Override:
    case CurveBlendOption::DoNotOverride:
    case CurveBlendOption::UseBasePose:
    case CurveBlendOption::UseMaxValue:
    case CurveBlendOption::UseMinValue:
        break;
    }

    if (auto overridden = OverrideCurves(out, sourceAt(0), weightAt(0)); !overridden) {
        return overridden;
    }

    if (option == CurveBlendOption::UseBasePose) {
        return Result<void>::Success();
    }

    for (usize index = 1; index < count; ++index) {
        const CurveSet& source = sourceAt(index);
        Result<void> combined = Result<void>::Success();
        switch (option) {
        case CurveBlendOption::UseMaxValue:
            combined = MaxCurves(out, source);
            break;
        case CurveBlendOption::UseMinValue:
            combined = MinCurves(out, source);
            break;
        case CurveBlendOption::DoNotOverride:
            combined = CombinePreservedCurves(out, source);
            break;
        case CurveBlendOption::Override:
        case CurveBlendOption::NormalizeByWeight:
        case CurveBlendOption::BlendByWeight:
        case CurveBlendOption::UseBasePose:
            combined = CombineCurves(out, source);
            break;
        }

        if (!combined) {
            return combined;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> BlendCurves(Span<const CurveSet* const> sources, Span<const float> weights,
                         CurveSet& out) noexcept {
    return BlendCurvesWithOption(sources, weights, CurveBlendOption::BlendByWeight, out);
}

Result<void> BlendCurvesWithOption(Span<const CurveSet* const> sources, Span<const float> weights,
                                   CurveBlendOption option, CurveSet& out) noexcept {
    CheckCurveSources(sources, weights, out);
    if (sources.IsEmpty()) {
        return Result<void>::Success();
    }

    return BlendCurvesWithOptionAt(
        sources.Size(), [&](usize index) noexcept -> const CurveSet& { return *sources[index]; },
        [&](usize index) noexcept { return weights[index]; }, option, out);
}

Result<void> BlendCurvesPerBoneFilter(const CurveSet& base, Span<const CurveSet* const> blendCurves,
                                      Span<const float> maxPoseWeights, CurveBlendOption option,
                                      CurveSet& out) noexcept {
    ROCKS_ASSERT(blendCurves.Size() == maxPoseWeights.Size());
    ROCKS_ASSERT(&base != &out);
    CheckCurveSources(blendCurves, maxPoseWeights, out);
    if (blendCurves.IsEmpty()) {
        return Result<void>::Success();
    }

    // [base, blendCurves…]·[1, maxPoseWeights…]다.
    return BlendCurvesWithOptionAt(
        blendCurves.Size() + 1,
        [&](usize index) noexcept -> const CurveSet& {
            return index == 0 ? base : *blendCurves[index - 1];
        },
        [&](usize index) noexcept { return index == 0 ? 1.0f : maxPoseWeights[index - 1]; }, option,
        out);
}

} // namespace rocks

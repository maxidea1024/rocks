#include "PlumeAllocator.h"

#include <Base/NumericLimits.h>
#include <Core/Hash/Fnv1a.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Curves/TangentCurve.h>
#include <Platform/Memory.h>
#include <Plume/PlumeCurveLutBake.h>

// 커브 포트 LUT 굽기·표본이다(Docs/Design/Plume/09-DataPorts/09.11-Pu8eCurvePorts.ko.md 9.11.3·
// 9.11.4·9.11.6절). 식은 UE NiagaraDataInterfaceCurveBase.cpp·NiagaraDataInterfaceCurve.cpp(와 성분
// 커브 class들)의 연산 차례 그대로다. 곱셈·덧셈은 따로 반올림한다(빌드의 -ffp-contract=off).
namespace rocks {

namespace {

// UE가 성분 4 LUT를 벡터 판으로 검사하는 성분 수다(PassesErrorThresholdVectorized<4>).
constexpr uint32 VectorizedComponents = 4;

// 정수 표본 번호가 될 수 있는 samplesMinusOne의 상한이다(처음 굽는 표본 수 − 1).
constexpr float MaxSamplesMinusOne = static_cast<float>(PlumeCurveLutDefaultWidth - 1);

struct TimeRange {
    float minTime = 0.0f;
    float maxTime = 1.0f;
    float invTimeRange = 1.0f;
};

Result<void> CheckCurves(Span<const TangentCurve* const> curves) noexcept {
    if (curves.IsEmpty() || curves.Size() > PlumeCurveMaxComponents) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const TangentCurve* curve : curves) {
        if (curve == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

// UE UpdateTimeRanges(성분 커브 class — FLT_MAX부터 키 있는 커브의 min·max).
TimeRange ComputeTimeRange(Span<const TangentCurve* const> curves) noexcept {
    bool anyKeys = false;
    for (const TangentCurve* curve : curves) {
        anyKeys = anyKeys || curve->KeyCount() > 0;
    }

    if (!anyKeys) {
        return TimeRange{};
    }

    TimeRange range;
    range.minTime = NumericLimits<float>::Max();
    for (const TangentCurve* curve : curves) {
        range.minTime =
            math::Min(curve->KeyCount() > 0 ? curve->Keys()[0].time : range.minTime, range.minTime);
    }

    range.maxTime = -NumericLimits<float>::Max();
    for (const TangentCurve* curve : curves) {
        const usize count = curve->KeyCount();
        range.maxTime =
            math::Max(count > 0 ? curve->Keys()[count - 1].time : range.maxTime, range.maxTime);
    }

    range.invTimeRange = 1.0f / (range.maxTime - range.minTime);
    return range;
}

// UE BuildLUT(NumEntries)를 out에 채운다(out은 비어 있다).
Result<void> BuildLut(Span<const TangentCurve* const> curves, const TimeRange& range,
                      uint32 entries, Array<float>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(static_cast<usize>(entries) * curves.Size()); !reserved) {
        return reserved;
    }

    const float invEntry = (entries > 1) ? (1.0f / (static_cast<float>(entries) - 1.0f)) : 0.0f;
    for (uint32 index = 0; index < entries; ++index) {
        // UE UnnormalizeTime: (T / LUTInvTimeRange) + LUTMinTime.
        const float x =
            ((static_cast<float>(index) * invEntry) / range.invTimeRange) + range.minTime;
        for (const TangentCurve* curve : curves) {
            if (auto pushed = out.TryPushBack(curve->Evaluate(x)); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

// UE FMath::Lerp: A + Alpha * (B - A).
float ScalarLerp(float a, float b, float alpha) noexcept {
    return a + alpha * (b - a);
}

// UE VectorLerp(FMA 없는 Win64 판 — PUD278): VectorMultiplyAdd(B, Alpha, A * (1 - Alpha)).
float VectorLerp(float a, float b, float alpha) noexcept {
    const float scaledA = a * (1.0f - alpha);
    const float scaledB = b * alpha;
    return scaledB + scaledA;
}

struct SamplePair {
    int32 first = 0;
    int32 second = 0;
    float alpha = 0.0f;
};

// 오차 검사의 표본 자리(UE PassesErrorThreshold의 Lhs·Rhs 식). vectorized면 Frac 대신
// x − trunc(x)다(UE 벡터 판).
SamplePair Locate(float normalized, int32 samples, bool vectorized) noexcept {
    const float scaled = normalized * static_cast<float>(samples);
    SamplePair pair;
    pair.alpha = vectorized ? scaled - math::Trunc(scaled) : scaled - math::Floor(scaled);
    pair.first = math::Min(static_cast<int32>(math::Floor(scaled)), samples - 1);
    pair.second = math::Min(pair.first + 1, samples - 1);
    return pair;
}

// UE PassesErrorThreshold(성분 1–3)·PassesErrorThresholdVectorized<4>(성분 4).
bool PassesErrorThreshold(const Array<float>& current, const Array<float>& resampled,
                          uint32 components, float threshold) noexcept {
    const bool vectorized = components == VectorizedComponents;
    const int32 currentSamples = static_cast<int32>(current.Size() / components);
    const int32 newSamples = static_cast<int32>(resampled.Size() / components);
    for (int32 sample = 0; sample < currentSamples; ++sample) {
        const float normalized =
            static_cast<float>(sample) / static_cast<float>(currentSamples - 1);
        const SamplePair left = Locate(normalized, currentSamples, vectorized);
        const SamplePair right = Locate(normalized, newSamples, vectorized);
        for (uint32 component = 0; component < components; ++component) {
            const float leftA = current[static_cast<usize>(left.first) * components + component];
            const float leftB = current[static_cast<usize>(left.second) * components + component];
            const float rightA =
                resampled[static_cast<usize>(right.first) * components + component];
            const float rightB =
                resampled[static_cast<usize>(right.second) * components + component];
            const float leftValue = vectorized ? VectorLerp(leftA, leftB, left.alpha)
                                               : ScalarLerp(leftA, leftB, left.alpha);
            const float rightValue = vectorized ? VectorLerp(rightA, rightB, right.alpha)
                                                : ScalarLerp(rightA, rightB, right.alpha);
            // UE: Error > ErrorThreshold(벡터 판 VectorAnyGreaterThan — NaN 오차는 둘 다 통과).
            if (math::Abs(leftValue - rightValue) > threshold) {
                return false;
            }
        }
    }

    return true;
}

// UE OptimizeLUT.
Result<void> OptimizeLut(Span<const TangentCurve* const> curves, const TimeRange& range,
                         const PlumeCurveLutSettings& settings, Array<float>& values) noexcept {
    // UE: ErrorThreshold <= 0이면 하지 않는다(NaN 임계값은 UE처럼 계속 — 모든 오차가 통과).
    if (!settings.optimize || settings.threshold <= 0.0f) {
        return Result<void>::Success();
    }

    const uint32 components = static_cast<uint32>(curves.Size());
    const uint32 currentSamples = static_cast<uint32>(values.Size() / components);
    Array<float> resampled(values.GetAllocator());
    for (uint32 samples = 1; samples < currentSamples; ++samples) {
        if (auto built = BuildLut(curves, range, samples, resampled); !built) {
            return built;
        }

        if (PassesErrorThreshold(values, resampled, components, settings.threshold)) {
            values = Move(resampled);
            break;
        }
    }

    return Result<void>::Success();
}

// hash 입력 byte 줄에 값 하나를 작은 끝으로 더한다.
template <typename T>
Result<void> AppendBytes(Array<uint8>& bytes, T value) noexcept {
    uint8 raw[sizeof(T)];
    platform::MemoryCopy(raw, &value, sizeof(T));
    return bytes.TryAppend(Span<const uint8>(raw, sizeof(T)));
}

Result<void> AppendCurve(Array<uint8>& bytes, const TangentCurve& curve) noexcept {
    const bool hasDefault = curve.defaultValue.HasValue();
    if (auto added = AppendBytes<uint8>(bytes, hasDefault ? 1 : 0); !added) {
        return added;
    }

    if (auto added = AppendBytes<float>(bytes, hasDefault ? *curve.defaultValue : 0.0f); !added) {
        return added;
    }

    if (auto added = AppendBytes<uint8>(bytes, static_cast<uint8>(curve.preExtrapolation));
        !added) {
        return added;
    }

    if (auto added = AppendBytes<uint8>(bytes, static_cast<uint8>(curve.postExtrapolation));
        !added) {
        return added;
    }

    if (auto added = AppendBytes<uint64>(bytes, static_cast<uint64>(curve.KeyCount())); !added) {
        return added;
    }

    for (const TangentCurveKey& key : curve.Keys()) {
        const float floats[] = {key.time,          key.value,
                                key.arriveTangent, key.arriveTangentWeight,
                                key.leaveTangent,  key.leaveTangentWeight};
        for (const float value : floats) {
            if (auto added = AppendBytes<float>(bytes, value); !added) {
                return added;
            }
        }

        const uint8 modes[] = {static_cast<uint8>(key.interp), static_cast<uint8>(key.tangentMode),
                               static_cast<uint8>(key.tangentWeight)};
        if (auto added = bytes.TryAppend(Span<const uint8>(modes)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<uint64> PlumeCurveLutSourceHash(Span<const TangentCurve* const> curves,
                                       const PlumeCurveLutSettings& settings) noexcept {
    if (auto checked = CheckCurves(curves); !checked) {
        return Result<uint64>::Failure(checked.Error());
    }

    Array<uint8> bytes(detail::PlumeAllocator());
    if (auto added = AppendBytes<uint32>(bytes, PlumeCurveLutBakeVersion); !added) {
        return Result<uint64>::Failure(added.Error());
    }

    if (auto added = AppendBytes<uint32>(bytes, static_cast<uint32>(curves.Size())); !added) {
        return Result<uint64>::Failure(added.Error());
    }

    for (const TangentCurve* curve : curves) {
        if (auto added = AppendCurve(bytes, *curve); !added) {
            return Result<uint64>::Failure(added.Error());
        }
    }

    const uint8 flags[] = {static_cast<uint8>(settings.useLut ? 1 : 0),
                           static_cast<uint8>(settings.optimize ? 1 : 0)};
    if (auto added = bytes.TryAppend(Span<const uint8>(flags)); !added) {
        return Result<uint64>::Failure(added.Error());
    }

    if (auto added = AppendBytes<float>(bytes, settings.threshold); !added) {
        return Result<uint64>::Failure(added.Error());
    }

    // 쿠킹 결과에 남는 확인값이라 알고리즘이 고정인 원값 FNV-1a 64를 쓴다(HashStringBytes는 실행 중
    // 분포용으로 섞어 영속값이 아니다).
    const uint64 hash =
        Fnv1a64(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));
    return Result<uint64>::Success(hash == 0 ? 1 : hash);
}

Result<PlumeCurveLut> PlumeBakeCurveLut(Span<const TangentCurve* const> curves,
                                        const PlumeCurveLutSettings& settings) noexcept {
    if (auto checked = CheckCurves(curves); !checked) {
        return Result<PlumeCurveLut>::Failure(checked.Error());
    }

    auto hash = PlumeCurveLutSourceHash(curves, settings);
    if (!hash) {
        return Result<PlumeCurveLut>::Failure(hash.Error());
    }

    const uint32 components = static_cast<uint32>(curves.Size());
    const TimeRange range = ComputeTimeRange(curves);
    PlumeCurveLut lut(detail::PlumeAllocator());
    lut.minTime = range.minTime;
    lut.maxTime = range.maxTime;
    lut.invTimeRange = range.invTimeRange;
    if (settings.useLut) {
        if (auto built = BuildLut(curves, range, PlumeCurveLutDefaultWidth, lut.values); !built) {
            return Result<PlumeCurveLut>::Failure(built.Error());
        }

        if (auto optimized = OptimizeLut(curves, range, settings, lut.values); !optimized) {
            return Result<PlumeCurveLut>::Failure(optimized.Error());
        }

        lut.samplesMinusOne = static_cast<float>(lut.values.Size() / components - 1);
    }

    if (!settings.useLut || lut.values.IsEmpty()) {
        // UE SetDefaultLUT: 성분 수만큼 0, 표본 수 − 1은 0.
        lut.values.Clear();
        if (auto resized = lut.values.TryResize(components); !resized) {
            return Result<PlumeCurveLut>::Failure(resized.Error());
        }

        for (float& value : lut.values) {
            value = 0.0f;
        }

        lut.samplesMinusOne = 0.0f;
    }

    lut.sourceHash = hash.Value();
    return Result<PlumeCurveLut>::Success(Move(lut));
}

float PlumeSampleCurveLut(const PlumeCurveLut& lut, uint32 components, uint32 component,
                          float x) noexcept {
    // UE: FMath::Clamp(NormalizeTime(X) * LUTNumSamplesMinusOne, 0, LUTNumSamplesMinusOne) —
    // Clamp = Max(Min(X, Max), Min).
    const float normalized = (x - lut.minTime) * lut.invTimeRange;
    const float remapped =
        math::Max(math::Min(normalized * lut.samplesMinusOne, lut.samplesMinusOne), 0.0f);
    const float previous = math::Trunc(remapped);
    const float next = previous < lut.samplesMinusOne ? previous + 1.0f : previous;
    const float alpha = remapped - previous;
    const float componentsFloat = static_cast<float>(components);
    const usize first =
        static_cast<usize>(static_cast<int32>(previous * componentsFloat)) + component;
    const usize second = static_cast<usize>(static_cast<int32>(next * componentsFloat)) + component;
    return ScalarLerp(lut.values[first], lut.values[second], alpha);
}

bool PlumeCurveLutUsable(const PlumeCurveLut& lut, uint32 components, uint64 hash) noexcept {
    if (components == 0 || components > PlumeCurveMaxComponents || lut.sourceHash != hash ||
        !math::IsFinite(lut.samplesMinusOne) || lut.samplesMinusOne < 0.0f ||
        lut.samplesMinusOne > MaxSamplesMinusOne ||
        math::Trunc(lut.samplesMinusOne) != lut.samplesMinusOne) {
        return false;
    }

    const usize samples = static_cast<usize>(lut.samplesMinusOne) + 1;
    return lut.values.Size() == samples * components;
}

} // namespace rocks

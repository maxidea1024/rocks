#include <Audio/WaveTableBuild.h>

#include <Audio/ControlModulationMath.h>
#include <Audio/WaveTableSampler.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

namespace rocks::audio {

namespace {

using platform::PlatformMath;

constexpr double WaveTablePi = math::Pi<double>;
constexpr double WaveTableLnTen = 2.302585092994046;
constexpr double WaveTableHalf = 0.5;
// 원본 표본 수 상한(uint32 색인)이다.
constexpr usize MaxWaveTableSourceSamples = NumericLimits<uint32>::Max();
// uint32 범위 끝(2^32)이다(float 색인을 정수로 바꾸기 전 범위 검사).
constexpr float WaveTableUint32Range = 4294967296.0f;

// NaN은 그대로 둔다(BuildWaveTableCurve가 오류로 거른다).
float ClampCurveValue(float value, float low, float high) noexcept {
    if (value < low) {
        return low;
    }

    return value > high ? high : value;
}

bool IsRatio(float value) noexcept {
    return PlatformMath::IsFinite(value) && value >= 0.0f && value <= 1.0f;
}

ControlCurveKind ToControlCurve(WaveTableCurve curve) noexcept {
    // ControlCurveKind는 SCurve·SinFull 순서가 반대라 형변환하지 않는다.
    switch (curve) {
    case WaveTableCurve::LinearInverse:
        return ControlCurveKind::LinearInverse;
    case WaveTableCurve::Exp:
        return ControlCurveKind::Exp;
    case WaveTableCurve::ExpInverse:
        return ControlCurveKind::ExpInverse;
    case WaveTableCurve::Log:
        return ControlCurveKind::Log;
    case WaveTableCurve::Sin:
        return ControlCurveKind::Sin;
    case WaveTableCurve::SinFull:
        return ControlCurveKind::SinFull;
    case WaveTableCurve::SCurve:
        return ControlCurveKind::SCurve;
    case WaveTableCurve::Linear:
    default:
        return ControlCurveKind::Linear;
    }
}

// 양극 곡선 식이다(UE SampleCurveBipolar — 자르기 전).
float BipolarCurve(WaveTableCurve curve, double scalar, double x) noexcept {
    switch (curve) {
    case WaveTableCurve::LinearInverse:
        return static_cast<float>(1.0 - 2.0 * x);
    case WaveTableCurve::Exp:
        return static_cast<float>(x * PlatformMath::Exp(scalar * (x - 1.0) * WaveTableLnTen) -
                                  WaveTableHalf);
    case WaveTableCurve::ExpInverse:
        return static_cast<float>((x - 1.0) * PlatformMath::Exp(-scalar * x * WaveTableLnTen) +
                                  WaveTableHalf);
    case WaveTableCurve::Log:
        return static_cast<float>(scalar * PlatformMath::Log(x) / WaveTableLnTen + WaveTableHalf);
    case WaveTableCurve::Sin:
        return static_cast<float>(PlatformMath::Sin(WaveTablePi * x * WaveTableHalf) -
                                  WaveTableHalf);
    case WaveTableCurve::SCurve:
        return static_cast<float>(WaveTableHalf *
                                  PlatformMath::Sin(WaveTablePi * x - WaveTablePi * WaveTableHalf));
    case WaveTableCurve::SinFull:
        return static_cast<float>(PlatformMath::Sin(2.0 * WaveTablePi * x));
    case WaveTableCurve::Linear:
    default:
        return static_cast<float>(2.0 * x - 1.0);
    }
}

float CurveValue(WaveTableCurve curve, float scalar, bool bipolar,
                 const WaveTableCurveEvaluator& evaluator, float x) noexcept {
    const float clampedX = ClampCurveValue(x, 0.0f, 1.0f);
    const bool evaluated = curve == WaveTableCurve::Shared || curve == WaveTableCurve::Custom;
    if (bipolar) {
        const float value = evaluated ? evaluator.evaluate(evaluator.context, clampedX)
                                      : BipolarCurve(curve, scalar, clampedX);
        return ClampCurveValue(value, -1.0f, 1.0f);
    }

    const float value = evaluated ? evaluator.evaluate(evaluator.context, clampedX)
                                  : ApplyControlCurve(ToControlCurve(curve), scalar, clampedX);
    return ClampCurveValue(value, 0.0f, 1.0f);
}

double Average(Span<const float> values) noexcept {
    double sum = 0.0;
    for (usize i = 0; i < values.Size(); ++i) {
        sum += values[i];
    }

    return sum / static_cast<double>(values.Size());
}

} // namespace

Result<void> BuildWaveTableCurve(WaveTableCurve curve, float scalar, bool bipolar,
                                 const WaveTableCurveEvaluator& evaluator, Span<float> out,
                                 float& finalValue) noexcept {
    const bool evaluated = curve == WaveTableCurve::Shared || curve == WaveTableCurve::Custom;
    if (out.IsEmpty() || out.Size() > MaxWaveTableEntrySamples || curve == WaveTableCurve::File ||
        static_cast<uint32>(curve) >= WaveTableCurveCount ||
        (evaluated && evaluator.evaluate == nullptr) || !PlatformMath::IsFinite(scalar) ||
        scalar < WaveTableMinScalar || scalar > WaveTableMaxScalar) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const double count = static_cast<double>(out.Size());
    for (usize i = 0; i <= out.Size(); ++i) {
        const float x = i == out.Size() ? 1.0f : static_cast<float>(static_cast<double>(i) / count);
        const float value = CurveValue(curve, scalar, bipolar, evaluator, x);
        // 평가 함수의 NaN은 곡선 데이터 손상이다(Log x = 0의 −∞는 자르기로 하한이 된다).
        if (!(value == value)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (i == out.Size()) {
            finalValue = value;
        } else {
            out[i] = value;
        }
    }

    return Result<void>::Success();
}

uint32 WaveTableRatioToIndex(float ratio, uint32 count) noexcept {
    if (count == 0 || !(ratio > 0.0f)) {
        return 0;
    }

    // UE처럼 float 곱 뒤 버린다(0.7f × 10 = 7 — double 곱이면 6이 된다). 상한 비교는 정수로
    // 한다(count > 2^24면 float(count − 1)이 올림돼 count 이상이 될 수 있다).
    const float scaled = PlatformMath::Floor(ratio * static_cast<float>(count));
    const uint32 last = count - 1;
    if (!(scaled < WaveTableUint32Range)) {
        return last;
    }

    const uint32 index = static_cast<uint32>(scaled);
    return index < last ? index : last;
}

WaveTableSourceRange WaveTableFileSourceRange(uint32 sourceSamples, float top,
                                              float tail) noexcept {
    WaveTableSourceRange range;
    if (sourceSamples == 0) {
        return range;
    }

    uint32 remaining = sourceSamples;
    if (top > 0.0f) {
        // RatioToIndex는 sourceSamples − 1 이하라 구간은 한 표본 이상 남는다.
        range.offset = WaveTableRatioToIndex(top, sourceSamples);
        remaining -= range.offset;
    }

    if (tail > 0.0f) {
        const uint32 tailOffset = WaveTableRatioToIndex(tail, sourceSamples);
        remaining = remaining > tailOffset ? remaining - tailOffset : 0;
    }

    range.count = remaining;
    return range;
}

Result<void> BuildWaveTableFile(Span<const float> source, const WaveTableFileSettings& settings,
                                bool bipolar, Span<float> out, float& finalValue) noexcept {
    if (out.IsEmpty() || out.Size() > MaxWaveTableEntrySamples ||
        source.Size() > MaxWaveTableSourceSamples || !IsRatio(settings.phase) ||
        !IsRatio(settings.top) || !IsRatio(settings.tail) || !IsRatio(settings.fadeIn) ||
        !IsRatio(settings.fadeOut)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const WaveTableSourceRange range =
        WaveTableFileSourceRange(static_cast<uint32>(source.Size()), settings.top, settings.tail);
    if (range.count == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 1. 원본 구간을 표 길이로 한 번 읽는다.
    WaveTableView view;
    view.data = source.Data() + range.offset;
    view.count = range.count;
    view.bitDepth = WaveTableBitDepth::Float;
    WaveTableSampler sampler;
    sampler.settings.interpolation = WaveTableInterpolation::Cubic;
    sampler.settings.phase = settings.phase;
    (void)sampler.Process(view, {}, {}, out);

    // 2. offset을 뺀다.
    const uint32 length = static_cast<uint32>(out.Size());
    float offset = 0.0f;
    if (settings.removeOffset || !bipolar) {
        offset = static_cast<float>(Average(out));
        for (uint32 i = 0; i < length; ++i) {
            out[i] -= offset;
        }
    }

    // 3. 정규화한다.
    if (settings.normalize) {
        float maxAbs = 0.0f;
        for (uint32 i = 0; i < length; ++i) {
            maxAbs = PlatformMath::Max(maxAbs, PlatformMath::Abs(out[i]));
        }

        if (maxAbs > 0.0f) {
            const float scale = 1.0f / maxAbs;
            for (uint32 i = 0; i < length; ++i) {
                out[i] *= scale;
            }
        }
    }

    // 4. fade.
    if (settings.fadeIn > 0.0f) {
        const uint32 fadeLength = WaveTableRatioToIndex(settings.fadeIn, length);
        for (uint32 k = 0; k < fadeLength; ++k) {
            out[k] *= static_cast<float>(k) / static_cast<float>(fadeLength);
        }
    }

    if (settings.fadeOut > 0.0f) {
        const uint32 start = WaveTableRatioToIndex(1.0f - settings.fadeOut, length);
        const float fadeLength = static_cast<float>(length - start);
        for (uint32 j = start; j < length; ++j) {
            out[j] *= 1.0f - static_cast<float>(j - start) / fadeLength;
        }
    }

    // 5. 단극 마무리.
    if (!bipolar) {
        for (uint32 i = 0; i < length; ++i) {
            out[i] = PlatformMath::Abs(out[i]);
            if (!settings.removeOffset) {
                out[i] += offset;
            }
        }
    }

    finalValue = out[0];
    return Result<void>::Success();
}

Result<uint32> WaveTableEntrySamples(const WaveTableSampleCountInput& input) noexcept {
    uint64 samples = 0;
    if (input.mode == WaveTableSampleMode::FixedSampleRate) {
        if (input.sampleRate < WaveTableMinSampleRate ||
            input.sampleRate > WaveTableMaxSampleRate) {
            return Result<uint32>::Failure(ErrorCode::InvalidArgument);
        }

        if (input.file) {
            if (input.sourceSampleRate == 0) {
                return Result<uint32>::Failure(ErrorCode::InvalidArgument);
            }

            samples = static_cast<uint64>(input.fileRangeSamples) * input.sampleRate /
                      input.sourceSampleRate;
        } else {
            if (!PlatformMath::IsFinite(input.duration) || input.duration < 0.0f) {
                return Result<uint32>::Failure(ErrorCode::InvalidArgument);
            }

            // UE (int32)(SampleRate * Duration)처럼 float 곱 뒤 버린다.
            const float scaled =
                PlatformMath::Floor(static_cast<float>(input.sampleRate) * input.duration);
            samples = scaled > static_cast<float>(MaxWaveTableEntrySamples)
                          ? static_cast<uint64>(MaxWaveTableEntrySamples) + 1
                          : static_cast<uint64>(scaled);
        }
    } else if (input.mode == WaveTableSampleMode::FixedResolution) {
        if (input.resolution == WaveTableResolution::Maximum) {
            samples = input.maxFileRangeSamples > WaveTableMaxPowerOfTwoSamples
                          ? input.maxFileRangeSamples
                          : WaveTableMaxPowerOfTwoSamples;
        } else if (input.resolution >= WaveTableResolution::R8 &&
                   input.resolution <= WaveTableResolution::R4096) {
            samples = 1ull << static_cast<uint32>(input.resolution);
        } else {
            return Result<uint32>::Failure(ErrorCode::InvalidArgument);
        }
    } else {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    if (samples == 0 || samples > MaxWaveTableEntrySamples) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<uint32>::Success(static_cast<uint32>(samples));
}

} // namespace rocks::audio

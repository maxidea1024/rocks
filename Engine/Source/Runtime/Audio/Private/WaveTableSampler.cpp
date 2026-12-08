#include <Audio/WaveTableSampler.h>

#include <Core/Assert.h>
#include <Platform/PlatformMath.h>

namespace rocks::audio {

namespace {

using platform::PlatformMath;

// Catmull-Rom 접선의 차분 비율(중심 차분 ÷ 2)이다.
constexpr float CubicTangentScale = 0.5f;
// 끝 구간 보간용 두 표본 표의 길이다.
constexpr uint32 FinalInterpSamples = 2;

double Frac(double value) noexcept {
    return value - PlatformMath::Floor(value);
}

float ReadWrapped(const WaveTableView& table, uint32 index) noexcept {
    return table.Sample(index % table.count);
}

float ModeValue(const WaveTableView& table, WaveTableSingleSampleMode mode) noexcept {
    switch (mode) {
    case WaveTableSingleSampleMode::Unit:
        return 1.0f;
    case WaveTableSingleSampleMode::Hold:
        return table.finalValue;
    case WaveTableSingleSampleMode::Zero:
    case WaveTableSingleSampleMode::Loop:
    default:
        return 0.0f;
    }
}

} // namespace

float SampleWaveTable(const WaveTableView& table, double index,
                      WaveTableInterpolation interpolation) noexcept {
    if (table.IsEmpty() || !PlatformMath::IsFinite(index)) {
        return 0.0f;
    }

    // floor 나머지로 [0, N)에 감는다(음수 색인 포함).
    const double count = static_cast<double>(table.count);
    double wrapped = index - PlatformMath::Floor(index / count) * count;
    if (wrapped >= count || wrapped < 0.0) {
        wrapped = 0.0;
    }

    const uint32 i0 = static_cast<uint32>(wrapped);
    const float t = static_cast<float>(wrapped - static_cast<double>(i0));
    const float p0 = table.Sample(i0);
    switch (interpolation) {
    case WaveTableInterpolation::None:
        return p0;
    case WaveTableInterpolation::Cubic: {
        const float previous = ReadWrapped(table, i0 + table.count - 1);
        const float p1 = ReadWrapped(table, i0 + 1);
        const float after = ReadWrapped(table, i0 + 2);
        const float m0 = (p1 - previous) * CubicTangentScale;
        const float m1 = (after - p0) * CubicTangentScale;
        const float t2 = t * t;
        const float t3 = t2 * t;
        return (2.0f * t3 - 3.0f * t2 + 1.0f) * p0 + (t3 - 2.0f * t2 + t) * m0 +
               (-2.0f * t3 + 3.0f * t2) * p1 + (t3 - t2) * m1;
    }
    case WaveTableInterpolation::Linear:
    default: {
        const float p1 = ReadWrapped(table, i0 + 1);
        return p0 + (p1 - p0) * t;
    }
    }
}

int32 WaveTableSampler::Process(const WaveTableView& table, Span<const float> phaseMod,
                                Span<const float> sync, Span<float> out) noexcept {
    ROCKS_ASSERT(phaseMod.IsEmpty() || phaseMod.Size() == out.Size());
    ROCKS_ASSERT(sync.IsEmpty() || sync.Size() == out.Size());
    if (out.IsEmpty()) {
        return -1;
    }

    // one-shot이 아니면 끝 표지를 쓰지 않는다(loop로 바꾸면 다시 낸다 — UE는 bOneShot일 때만 본다).
    if (!settings.oneShot) {
        finished_ = false;
    }

    if (table.IsEmpty() || finished_) {
        for (usize i = 0; i < out.Size(); ++i) {
            out[i] = 0.0f;
        }

        return -1;
    }

    const double count = static_cast<double>(table.count);
    const double length = static_cast<double>(out.Size());
    const double step = static_cast<double>(settings.freq) * count / length;
    const double phaseOffset = Frac(settings.phase) * count;
    // 유한하지 않은 freq·phase·누적 색인은 무음이고, one-shot은 첫 표본에서 끝낸다(끝 통지가
    // 오도록).
    if (!PlatformMath::IsFinite(step) || !PlatformMath::IsFinite(phaseOffset) ||
        !PlatformMath::IsFinite(last_)) {
        for (usize i = 0; i < out.Size(); ++i) {
            out[i] = 0.0f;
        }

        last_ = 0.0;
        if (settings.oneShot) {
            finished_ = true;
            return 0;
        }

        return -1;
    }

    double base = last_;
    usize start = 0;
    for (usize i = 0; i < out.Size(); ++i) {
        if (!sync.IsEmpty() && sync[i] != 0.0f) {
            base = 0.0;
            start = i;
        }

        const double accumulated = base + step * static_cast<double>(i - start);
        if (settings.oneShot && PlatformMath::Abs(accumulated) >= count) {
            finished_ = true;
            for (usize j = i; j < out.Size(); ++j) {
                out[j] = 0.0f;
            }

            return static_cast<int32>(i);
        }

        const double offset =
            phaseMod.IsEmpty()
                ? phaseOffset
                : Frac(static_cast<double>(settings.phase) + static_cast<double>(phaseMod[i])) *
                      count;
        out[i] = SampleWaveTable(table, accumulated + offset, settings.interpolation) *
                     settings.amplitude +
                 settings.offset;
    }

    // 블록 끝 누적 색인 — sync가 있었으면 마지막 sync frame부터 센 값이다.
    last_ = base + step * (length - static_cast<double>(start));
    if (!settings.oneShot) {
        last_ -= PlatformMath::Floor(last_ / count) * count;
        if (!(last_ >= 0.0 && last_ < count)) {
            last_ = 0.0;
        }
    }

    return -1;
}

float WaveTableSampler::ProcessSingle(const WaveTableView& table,
                                      WaveTableSingleSampleMode mode) const noexcept {
    if (table.IsEmpty()) {
        return 0.0f;
    }

    const double count = static_cast<double>(table.count);
    const double phase = static_cast<double>(settings.phase);
    const double index = Frac(phase) * count;
    float value = 0.0f;
    if (mode != WaveTableSingleSampleMode::Loop && index > count - 1.0) {
        const float pair[FinalInterpSamples] = {table.Sample(table.count - 1),
                                                ModeValue(table, mode)};
        WaveTableView finalTable;
        finalTable.data = pair;
        finalTable.count = FinalInterpSamples;
        finalTable.bitDepth = WaveTableBitDepth::Float;
        value = SampleWaveTable(finalTable, Frac(index), settings.interpolation);
    } else if (mode != WaveTableSingleSampleMode::Loop && phase > 0.0 && Frac(phase) == 0.0) {
        value = ModeValue(table, mode);
    } else {
        value = SampleWaveTable(table, index, settings.interpolation);
    }

    return value * settings.amplitude + settings.offset;
}

void WaveTableSampler::Reset() noexcept {
    last_ = 0.0;
    finished_ = false;
}

} // namespace rocks::audio

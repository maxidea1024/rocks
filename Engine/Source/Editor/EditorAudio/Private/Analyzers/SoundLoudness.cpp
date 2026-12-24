#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundLoudness.h"

#include <Audio/AudioFormat.h>
#include <Audio/Decibels.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

namespace rocks::editor {

namespace {

using platform::PlatformMath;

constexpr uint32 StepsPerSecond = 10;
constexpr uint32 MomentarySteps = 4;
constexpr double LoudnessOffset = -0.691;
// 옆 채널은 +1.5 dB다.
constexpr double SurroundWeight = 1.41;
constexpr double FilterFloor = 1.0e-30;
constexpr double IntegratedGate = 10.0;
constexpr double RangeGate = 20.0;
constexpr double RangeLowShare = 0.10;
constexpr double RangeHighShare = 0.95;

constexpr double BinsPerUnit = 10.0;
constexpr double MaxLoudness = 30.0;
constexpr usize BinCount = static_cast<usize>((MaxLoudness - MinLoudness) * BinsPerUnit);

double LoudnessOf(double energy) noexcept {
    return energy > 0.0 ? LoudnessOffset + 10.0 * PlatformMath::Log(energy) /
                                               static_cast<double>(audio::NaturalLogOfTen)
                        : static_cast<double>(MinLoudness);
}

Optional<float> ShownLoudness(double energy) noexcept {
    return Optional<float>(math::Max(static_cast<float>(LoudnessOf(energy)), MinLoudness));
}

usize BinOf(double loudness) noexcept {
    const double at = (loudness - static_cast<double>(MinLoudness)) * BinsPerUnit;
    return at <= 0.0 ? 0 : math::Min(static_cast<usize>(at), BinCount - 1);
}

double WeightOf(audio::AudioChannel channel) noexcept {
    switch (channel) {
    case audio::AudioChannel::LowFrequency:
        return 0.0;
    case audio::AudioChannel::SideLeft:
    case audio::AudioChannel::SideRight:
        return SurroundWeight;
    // 7.1의 뒤는 옆 범위(60도에서 120도) 밖이다.
    case audio::AudioChannel::BackLeft:
    case audio::AudioChannel::BackRight:
    case audio::AudioChannel::FrontLeft:
    case audio::AudioChannel::FrontRight:
    case audio::AudioChannel::FrontCenter:
    case audio::AudioChannel::None:
        break;
    }

    return 1.0;
}

} // namespace

SoundLoudness::SoundLoudness(Allocator& allocator) noexcept
    : channels_(allocator), momentaryBins_(allocator), shortTermBins_(allocator) {
}

Result<void> SoundLoudness::Reset(uint32 channels, uint32 sampleRate) noexcept {
    Clear();
    audio::ChannelLayout layout = audio::ChannelLayout::Mono;
    if (!audio::ClipLayoutForChannels(channels, layout) || sampleRate < StepsPerSecond) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (Array<Bin>* bins : {&momentaryBins_, &shortTermBins_}) {
        if (auto sized = bins->TryResize(BinCount); !sized) {
            return sized;
        }
    }

    if (auto sized = channels_.TryResize(channels); !sized) {
        return sized;
    }

    for (uint32 index = 0; index < channels; ++index) {
        channels_[index].weight = WeightOf(audio::ChannelAt(layout, index));
    }

    // BS.1770 표의 48 kHz 계수를 낳는 아날로그 원형이다. 다른 표본율도 같은 응답이 된다.
    const double rate = static_cast<double>(sampleRate);
    {
        constexpr double Hertz = 1681.974450955533;
        constexpr double GainDb = 3.999843853973347;
        constexpr double Quality = 0.7071752369554196;
        constexpr double BandExponent = 0.4996667741545416;
        const double k = math::Tan(math::Pi<double> * Hertz / rate);
        const double high = PlatformMath::Pow(10.0, GainDb / 20.0);
        const double band = PlatformMath::Pow(high, BandExponent);
        const double scale = 1.0 / (1.0 + k / Quality + k * k);
        shelf_ = {.b0 = (high + band * k / Quality + k * k) * scale,
                  .b1 = 2.0 * (k * k - high) * scale,
                  .b2 = (high - band * k / Quality + k * k) * scale,
                  .a1 = 2.0 * (k * k - 1.0) * scale,
                  .a2 = (1.0 - k / Quality + k * k) * scale};
    }
    {
        constexpr double Hertz = 38.13547087602444;
        constexpr double Quality = 0.5003270373238773;
        const double k = math::Tan(math::Pi<double> * Hertz / rate);
        const double scale = 1.0 / (1.0 + k / Quality + k * k);
        highpass_ = {.b0 = 1.0,
                     .b1 = -2.0,
                     .b2 = 1.0,
                     .a1 = 2.0 * (k * k - 1.0) * scale,
                     .a2 = (1.0 - k / Quality + k * k) * scale};
    }

    sampleRate_ = sampleRate;
    stepFrames_ = sampleRate / StepsPerSecond;
    return Result<void>::Success();
}

void SoundLoudness::Clear() noexcept {
    channels_.Clear();
    momentaryBins_.Clear();
    shortTermBins_.Clear();
    sampleRate_ = 0;
    stepFrames_ = 0;
    measuring_ = false;
    Restart();
}

void SoundLoudness::Begin() noexcept {
    Restart();
    measuring_ = !channels_.IsEmpty();
}

void SoundLoudness::Restart() noexcept {
    ++revision_;
    values_ = {};
    filled_ = 0;
    sum_ = 0.0;
    stepCount_ = 0;
    for (Array<Bin>* bins : {&momentaryBins_, &shortTermBins_}) {
        for (Bin& bin : *bins) {
            bin = {};
        }
    }

    for (Channel& channel : channels_) {
        channel.truePeak.ClearPeak();
    }
}

void SoundLoudness::Finish() noexcept {
    measuring_ = false;
}

double SoundLoudness::Filter(const Coefficients& coefficients, FilterState& state,
                             double input) noexcept {
    const double output = coefficients.b0 * input + state.z1;
    state.z1 = coefficients.b1 * input - coefficients.a1 * output + state.z2;
    state.z2 = coefficients.b2 * input - coefficients.a2 * output;
    return output;
}

void SoundLoudness::Process(const float* const* samples, uint32 frames) noexcept {
    if (channels_.IsEmpty()) {
        return;
    }

    for (uint32 begin = 0; begin < frames;) {
        const uint32 count = math::Min(frames - begin, stepFrames_ - filled_);
        for (usize index = 0; index < channels_.Size(); ++index) {
            Channel& channel = channels_[index];
            const float* input = samples[index] + begin;
            if (measuring_) {
                channel.truePeak.Process(input, count);
            }

            if (channel.weight == 0.0) {
                continue;
            }

            double sum = 0.0;
            for (uint32 frame = 0; frame < count; ++frame) {
                const double value =
                    Filter(highpass_, channel.highpass,
                           Filter(shelf_, channel.shelf, static_cast<double>(input[frame])));
                sum += value * value;
            }

            sum_ += sum * channel.weight;
        }

        begin += count;
        filled_ += count;
        if (filled_ == stepFrames_) {
            EndStep();
        }
    }
}

double SoundLoudness::RecentEnergy(uint32 steps) const noexcept {
    double sum = 0.0;
    for (uint32 back = 1; back <= steps; ++back) {
        sum += steps_[(stepCount_ - back) % ShortTermSteps];
    }

    return sum / static_cast<double>(steps);
}

void SoundLoudness::EndStep() noexcept {
    steps_[stepCount_ % ShortTermSteps] = sum_ / static_cast<double>(stepFrames_);
    ++stepCount_;
    ++revision_;
    filled_ = 0;
    sum_ = 0.0;
    // 무음에서 필터 값이 비정규 수로 내려가면 계산이 느려진다.
    for (Channel& channel : channels_) {
        for (FilterState* state : {&channel.shelf, &channel.highpass}) {
            if (math::Abs(state->z1) + math::Abs(state->z2) < FilterFloor) {
                *state = {};
            }
        }
    }

    const auto add = [this](Array<Bin>& bins, double energy) noexcept {
        const double loudness = LoudnessOf(energy);
        if (measuring_ && loudness > static_cast<double>(MinLoudness)) {
            Bin& bin = bins[BinOf(loudness)];
            ++bin.blocks;
            bin.energy += energy;
        }
    };
    if (stepCount_ >= MomentarySteps) {
        const double energy = RecentEnergy(MomentarySteps);
        values_.momentary = ShownLoudness(energy);
        add(momentaryBins_, energy);
    }

    if (stepCount_ >= ShortTermSteps) {
        const double energy = RecentEnergy(ShortTermSteps);
        values_.shortTerm = ShownLoudness(energy);
        add(shortTermBins_, energy);
    }

    if (!measuring_) {
        return;
    }

    values_.measuredSeconds = static_cast<float>(static_cast<double>(stepCount_) / StepsPerSecond);
    UpdateIntegrated();
    UpdateRange();
    float peak = 0.0f;
    for (const Channel& channel : channels_) {
        peak = math::Max(peak, channel.truePeak.Peak());
    }

    values_.truePeak =
        peak > 0.0f
            ? Optional<float>(audio::LinearToDecibels(peak, audio::DecibelsToLinear(MinLoudness)))
            : Optional<float>();
}

void SoundLoudness::UpdateIntegrated() noexcept {
    // 묶음 [first, 끝)의 평균 에너지다. 블록이 없으면 0이다.
    const auto average = [this](usize first) noexcept {
        double energy = 0.0;
        uint64 blocks = 0;
        for (usize index = first; index < BinCount; ++index) {
            energy += momentaryBins_[index].energy;
            blocks += momentaryBins_[index].blocks;
        }

        return blocks != 0 ? energy / static_cast<double>(blocks) : 0.0;
    };
    const double all = average(0);
    values_.integrated = all > 0.0 ? ShownLoudness(average(BinOf(LoudnessOf(all) - IntegratedGate)))
                                   : Optional<float>();
}

void SoundLoudness::UpdateRange() noexcept {
    double energy = 0.0;
    uint64 blocks = 0;
    for (const Bin& bin : shortTermBins_) {
        energy += bin.energy;
        blocks += bin.blocks;
    }

    values_.range.Reset();
    if (blocks == 0) {
        return;
    }

    const usize first = BinOf(LoudnessOf(energy / static_cast<double>(blocks)) - RangeGate);
    uint64 kept = 0;
    for (usize index = first; index < BinCount; ++index) {
        kept += shortTermBins_[index].blocks;
    }

    // 작은 쪽에서 share만큼 온 블록이 든 묶음이다.
    const auto percentile = [this, first, kept](double share) noexcept {
        const uint64 rank = static_cast<uint64>(static_cast<double>(kept - 1) * share + 0.5);
        uint64 seen = 0;
        for (usize index = first; index < BinCount; ++index) {
            seen += shortTermBins_[index].blocks;
            if (seen > rank) {
                return static_cast<double>(index);
            }
        }

        return static_cast<double>(BinCount - 1);
    };
    values_.range = Optional<float>(
        static_cast<float>((percentile(RangeHighShare) - percentile(RangeLowShare)) / BinsPerUnit));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

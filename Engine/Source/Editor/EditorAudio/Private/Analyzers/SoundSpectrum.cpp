#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundSpectrum.h"

#include <Audio/EnvelopeDetector.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>

namespace rocks::editor {

namespace {

constexpr uint32 FftSize = 4096;
constexpr float HannMean = 0.5f;

} // namespace

SoundSpectrum::SoundSpectrum(Allocator& allocator) noexcept
    : allocator_(allocator), history_(allocator), window_(allocator), input_(allocator),
      real_(allocator), imaginary_(allocator), power_(allocator), latest_(allocator),
      bands_(allocator) {
}

Result<void> SoundSpectrum::Reset(uint32 channels, uint32 sampleRate) noexcept {
    Clear();
    if (!fft_) {
        auto made = audio::RealFft::TryCreate(FftSize, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        fft_.Emplace(Move(made.Value()));
    }

    const uint32 bins = fft_->BinCount();
    for (Array<float>* buffer : {&window_, &input_}) {
        if (auto sized = buffer->TryResize(FftSize); !sized) {
            return sized;
        }
    }

    for (Array<float>* buffer : {&real_, &imaginary_, &power_}) {
        if (auto sized = buffer->TryResize(bins); !sized) {
            return sized;
        }
    }

    if (auto sized = history_.TryResize(static_cast<usize>(FftSize) * channels); !sized) {
        return sized;
    }

    for (Array<float>* buffer : {&latest_, &bands_}) {
        if (auto sized = buffer->TryResize(SpectrumBandCount); !sized) {
            return sized;
        }
    }

    for (uint32 index = 0; index < FftSize; ++index) {
        window_[index] = HannMean - HannMean * math::Cos(math::TwoPi<float> *
                                                         static_cast<float>(index) / FftSize);
    }

    channels_ = channels;
    sampleRate_ = sampleRate;
    topHz_ = math::Min(SpectrumMaxHz, static_cast<float>(sampleRate) * 0.5f);
    return Result<void>::Success();
}

void SoundSpectrum::Restart() noexcept {
    oldest_ = 0;
    pending_ = 0;
    for (Array<float>* values : {&history_, &latest_, &bands_}) {
        for (float& value : *values) {
            value = 0.0f;
        }
    }
}

void SoundSpectrum::Clear() noexcept {
    channels_ = 0;
    oldest_ = 0;
    pending_ = 0;
    analyses_ = 0;
    history_.Clear();
    latest_.Clear();
    bands_.Clear();
}

void SoundSpectrum::Process(const float* const* samples, uint32 frames) noexcept {
    if (channels_ == 0) {
        return;
    }

    const uint32 skipped = frames > FftSize ? frames - FftSize : 0;
    for (uint32 channel = 0; channel < channels_; ++channel) {
        float* ring = history_.Data() + static_cast<usize>(channel) * FftSize;
        for (uint32 frame = skipped; frame < frames; ++frame) {
            ring[(oldest_ + frame - skipped) % FftSize] = samples[channel][frame];
        }
    }

    oldest_ = (oldest_ + (frames - skipped)) % FftSize;
    pending_ += frames;
    if (pending_ >= SpectrumHopFrames) {
        Analyze(pending_);
        pending_ = 0;
    }
}

uint32 SoundSpectrum::FramesToAnalysis() const noexcept {
    return SpectrumHopFrames - pending_;
}

float SoundSpectrum::EdgeHz(float band) const noexcept {
    return SpectrumMinHz *
           platform::PlatformMath::Pow(topHz_ / SpectrumMinHz,
                                       band / static_cast<float>(SpectrumBandCount));
}

float SoundSpectrum::BandHz(uint32 band) const noexcept {
    return EdgeHz(static_cast<float>(band) + 0.5f);
}

void SoundSpectrum::Analyze(uint32 elapsed) noexcept {
    for (float& power : power_) {
        power = 0.0f;
    }

    // 진폭 A의 사인파는 봉우리 bin에서 A·N/2·(창의 평균)이다.
    const float scale = 1.0f / (static_cast<float>(FftSize) * 0.5f * HannMean);
    for (uint32 channel = 0; channel < channels_; ++channel) {
        const float* ring = history_.Data() + static_cast<usize>(channel) * FftSize;
        for (uint32 index = 0; index < FftSize; ++index) {
            input_[index] = ring[(oldest_ + index) % FftSize] * window_[index] * scale;
        }

        fft_->Forward(input_.Data(), real_.Data(), imaginary_.Data());
        for (usize bin = 0; bin < power_.Size(); ++bin) {
            power_[bin] =
                math::Max(power_[bin], math::Square(real_[bin]) + math::Square(imaginary_[bin]));
        }
    }

    const float decay = audio::EnvelopeTimeCoefficient(
        SpectrumReleaseMs / static_cast<float>(elapsed), sampleRate_, true);
    for (uint32 band = 0; band < SpectrumBandCount; ++band) {
        const float edge = static_cast<float>(band);
        const float amplitude = math::Sqrt(BandPower(EdgeHz(edge), EdgeHz(edge + 1.0f)));
        latest_[band] = amplitude;
        bands_[band] = math::Max(amplitude, bands_[band] * decay);
    }

    ++analyses_;
}

float SoundSpectrum::BandPower(float lowHz, float highHz) const noexcept {
    const float binsPerHz = static_cast<float>(FftSize) / static_cast<float>(sampleRate_);
    const float last = static_cast<float>(power_.Size() - 1);
    const float low = math::Min(lowHz * binsPerHz, last);
    const float high = math::Min(highHz * binsPerHz, last);
    // 낮은 띠는 bin보다 좁다. 두 끝을 이웃 bin 사이에서 이어 계단이 보이지 않게 한다.
    const auto between = [this, last](float position) noexcept {
        const float floor = math::Floor(position);
        const usize bin = static_cast<usize>(floor);
        const usize next = floor < last ? bin + 1 : bin;
        return math::Lerp(power_[bin], power_[next], position - floor);
    };
    float power = math::Max(between(low), between(high));
    for (usize bin = static_cast<usize>(math::Ceil(low)); static_cast<float>(bin) <= high; ++bin) {
        power = math::Max(power, power_[bin]);
    }

    return power;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

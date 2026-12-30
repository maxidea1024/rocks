#include <AudioAssets/ImpulseResponse.h>

#include <Audio/AudioFormat.h>
#include <Audio/Decibels.h>
#include <AudioAssets/ImpulseResponse.generated.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Memory.h>

// 임펄스 응답 에셋의 표본 올리기와 스냅숏이다(Docs/Design/AudioSystem 3.56.4절).
namespace rocks {

namespace {

// samples bulk 표본 하나의 byte 수(float32 LE)다.
constexpr usize ImpulseSampleBytes = 4;
constexpr uint32 ImpulseByteShift1 = 8;
constexpr uint32 ImpulseByteShift2 = 16;
constexpr uint32 ImpulseByteShift3 = 24;
// true stereo가 될 수 있는 채널 수다(2 = mono→true stereo).
constexpr uint32 ImpulseTrueStereoPair = 2;
constexpr uint32 ImpulseTrueStereoQuad = 4;
constexpr uint32 ImpulseTrueStereoSurround = 8;

bool IsImpulseTrueStereoChannels(uint32 channels) noexcept {
    return channels == ImpulseTrueStereoPair || channels == ImpulseTrueStereoQuad ||
           channels == ImpulseTrueStereoSurround;
}

} // namespace

Result<SharedPtr<const ImpulseResponseSamples>>
ImpulseResponseSamples::TryCreate(Allocator& allocator, uint32 channels, uint32 sampleRate,
                                  uint32 frames, Span<const float> planar) noexcept {
    using Made = Result<SharedPtr<const ImpulseResponseSamples>>;
    if (!audio::IsSupportedClipChannelCount(channels)) {
        return Made::Failure(ErrorCode::Unsupported);
    }

    if (sampleRate == 0 || planar.Size() != static_cast<usize>(channels) * frames) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    for (const float sample : planar) {
        if (!math::IsFinite(sample)) {
            return Made::Failure(ErrorCode::InvalidArgument);
        }
    }

    auto made = SharedPtr<ImpulseResponseSamples>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    ImpulseResponseSamples& samples = *made.Value().Get();
    if (!samples.samples_.TryResize(planar.Size())) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    if (!planar.IsEmpty()) {
        platform::MemoryCopy(samples.samples_.Data(), planar.Data(), planar.Size() * sizeof(float));
    }

    samples.channels_ = channels;
    samples.sampleRate_ = sampleRate;
    samples.frames_ = frames;
    return Made::Success(SharedPtr<const ImpulseResponseSamples>(Move(made.Value())));
}

Result<SharedPtr<const ImpulseResponseSamples>>
ImpulseResponseSamples::TryDecode(Allocator& allocator, uint32 channels, uint32 sampleRate,
                                  uint32 frames, Span<const uint8> bytes) noexcept {
    using Made = Result<SharedPtr<const ImpulseResponseSamples>>;
    if (!audio::IsSupportedClipChannelCount(channels)) {
        return Made::Failure(ErrorCode::Unsupported);
    }

    const usize count = static_cast<usize>(channels) * frames;
    if (sampleRate == 0 || bytes.Size() != count * ImpulseSampleBytes) {
        return Made::Failure(ErrorCode::CorruptData);
    }

    auto made = SharedPtr<ImpulseResponseSamples>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    ImpulseResponseSamples& samples = *made.Value().Get();
    if (!samples.samples_.TryResize(count)) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < count; ++index) {
        const uint8* at = bytes.Data() + index * ImpulseSampleBytes;
        const uint32 raw = static_cast<uint32>(at[0]) |
                           (static_cast<uint32>(at[1]) << ImpulseByteShift1) |
                           (static_cast<uint32>(at[2]) << ImpulseByteShift2) |
                           (static_cast<uint32>(at[3]) << ImpulseByteShift3);
        float value = 0.0f;
        platform::MemoryCopy(&value, &raw, sizeof(value));
        if (!math::IsFinite(value)) {
            return Made::Failure(ErrorCode::CorruptData);
        }

        samples.samples_[index] = value;
    }

    samples.channels_ = channels;
    samples.sampleRate_ = sampleRate;
    samples.frames_ = frames;
    return Made::Success(SharedPtr<const ImpulseResponseSamples>(Move(made.Value())));
}

Result<void> ImpulseResponseSamples::AppendBytes(Span<const float> channel,
                                                 Array<uint8>& bytes) noexcept {
    const usize before = bytes.Size();
    if (auto grown = bytes.TryResize(before + channel.Size() * ImpulseSampleBytes); !grown) {
        return grown;
    }

    uint8* at = bytes.Data() + before;
    for (const float value : channel) {
        uint32 raw = 0;
        platform::MemoryCopy(&raw, &value, sizeof(raw));
        at[0] = static_cast<uint8>(raw);
        at[1] = static_cast<uint8>(raw >> ImpulseByteShift1);
        at[2] = static_cast<uint8>(raw >> ImpulseByteShift2);
        at[3] = static_cast<uint8>(raw >> ImpulseByteShift3);
        at += ImpulseSampleBytes;
    }

    return Result<void>::Success();
}

float ImpulseResponseData::NormalizationGain() const noexcept {
    return audio::DecibelsToLinear(normalizationVolumeDb);
}

audio::ImpulseSource
ImpulseResponseData::Source(const float* (&channels)[audio::MaxClipChannels]) const noexcept {
    audio::ImpulseSource source;
    if (!samples) {
        return source;
    }

    const ImpulseResponseSamples& loaded = *samples;
    for (uint32 channel = 0; channel < loaded.ChannelCount(); ++channel) {
        channels[channel] = loaded.Channel(channel);
    }

    source.channels = channels;
    source.channelCount = loaded.ChannelCount();
    source.frameCount = loaded.FrameCount();
    source.sampleRate = loaded.SampleRate();
    source.trueStereo = trueStereo;
    return source;
}

Result<void> ValidateImpulseResponseData(const ImpulseResponseData& data) noexcept {
    if (!data.samples) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const uint32 channels = data.samples->ChannelCount();
    if (!audio::IsSupportedClipChannelCount(channels) ||
        (data.trueStereo && !IsImpulseTrueStereoChannels(channels)) ||
        !math::IsFinite(data.normalizationVolumeDb) ||
        data.normalizationVolumeDb < MinImpulseNormalizationDb ||
        data.normalizationVolumeDb > MaxImpulseNormalizationDb) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

void ImpulseResponse::SetSamples(SharedPtr<const ImpulseResponseSamples> loaded) noexcept {
    loaded_ = Move(loaded);
    loadedBulk_ = BulkDataRef{};
    channelCount = loaded_ ? loaded_->ChannelCount() : 0;
    sampleRate = loaded_ ? loaded_->SampleRate() : 0;
    frameCount = loaded_ ? loaded_->FrameCount() : 0;
}

Result<void> ImpulseResponse::LoadSamples(Allocator& allocator, SoundBulkReader reader,
                                          void* context) noexcept {
    if (samples.IsEmpty() || reader == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (loaded_ && loadedBulk_.SameContent(samples) && loaded_->ChannelCount() == channelCount &&
        loaded_->SampleRate() == sampleRate && loaded_->FrameCount() == frameCount) {
        return Result<void>::Success();
    }

    auto read = reader(context, samples);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    auto made = ImpulseResponseSamples::TryDecode(allocator, channelCount, sampleRate, frameCount,
                                                  read.Value());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    loaded_ = Move(made.Value());
    loadedBulk_ = samples;
    return Result<void>::Success();
}

Result<ImpulseResponseRef> ImpulseResponse::MakeRef() const noexcept {
    using Made = Result<ImpulseResponseRef>;
    if (!loaded_) {
        return Made::Failure(ErrorCode::NotReady);
    }

    // 표본·설정이 같으면 같은 스냅숏(같은 주소 — 엔진이 효과를 다시 만들지 않는다)이다.
    if (ref_ && ref_->samples.Get() == loaded_.Get() &&
        ref_->normalizationVolumeDb == normalizationVolumeDb && ref_->trueStereo == trueStereo) {
        return Made::Success(ref_);
    }

    ImpulseResponseData candidate;
    candidate.samples = loaded_;
    candidate.normalizationVolumeDb = normalizationVolumeDb;
    candidate.trueStereo = trueStereo;
    if (auto valid = ValidateImpulseResponseData(candidate); !valid) {
        return Made::Failure(valid.Error());
    }

    auto made = SharedPtr<ImpulseResponseData>::TryMake(*allocator_);
    if (!made) {
        return Made::Failure(made.Error());
    }

    *made.Value().Get() = Move(candidate);
    ref_ = ImpulseResponseRef(Move(made.Value()));
    return Made::Success(ref_);
}

} // namespace rocks

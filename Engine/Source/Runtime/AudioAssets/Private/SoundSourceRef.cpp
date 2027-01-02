#include "AudioAssetsValidation.h"

#include <Audio/AudioFormat.h>
#include <Audio/AudioMixerTypes.h>
#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <Core/Math/MathUtility.h>
#include <AudioAssets/SoundSourceRef.h>

namespace rocks {

namespace {

using audio_assets_detail::IsFiniteWithin;

bool NonNegative(float value) noexcept {
    return audio_assets_detail::IsNonNegativeFinite(value);
}

} // namespace

Result<void> ValidateSoundAttenuation(const SoundAttenuation& value) noexcept {
    const auto fail = []() noexcept { return Result<void>::Failure(ErrorCode::InvalidArgument); };
    const audio::DistanceAttenuationSettings& distance = value.distance;
    if (!NonNegative(distance.falloffDistance) || !NonNegative(distance.distanceScale) ||
        !math::IsFinite(distance.naturalSoundAttenuationDb) ||
        distance.naturalSoundAttenuationDb > 0.0f ||
        static_cast<uint8>(distance.model) >
            static_cast<uint8>(audio::DistanceAttenuationModel::Custom) ||
        static_cast<uint8>(distance.naturalSoundFalloffMode) >
            static_cast<uint8>(audio::NaturalSoundFalloffMode::Continues)) {
        return fail();
    }

    if (static_cast<uint8>(value.spatialization) >
        static_cast<uint8>(SoundSpatializationMethod::Plugin)) {
        return fail();
    }

    // 모양(3.42.2절): 크기 성분·거리 ≥ 0, Cone의 Y·Z는 각도.
    if (static_cast<uint8>(value.shape) > static_cast<uint8>(SoundAttenuationShape::Cone) ||
        !NonNegative(value.shapeExtents.x) || !NonNegative(value.shapeExtents.y) ||
        !NonNegative(value.shapeExtents.z) || !NonNegative(value.coneOffset) ||
        !NonNegative(value.coneSphereRadius) || !NonNegative(value.coneSphereFalloffDistance)) {
        return fail();
    }

    if (value.shape == SoundAttenuationShape::Cone &&
        (value.shapeExtents.y > MaxAttenuationAngleDegrees ||
         value.shapeExtents.z > MaxAttenuationAngleDegrees)) {
        return fail();
    }

    // 공기 흡수(3.42.3절): 구간 Min ≤ Max, 주파수 [0, 20000].
    if (static_cast<uint8>(value.absorptionMethod) >
            static_cast<uint8>(SoundAbsorptionMethod::CustomCurve) ||
        !NonNegative(value.absorptionDistanceMin) || !NonNegative(value.absorptionDistanceMax) ||
        value.absorptionDistanceMin > value.absorptionDistanceMax ||
        !IsFiniteWithin(value.lowPassFrequencyAtMin, 0.0f, MaxAttenuationFilterFrequency) ||
        !IsFiniteWithin(value.lowPassFrequencyAtMax, 0.0f, MaxAttenuationFilterFrequency) ||
        !IsFiniteWithin(value.highPassFrequencyAtMin, 0.0f, MaxAttenuationFilterFrequency) ||
        !IsFiniteWithin(value.highPassFrequencyAtMax, 0.0f, MaxAttenuationFilterFrequency)) {
        return fail();
    }

    // 우선순위(3.42.4절)·focus(3.42.5절): 배수 ≥ 0, 방위각 [0, 180], 속도 ≥ 0.
    if (static_cast<uint8>(value.priorityAttenuationMethod) >
            static_cast<uint8>(SoundPriorityAttenuationMethod::Manual) ||
        !NonNegative(value.priorityAttenuationMin) || !NonNegative(value.priorityAttenuationMax) ||
        !NonNegative(value.priorityAttenuationDistanceMin) ||
        !NonNegative(value.priorityAttenuationDistanceMax) ||
        !NonNegative(value.manualPriorityAttenuation) ||
        !IsFiniteWithin(value.focusAzimuth, 0.0f, MaxAttenuationAngleDegrees) ||
        !IsFiniteWithin(value.nonFocusAzimuth, 0.0f, MaxAttenuationAngleDegrees) ||
        !NonNegative(value.focusDistanceScale) || !NonNegative(value.nonFocusDistanceScale) ||
        !NonNegative(value.focusPriorityScale) || !NonNegative(value.nonFocusPriorityScale) ||
        !NonNegative(value.focusVolumeAttenuation) ||
        !NonNegative(value.nonFocusVolumeAttenuation) ||
        !NonNegative(value.focusAttackInterpSpeed) || !NonNegative(value.focusReleaseInterpSpeed)) {
        return fail();
    }

    // 스테레오·비공간화(3.42.6절)·차폐(3.42.7절).
    if (!NonNegative(value.stereoSpread) || !NonNegative(value.nonSpatializedRadiusStart) ||
        !NonNegative(value.nonSpatializedRadiusEnd) ||
        static_cast<uint8>(value.nonSpatializedMode) >
            static_cast<uint8>(SoundNonSpatializedMode::Surround2D) ||
        !IsFiniteWithin(value.occlusionLowPassFrequency, 0.0f, MaxAttenuationFilterFrequency) ||
        !IsFiniteWithin(value.occlusionVolumeAttenuation, 0.0f, 1.0f) ||
        !NonNegative(value.occlusionInterpolationSeconds)) {
        return fail();
    }

    // 쓰이는 곡선은 있어야 한다(3.42.1절).
    const bool absorptionCurves =
        value.attenuateWithLowPass && value.absorptionMethod == SoundAbsorptionMethod::CustomCurve;
    if ((distance.model == audio::DistanceAttenuationModel::Custom && !value.customDistanceCurve) ||
        (absorptionCurves &&
         (!value.customLowPassAbsorptionCurve || !value.customHighPassAbsorptionCurve)) ||
        (value.enablePriorityAttenuation &&
         value.priorityAttenuationMethod == SoundPriorityAttenuationMethod::CustomCurve &&
         !value.customPriorityAttenuationCurve)) {
        return fail();
    }

    // 리버브 send(3.48.2절 — UE는 wet 범위 검사 없이 결과만 자른다, 07장).
    if (static_cast<uint8>(value.reverbSendMethod) > static_cast<uint8>(ReverbSendMethod::Manual) ||
        !IsFiniteWithin(value.reverbWetLevelMin, 0.0f, 1.0f) ||
        !IsFiniteWithin(value.reverbWetLevelMax, 0.0f, 1.0f) ||
        !NonNegative(value.reverbDistanceMin) || !NonNegative(value.reverbDistanceMax) ||
        !IsFiniteWithin(value.manualReverbSendLevel, 0.0f, 1.0f) ||
        (value.enableReverbSend && value.reverbSendMethod == ReverbSendMethod::CustomCurve &&
         !value.customReverbSendCurve)) {
        return fail();
    }

    if (value.busSendCount > MaxMixBusSends) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (uint32 index = 0; index < value.busSendCount; ++index) {
        if (value.busSends[index].stage != MixBusSendStage::PostAttenuation) {
            return fail();
        }

        if (auto valid = ValidateMixBusSendValue(value.busSends[index]); !valid) {
            return valid;
        }
    }

    return Result<void>::Success();
}

float EvaluateReverbSendLevel(const SoundAttenuation* attenuation, float default2DAmount,
                              float distance) noexcept {
    if (attenuation == nullptr) {
        return math::Clamp(default2DAmount, 0.0f, 1.0f);
    }

    if (!attenuation->enableReverbSend) {
        return 0.0f;
    }

    if (attenuation->reverbSendMethod == ReverbSendMethod::Manual) {
        return math::Clamp(attenuation->manualReverbSendLevel, 0.0f, 1.0f);
    }

    const float range = math::Max(attenuation->reverbDistanceMax - attenuation->reverbDistanceMin,
                                  MinReverbSendDistanceRange);
    const float alpha =
        math::Clamp((distance - attenuation->reverbDistanceMin) / range, 0.0f, 1.0f);
    if (attenuation->reverbSendMethod == ReverbSendMethod::Linear) {
        return math::Clamp(attenuation->reverbWetLevelMin +
                               (attenuation->reverbWetLevelMax - attenuation->reverbWetLevelMin) *
                                   alpha,
                           0.0f, 1.0f);
    }

    const TangentCurve* curve = attenuation->customReverbSendCurve.Get();
    return curve != nullptr ? math::Clamp(curve->Evaluate(alpha), 0.0f, 1.0f) : 0.0f;
}

Result<SoundSourceRef> SoundSourceRef::TryCreate(Allocator& allocator,
                                                 const SoundPlayable& playable) noexcept {
    using Created = Result<SoundSourceRef>;
    // pcm·stream 중 정확히 하나다. 유한성은 pcm만 본다(스트림은 생산자가 쓰기 전에 본다
    // — 3.40.1절).
    const SoundPcm* pcm = playable.pcm.Get();
    const bool hasPcm = pcm != nullptr;
    const bool hasStream = playable.stream.Get() != nullptr;
    // pcm·stream·신호 버스 원본 중 정확히 하나다(3.54.2절).
    const bool hasGenerator = playable.generator.Get() != nullptr;
    const uint32 sources = (hasPcm ? 1u : 0u) + (hasStream ? 1u : 0u) +
                           (playable.signalSource ? 1u : 0u) + (hasGenerator ? 1u : 0u);
    // 생성기 원본(3.57.11절)은 non-loop, loop 구간 없음, 채널·rate가 clip 규칙 안이다. SoundGraph의
    // loop 그래프(oneShot 거짓 — 3.57.8절)만 looping이고, 그 가상화 모드는 SeekRestart가
    // 아니다(그래프에 되감을 위치가 없다).
    const bool graphLoop = hasGenerator && playable.looping &&
                           playable.generator.Get()->AsSoundGraph() != nullptr &&
                           playable.virtualizationMode != SoundVirtualizationMode::SeekRestart;
    if (hasGenerator &&
        ((playable.looping && !graphLoop) || playable.loopBegin != 0 || playable.loopEnd != 0 ||
         !audio::IsSupportedClipChannelCount(playable.generator->Channels()) ||
         playable.generator->SampleRate() < audio::MinClipSampleRate ||
         playable.generator->SampleRate() > audio::MaxClipSampleRate)) {
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    if (playable.signalSource &&
        (!playable.signalBus.IsValid() || !IsSignalBusChannelCount(playable.signalBus.channels) ||
         (playable.signalChannels != 1 && playable.signalChannels != 2) ||
         !IsFiniteWithin(playable.signalDuration, 0.0f, NumericLimits<float>::Max()) ||
         playable.looping != (playable.signalDuration == 0.0f))) {
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    if (playable.signalBusSendCount > MaxSoundSignalBusSends) {
        return Created::Failure(ErrorCode::CapacityExceeded);
    }

    for (uint32 index = 0; index < playable.signalBusSendCount; ++index) {
        if (auto valid = ValidateSignalBusSendValue(playable.signalBusSends[index]); !valid) {
            return Created::Failure(valid.Error());
        }
    }

    if (sources != 1 || (hasPcm && !pcm->IsFinite()) ||
        !IsFiniteWithin(playable.volume, 0.0f, audio::MaxVoiceGain) ||
        !IsFiniteWithin(playable.pitch, audio::MinPitch, audio::MaxPitch) ||
        !IsFiniteWithin(playable.priority, MinSoundPriority, MaxSoundPriority) ||
        static_cast<uint8>(playable.virtualizationMode) >
            static_cast<uint8>(SoundVirtualizationMode::SeekRestart) ||
        static_cast<uint8>(playable.starvationPolicy) >
            static_cast<uint8>(SoundStarvationPolicy::Skip)) {
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    // 자막 값(3.59.2절)이다.
    if (playable.subtitles) {
        if (playable.subtitles->entries.Size() > MaxSoundSubtitles) {
            return Created::Failure(ErrorCode::CapacityExceeded);
        }

        for (const SubtitleValue& subtitle : playable.subtitles->entries) {
            if (auto valid = ValidateSubtitleValue(subtitle); !valid) {
                return Created::Failure(valid.Error());
            }
        }
    }

    // 믹서 AudioClipDesc와 같은 규칙: 둘 다 0이면 전체, 아니면 시작 < 끝 ≤ frame 수.
    const bool wholeLoop = playable.loopBegin == 0 && playable.loopEnd == 0;
    if (!wholeLoop &&
        (playable.loopEnd <= playable.loopBegin || playable.loopEnd > playable.FrameCount())) {
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    if (playable.attenuation.HasValue()) {
        if (auto valid = ValidateSoundAttenuation(playable.attenuation.Value()); !valid) {
            return Created::Failure(valid.Error());
        }
    }

    if (playable.category) {
        if (auto valid = ValidateSoundCategoryChain(*playable.category.Get()); !valid) {
            return Created::Failure(valid.Error());
        }
    }

    if (playable.effectChain) {
        if (auto valid = ValidateSoundEffectChainValue(*playable.effectChain.Get()); !valid) {
            return Created::Failure(valid.Error());
        }
    }

    // 버스(3.45.7절): 기본 버스 사슬과 send 값.
    if (playable.bus) {
        if (auto valid = ValidateMixBusChain(*playable.bus.Get()); !valid) {
            return Created::Failure(valid.Error());
        }
    }

    if (playable.busSendCount > MaxMixBusSends) {
        return Created::Failure(ErrorCode::CapacityExceeded);
    }

    for (uint32 index = 0; index < playable.busSendCount; ++index) {
        if (auto valid = ValidateMixBusSendValue(playable.busSends[index]); !valid) {
            return Created::Failure(valid.Error());
        }
    }

    if (auto valid = ValidateSoundModulationValue(playable.modulation); !valid) {
        return Created::Failure(valid.Error());
    }

    // 동시 발음 항목: 수 ≤ MaxConcurrencyGroups, 키가 있고, 설정이 범위 안이다(3.41.2절).
    if (playable.concurrencyCount > MaxConcurrencyGroups) {
        return Created::Failure(ErrorCode::CapacityExceeded);
    }

    for (uint32 index = 0; index < playable.concurrencyCount; ++index) {
        const SoundConcurrencyEntry& entry = playable.concurrency[index];
        if (entry.key == 0) {
            return Created::Failure(ErrorCode::InvalidArgument);
        }

        if (auto valid = ValidateSoundConcurrencySettings(entry.settings); !valid) {
            return Created::Failure(valid.Error());
        }

        // 같은 그룹은 한 번만(UE ConcurrencySet은 집합 — 같은 키가 둘이면 자리를 둘 차지한다).
        for (uint32 earlier = 0; earlier < index; ++earlier) {
            if (playable.concurrency[earlier].key == entry.key &&
                playable.concurrency[earlier].isOverride == entry.isOverride) {
                return Created::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    auto made = SharedPtr<SoundPlayable>::TryMake(allocator, playable);
    if (!made) {
        return Created::Failure(made.Error());
    }

    return Created::Success(SoundSourceRef(SharedPtr<const SoundPlayable>(Move(made.Value()))));
}

uint64 SoundSourceRef::UseCount() const noexcept {
    return playable_.UseCount();
}

} // namespace rocks

namespace rocks {

namespace {

// PCM 큐 팩토리다(3.57.11절).
class PcmQueueFactory final : public SoundGeneratorFactory {
public:
    explicit PcmQueueFactory(SharedPtr<audio::AudioPcmQueue> queue) noexcept : queue_(Move(queue)) {
    }

    uint32 Channels() const noexcept override {
        return queue_->Channels();
    }

    uint32 SampleRate() const noexcept override {
        return queue_->SampleRate();
    }

    Result<UniquePtr<audio::AudioGenerator>> Create(Allocator& allocator) noexcept override {
        return audio::CreatePcmQueueGenerator(queue_, allocator);
    }

private:
    SharedPtr<audio::AudioPcmQueue> queue_;
};

// 마이크 입력 팩토리다(3.57.45.6절).
class CaptureFactory final : public SoundGeneratorFactory {
public:
    explicit CaptureFactory(SharedPtr<audio::AudioCaptureStream> stream) noexcept
        : stream_(Move(stream)) {
    }

    uint32 Channels() const noexcept override {
        return stream_->Format().channels;
    }

    uint32 SampleRate() const noexcept override {
        return stream_->Format().sampleRate;
    }

    Result<UniquePtr<audio::AudioGenerator>> Create(Allocator& allocator) noexcept override {
        return stream_->CreateGenerator(allocator);
    }

    bool FixedRate() const noexcept override {
        return true;
    }

private:
    SharedPtr<audio::AudioCaptureStream> stream_;
};

} // namespace

Result<SharedPtr<SoundGeneratorFactory>>
MakeCaptureFactory(SharedPtr<audio::AudioCaptureStream> stream, Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<SoundGeneratorFactory>>;
    if (!stream) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto made = SharedPtr<CaptureFactory>::TryMake(allocator, Move(stream));
    if (!made) {
        return Made::Failure(made.Error());
    }

    return Made::Success(SharedPtr<SoundGeneratorFactory>(Move(made.Value())));
}

Result<SharedPtr<SoundGeneratorFactory>> MakePcmQueueFactory(SharedPtr<audio::AudioPcmQueue> queue,
                                                             Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<SoundGeneratorFactory>>;
    if (!queue) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto made = SharedPtr<PcmQueueFactory>::TryMake(allocator, Move(queue));
    if (!made) {
        return Made::Failure(made.Error());
    }

    return Made::Success(SharedPtr<SoundGeneratorFactory>(Move(made.Value())));
}

} // namespace rocks

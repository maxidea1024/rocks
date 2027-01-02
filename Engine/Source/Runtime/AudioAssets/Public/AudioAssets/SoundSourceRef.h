#pragma once

#include <Audio/AudioCaptureStream.h>
#include <Audio/AudioGenerator.h>
#include <Audio/AudioSpatializer.h>
#include <Audio/DistanceAttenuation.h>
#include <AudioAssets/AttenuationTypes.h>
#include <AudioAssets/MixBusData.h>
#include <AudioAssets/Modulation/SoundModulationData.h>
#include <AudioAssets/SignalBus/SignalBusData.h>
#include <Core/Math/Vector3.h>
#include <Base/NumericLimits.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Curves/TangentCurve.h>
#include <AudioAssets/SoundCategoryChain.h>
#include <AudioAssets/SoundPcm.h>
#include <AudioAssets/SoundConcurrencyEntry.h>
#include <AudioAssets/SoundEffectTypes.h>
#include <AudioAssets/SoundPlaybackSettings.h>
#include <AudioAssets/SoundStreamData.h>
#include <AudioAssets/SoundSubtitles.h>
#include <AudioAssets/WaveTableBankData.h>
#include <Object/AssetId.h>

// 재생 요청이 넘기는 사운드 스냅숏이다(Docs/Design/AudioSystem 3.35.3절). 재생은 시작 때의
// 스냅숏을 끝까지 쓰므로, 원본 객체가 GC되거나 다시 임포트되어도 이미 시작한 재생에 영향이 없다.
// 게임 스레드에서 만들고, 제어 pipe가 공유 참조로 받는다.
//
// 사용 예:
//   SoundPlayable playable;
//   playable.pcm = pcm;              // SharedPtr<const SoundPcm>
//   playable.looping = true;
//   auto sound = SoundSourceRef::TryCreate(allocator, playable);
//   (void)audio->Play2D(sound.Value());
namespace rocks::soundgraph {

class SoundGraphGeneratorFactory;

} // namespace rocks::soundgraph

namespace rocks {

// 공간화 plugin 설정 스냅숏이다(SpatializerSourceSettings::MakeSettings — plugin이 TypeKey로 형식을
// 확인한다, 3.55.2절).
using SpatializerSettingsRef = SharedPtr<const audio::AudioSpatializerSettings>;

// 감쇠 스냅숏이다(AttenuationSettings 값 — 3.13.1·3.42.1절). 거리는 cm, 각도는 도, 주파수는 Hz다.
// 곡선은 에셋 커브를 깊이 복사한 공유 사본이다(제어 쪽이 Registry 없이 평가한다). 쓰이는 곡선(모델·
// 방법이 Custom)은 null이면 안 된다(ValidateSoundAttenuation).
struct SoundAttenuation {
    // 거리 감쇠를 한다(UE bAttenuate).
    bool attenuate = true;
    // 리스너 방향으로 패닝한다(UE bSpatialize). false면 Direct(2D) 출력이다.
    bool spatialize = true;
    audio::DistanceAttenuationSettings distance;
    // 모양과 크기(3.42.2절 — 성분의 뜻은 SoundAttenuationShape)다.
    SoundAttenuationShape shape = SoundAttenuationShape::Sphere;
    Vec3 shapeExtents = Vec3(DefaultAttenuationShapeRadius, 0.0f, 0.0f);
    float coneOffset = 0.0f;
    float coneSphereRadius = 0.0f;
    float coneSphereFalloffDistance = 0.0f;
    // distance.model이 Custom일 때의 거리 곡선(X = falloff로 정규화한 거리)이다.
    SharedPtr<const TangentCurve> customDistanceCurve;
    // 공기 흡수(3.42.3절)다.
    bool attenuateWithLowPass = false;
    SoundAbsorptionMethod absorptionMethod = SoundAbsorptionMethod::Linear;
    bool logFrequencyScaling = false;
    float absorptionDistanceMin = DefaultAbsorptionDistanceMin;
    float absorptionDistanceMax = DefaultAbsorptionDistanceMax;
    float lowPassFrequencyAtMin = MaxAttenuationFilterFrequency;
    float lowPassFrequencyAtMax = MaxAttenuationFilterFrequency;
    float highPassFrequencyAtMin = 0.0f;
    float highPassFrequencyAtMax = 0.0f;
    SharedPtr<const TangentCurve> customLowPassAbsorptionCurve;
    SharedPtr<const TangentCurve> customHighPassAbsorptionCurve;
    // 우선순위 거리 감쇠(3.42.4절)다.
    bool enablePriorityAttenuation = false;
    SoundPriorityAttenuationMethod priorityAttenuationMethod =
        SoundPriorityAttenuationMethod::Linear;
    float priorityAttenuationMin = 1.0f;
    float priorityAttenuationMax = 1.0f;
    float priorityAttenuationDistanceMin = DefaultPriorityAttenuationDistanceMin;
    float priorityAttenuationDistanceMax = DefaultPriorityAttenuationDistanceMax;
    float manualPriorityAttenuation = 1.0f;
    SharedPtr<const TangentCurve> customPriorityAttenuationCurve;
    // 리스너 focus(3.42.5절)다.
    bool enableListenerFocus = false;
    bool enableFocusInterpolation = false;
    float focusAzimuth = DefaultFocusAzimuth;
    float nonFocusAzimuth = DefaultNonFocusAzimuth;
    float focusDistanceScale = 1.0f;
    float nonFocusDistanceScale = 1.0f;
    float focusPriorityScale = 1.0f;
    float nonFocusPriorityScale = 1.0f;
    float focusVolumeAttenuation = 1.0f;
    float nonFocusVolumeAttenuation = 1.0f;
    float focusAttackInterpSpeed = 1.0f;
    float focusReleaseInterpSpeed = 1.0f;
    // 스테레오 원본의 좌우 간격(3.42.6절)이다.
    float stereoSpread = DefaultStereoSpread;
    // UE NonSpatializedRadiusStart·End·Mode다(3.35.7·3.42.6절).
    float nonSpatializedRadiusStart = 0.0f;
    float nonSpatializedRadiusEnd = 0.0f;
    SoundNonSpatializedMode nonSpatializedMode = SoundNonSpatializedMode::OmniDirectional;
    // 공간화 방법과 plugin 설정 스냅숏(3.55.2절 — Plugin이고 설정 에셋이 있을 때만)이다.
    SoundSpatializationMethod spatialization = SoundSpatializationMethod::Panning;
    SpatializerSettingsRef pluginSettings;
    // 차폐(3.42.7절)다.
    bool enableOcclusion = false;
    float occlusionLowPassFrequency = MaxAttenuationFilterFrequency;
    float occlusionVolumeAttenuation = 1.0f;
    float occlusionInterpolationSeconds = DefaultOcclusionInterpolationSeconds;
    // 리버브 send(3.48.2절)다. CustomCurve면 곡선이 있어야 한다.
    bool enableReverbSend = true;
    ReverbSendMethod reverbSendMethod = ReverbSendMethod::Linear;
    float reverbWetLevelMin = DefaultReverbWetLevelMin;
    float reverbWetLevelMax = DefaultReverbWetLevelMax;
    float reverbDistanceMin = DefaultReverbDistanceMin;
    float reverbDistanceMax = DefaultReverbDistanceMax;
    float manualReverbSendLevel = 0.0f;
    SharedPtr<const TangentCurve> customReverbSendCurve;
    // 버스 send(3.45.7절 — 켰을 때 앞 busSendCount개, 모두 post)다.
    bool enableBusSends = false;
    uint32 busSendCount = 0;
    MixBusSendValue busSends[MaxMixBusSends];
};

// 감쇠 스냅숏의 공유 참조다(재생 단위 감쇠 — 3.63.5절, AttenuationSettings::MakeRef가 만든다). 제어
// pipe가 마지막 참조를 놓을 수 있으므로 스레드 안전한 allocator에 만든다.
using SoundAttenuationRef = SharedPtr<const SoundAttenuation>;

// 재생의 리버브 send 양(3.48.1절 — UE SoundWave.cpp 3897–3921)이다. attenuation이 있으면 그
// 방법(enableReverbSend 거짓이면 0), 없으면 Manual = default2DAmount. distance는 리스너 거리(cm)다.
// 결과는 [0, 1]이다.
ROCKS_AUDIOASSETS_API float EvaluateReverbSendLevel(const SoundAttenuation* attenuation,
                                                    float default2DAmount, float distance) noexcept;

// pcm(통째 PCM)과 stream(실시간 디코드할 압축 데이터 — 3.40.3절) 중 하나만 쓴다. 채널·rate·frame
// 수는 있는 쪽에서 읽는다(ChannelCount 등 — 스트림 재생에서 pcm을 역참조하지 않게).
// 절차 원본 팩토리다(Docs/Design/AudioSystem 3.57.11절 — UE ISoundGenerator·USynthComponent).
// 엔진이 재생마다 제어 쪽에서 Create를 불러 audio::AudioGenerator를 만든다(생성기는 AudioRT에서
// 돈다 — 무할당·무잠금 계약). 채널·rate는 만든 생성기와 같아야 한다(다르면 그 재생이 실패한다).
// 팩토리는 여러 재생이 공유할 수 있다(스레드: 제어 쪽에서만 Create를 부른다).
class ROCKS_AUDIOASSETS_API SoundGeneratorFactory {
public:
    virtual ~SoundGeneratorFactory() = default;

    // 출력 채널(1·2·4·6·8)과 rate(clip rate 범위)다. 바뀌지 않는다.
    virtual uint32 Channels() const noexcept = 0;
    virtual uint32 SampleRate() const noexcept = 0;

    // 재생 하나의 생성기를 만든다(제어 쪽 — 할당). 오류는 그 재생 시작 실패다.
    virtual Result<UniquePtr<audio::AudioGenerator>> Create(Allocator& allocator) noexcept = 0;

    // 생성기가 늘 1배속으로 소비되어야 하는가다(3.57.45.4절 — 마이크 입력은 jitter·drift 조절이
    // capture rate 소비를 전제로 한다). 참이면 엔진이 그 재생의 pitch를 1로 고정한다(사운드·분류·
    // 모듈레이션·재생 pitch를 곱하지 않고, 재생 때 요청 pitch가 1이 아니면 Warning).
    virtual bool FixedRate() const noexcept {
        return false;
    }

    // SoundGraph 팩토리면 그 팩토리다(엔진이 그래프 재생의 파라미터 접점·mix rate 인스턴스를 만든다
    // — 3.57.18절). 그 밖은 null이다.
    virtual soundgraph::SoundGraphGeneratorFactory* AsSoundGraph() noexcept {
        return nullptr;
    }
};

// PCM 큐 팩토리다(3.57.11절 — 큐 하나는 한 번에 한 재생만 읽는다: 앞 재생의 생성기가 남아 있으면
// Create가 Busy다). 오류: queue null InvalidArgument, 할당 실패.
ROCKS_AUDIOASSETS_API Result<SharedPtr<SoundGeneratorFactory>>
MakePcmQueueFactory(SharedPtr<audio::AudioPcmQueue> queue, Allocator& allocator) noexcept;

// 마이크 입력 팩토리다(3.57.45.6절 — UE UAudioCaptureComponent). Create는 stream의 생성기를 만든다
// (stream 하나는 한 번에 소비자 하나: 앞 재생의 생성기나 reader가 남아 있으면 Busy, Closed면
// InvalidArgument). 채널·rate는 stream 형식이고 FixedRate는 참이다. 오류: stream null
// InvalidArgument, 할당 실패.
//
// 사용 예:
//   auto stream = audio.OpenCapture(request, {});
//   auto factory = MakeCaptureFactory(stream.Value(), allocator);
//   SoundPlayable playable;
//   playable.generator = factory.Value();
//   auto sound = SoundSourceRef::TryCreate(allocator, playable);
//   auto handle = audio.Play2D(sound.Value());     // 마이크 → 출력
ROCKS_AUDIOASSETS_API Result<SharedPtr<SoundGeneratorFactory>>
MakeCaptureFactory(SharedPtr<audio::AudioCaptureStream> stream, Allocator& allocator) noexcept;

// 생성기 원본의 모듈레이터·모듈레이션 매개변수 표다(SoundGraph 에셋 표 순서 — 3.57.44절 f7c).
// 에셋이 재생 스냅숏마다 만든다(모듈레이터는 새 serial — 편집한 설정이 다음 재생에 반영된다).
inline constexpr uint32 MaxGeneratorModulators = 16;
inline constexpr uint32 MaxGeneratorModulationParameters = 16;

struct SoundGeneratorModulation {
    uint32 modulatorCount = 0;
    ControlModulatorRef modulators[MaxGeneratorModulators];
    uint32 parameterCount = 0;
    audio::ControlParameterValues parameters[MaxGeneratorModulationParameters];
};

// 생성기 원본의 신호 버스 표다(SoundGraph 에셋 표 순서 — 3.57.44절 f7d).
inline constexpr uint32 MaxGeneratorSignalBuses = 16;

struct SoundGeneratorSignalBuses {
    uint32 count = 0;
    SignalBusTarget buses[MaxGeneratorSignalBuses];
};

// 생성기 원본의 WaveTable bank 표다(SoundGraph 에셋 표 순서 — 3.57.47절 f10d). null bank는 bank
// 없음이다. 인스턴스가 생성 때 쥐어 bank 칸 주소가 인스턴스 수명 동안 산다.
inline constexpr uint32 MaxGeneratorWaveTableBanks = 16;

struct SoundGeneratorWaveTableBanks {
    uint32 count = 0;
    WaveTableBankRef banks[MaxGeneratorWaveTableBanks];
};

struct SoundPlayable {
    SharedPtr<const SoundPcm> pcm;
    SharedPtr<const SoundStreamData> stream;
    // 절차 원본(3.57.11절): pcm·stream·신호 버스 대신 재생마다 생성기를 만든다. non-loop이고
    // 시작 위치는 0만이며 길이를 모른다(FrameCount는 상한 — 끝은 생성기가 정한다).
    SharedPtr<SoundGeneratorFactory> generator;
    // 생성기 원본의 모듈레이터 표다(SoundGraph — 없으면 null, 3.57.44절 f7c).
    SharedPtr<const SoundGeneratorModulation> generatorModulation;
    // 생성기 원본의 신호 버스 표다(SoundGraph — 없으면 null, 3.57.44절 f7d).
    SharedPtr<const SoundGeneratorSignalBuses> generatorSignalBuses;
    // 생성기 원본의 WaveTable bank 표다(SoundGraph — 없으면 null, 3.57.47절 f10d).
    SharedPtr<const SoundGeneratorWaveTableBanks> generatorWaveTableBanks;
    bool looping = false;
    // loop 구간이다(frame). 둘 다 0이면 clip 전체다.
    uint32 loopBegin = 0;
    uint32 loopEnd = 0;
    // 사운드 기본 volume([0, MaxVoiceGain])·pitch([MinPitch, MaxPitch])다.
    float volume = 1.0f;
    float pitch = 1.0f;
    // 없으면 비공간화(2D)다.
    Optional<SoundAttenuation> attenuation;
    // 4채널 원본을 1차 앰비소닉(ACN·UE 규약)으로 재생한다(UE bIsAmbisonics — 3.55.3절). 4채널이
    // 아니면 엔진이 무시하고 Warning을 남긴다.
    bool isAmbisonics = false;
    // 재생 우선순위([MinSoundPriority, MaxSoundPriority] — 3.41.1절)와 voice 배정 때 들리는 크기를
    // 곱하지 않을지(UE bBypassVolumeScaleForPriority)다.
    float priority = DefaultSoundPriority;
    bool bypassVolumeScaleForPriority = false;
    // loop 재생의 가상화 모드다(3.41.3절). voice를 잃었다 되찾을 때의 시작 위치도 정한다.
    SoundVirtualizationMode virtualizationMode = SoundVirtualizationMode::Restart;
    // 스트림 재생의 굶음 정책이다(3.46.11절 — stream일 때만 의미가 있다).
    SoundStarvationPolicy starvationPolicy = SoundStarvationPolicy::Resume;
    // 리버브 send를 켤지다(UE UAudioComponent::bReverb — 분류 reverb와 OR, 3.48.3절).
    bool reverb = false;
    // 분류 사슬이다(3.43.1절 — 없으면 엔진 기본 분류나 분류 없음)와 2채널 볼륨 ×0.5 여부다.
    SoundCategoryChainRef category;
    bool normalizeStereo = false;
    // 동시 발음 그룹이다(3.41.2절 — 앞 concurrencyCount개, 없으면 제한 없음).
    uint32 concurrencyCount = 0;
    SoundConcurrencyEntry concurrency[MaxConcurrencyGroups];
    // 버스(3.45.7절): 기본 버스(없으면 분류·엔진 기본·Master)와 그 send 켜기, 버스 send와 켜기다.
    MixBusRef bus;
    bool enableBaseBus = true;
    bool enableBusSends = true;
    uint32 busSendCount = 0;
    MixBusSendValue busSends[MaxMixBusSends];
    // 모듈레이션 대상(사운드 층 — 3.53.4절)이다.
    SoundModulationValue modulation;
    // 신호 버스 원본(3.54.2절 — SignalBusSound): pcm·stream 대신 이 버스를 읽는다. 채널 1·2,
    // duration 0이면 무한 loop(looping 참)이다. SampleRate·FrameCount는 0이다(엔진이 mix rate로
    // 센다).
    bool signalSource = false;
    SignalBusTarget signalBus;
    uint32 signalChannels = 0;
    float signalDuration = 0.0f;
    // 엔진이 수락 때 mix rate로 채우는 원본 길이(무한이면 1 frame loop)와 rate다(PCM 전제 경로를
    // 그대로 쓰게 — 3.54.4절). 에셋 스냅숏에서는 0이다.
    uint32 signalFrameCount = 0;
    uint32 signalSampleRate = 0;
    // 신호 send(세 지점 합 — 3.54.2절)와 끔(UE bEnableBusSends)이다.
    bool enableSignalBusSends = true;
    uint32 signalBusSendCount = 0;
    SignalBusSendValue signalBusSends[MaxSoundSignalBusSends];
    // 진단용 원본 에셋과 revision이다(메모리 생성이면 빈 값).
    AssetId asset;
    uint64 revision = 0;
    // 재생에 붙는 자막이다(3.59.2절 — 없으면 null).
    SoundSubtitlesRef subtitles;
    // 소리에 거는 효과 체인이다(3.72.3절 — 없으면 null).
    SoundEffectChainRef effectChain;

    uint32 ChannelCount() const noexcept {
        if (generator) {
            return generator->Channels();
        }

        return pcm ? pcm->ChannelCount() : (stream ? stream->ChannelCount() : signalChannels);
    }

    uint32 SampleRate() const noexcept {
        if (generator) {
            return generator->SampleRate();
        }

        return pcm ? pcm->SampleRate() : (stream ? stream->SampleRate() : signalSampleRate);
    }

    uint32 FrameCount() const noexcept {
        if (generator) {
            return NumericLimits<uint32>::Max();
        }

        return pcm ? pcm->FrameCount()
                   : (stream ? static_cast<uint32>(stream->FrameCount()) : signalFrameCount);
    }
};

class ROCKS_AUDIOASSETS_API SoundSourceRef {
public:
    SoundSourceRef() noexcept = default;

    // 스냅숏을 검사해 공유 참조로 만든다. 제어 pipe가 마지막 참조를 놓을 수 있으므로 allocator는
    // 스레드 안전해야 한다(엔진 기본 할당자·SystemAllocator — SoundPcm과 같은 조건). pcm이 없거나
    // 유한하지 않은 표본이 있거나, loop 구간이 잘못됐거나(끝 ≤ 시작, 끝 > frame 수),
    // volume·pitch·감쇠 값이 범위 밖·비유한이면 InvalidArgument다. 할당 실패는 OutOfMemory다.
    [[nodiscard]] static Result<SoundSourceRef> TryCreate(Allocator& allocator,
                                                          const SoundPlayable& playable) noexcept;

    bool IsValid() const noexcept {
        return static_cast<bool>(playable_);
    }

    // 빈 참조면 nullptr이다.
    const SoundPlayable* Get() const noexcept {
        return playable_.Get();
    }

    // 공유 참조 수다(진단·시험).
    uint64 UseCount() const noexcept;

private:
    explicit SoundSourceRef(SharedPtr<const SoundPlayable> playable) noexcept
        : playable_(Move(playable)) {
    }

    SharedPtr<const SoundPlayable> playable_;
};

// 스냅숏 검사만 한다(TryCreate와 같은 규칙). AttenuationSettings 등이 값 확인에 쓴다.
ROCKS_AUDIOASSETS_API Result<void> ValidateSoundAttenuation(const SoundAttenuation& value) noexcept;

} // namespace rocks

#pragma once

#include "AudioGraphTransmitter.h"
#include "AudioModulationSystem.h"
#include "ControlBatch.h"
#include "PlaybackFader.h"

#include <Audio/AudioMixer.h>
#include <Audio/AudioSignalPatchRing.h>
#include <Audio/AudioOutputDevice.h>
#include <Audio/AudioStreamService.h>
#include <Audio/WavFloatWriter.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <EngineAudio/AudioControlStats.h>
#include <EngineAudio/AudioSpatialization.h>
#include <SoundGraph/SoundGraphInstance.h>
#include <SoundGraph/SoundGraphServices.h>

// 제어 쪽 재생 상태다(Docs/Design/AudioSystem 3.35.6·3.41절). 제어 pipe 한 스레드만
// 부른다(Inline이면 게임 스레드, 종료 drain에서는 lane이 멈춘 뒤 게임 스레드). 믹서 제어 면과 장치
// Submit을 혼자 쓴다.
//
// 수명 순서(3.5.5절): terminal 수거 → Ended 결과 → voice를 놓기 대기 목록에 둠 → ReleaseVoice가
// 되면(ACK ≥ releaseMixFrame) clip 사용 수를 줄임 → 사용 0이면 UnregisterClip → 성공하면 PCM 참조를
// 놓는다. 그래서 AudioRT가 읽을 수 있는 PCM은 해제되지 않는다.
//
// voice 배정(3.41.1절): 재생 수락과 voice는 따로다. 묶음마다 살아 있는 재생을 들리는 크기 ×
// 우선순위로 정렬해 audio.voices.max까지만 voice를 준다. 상한 밖 one-shot은 끝나고,
// loop·remainActive 재생은 voice 없이(Voiceless) 남아 다시 경쟁한다. 재생에서 떼어 낸 voice는 분리
// 목록에서 fade를 마치고 이벤트 없이 회수된다.
namespace rocks {

class AudioChunkCache;
class AudioDeviceContext;

// 그래프 신호 버스 patcher들이 함께 쥐는 장치 고리다(3.57.44절 f7d — AudioGraphSignalBuses.cpp).
// 장치 문맥이 사라지면(Abandon·소멸) device가 null이 되고, patcher는 더 잡지 않고 놓기는 건너뛴다
// (링은 장치 문맥이 소유해 함께 사라진다).
struct GraphSignalHub {
    AudioDeviceContext* device = nullptr;
};

// 그래프 Wave Writer 쓰기 칸 공급자다(3.57.44절 f7f — AudioGraphWaveWriters.cpp, 장치에 하나).
// 장치 문맥이 사라지면(Abandon·소멸) device가 null이 되고, 더 잡지 않고 놓기는 건너뛴다(칸은
// 장치 문맥이 소유해 함께 사라진다).
class GraphWaveWriterHost final : public soundgraph::SoundGraphWaveWriterHost {
public:
    Result<soundgraph::SoundGraphWaveWriterLink*> Acquire(uint32 channels,
                                                          uint32 sampleRate) noexcept override;
    void Release(soundgraph::SoundGraphWaveWriterLink* link) noexcept override;

    AudioDeviceContext* device = nullptr;
};

class AudioDeviceContext final : private soundgraph::SoundGraphClipStreamingHost {
    friend class GraphSignalPatcher;
    friend class GraphWaveWriterHost;

public:
    // 보내기 전 Stop이 없다는 마커다.
    static constexpr uint32 NoPendingStop = NumericLimits<uint32>::Max();
    // 가청 거리 밖이면 만들지 않는 짧은 one-shot의 길이 상한(초)이다(UE
    // au.SoundDistanceOptimizationLength — 3.41.1절).
    static constexpr uint32 ShortSoundSeconds = 1;
    // 이 값 이하로 들리는 재생은 voice를 받지 않는다(UE au.WaveInstanceMinVolume =
    // UE_KINDA_SMALL_NUMBER — 3.41.1절 무음 컬링).
    static constexpr float SilentVolumeThreshold = 1.0e-4f;
    // 들리지 않는 재생의 볼륨 가중 우선순위 offset이다(UE GetVolumeWeightedPriority의 P − 201).
    static constexpr float InaudibleWeightOffset = 201.0f;
    // always-play의 볼륨 가중 우선순위(UE FLT_MAX / MAX_VOLUME — SoundWave.cpp:3846–3850)와 동시
    // 발음 우선순위 offset(UE MAX_SOUND_PRIORITY + 1 — ActiveSound.cpp:435–437)이다(3.43.4절).
    static constexpr float AlwaysPlayWeight = NumericLimits<float>::Max() / 4.0f;
    static constexpr float AlwaysPlayConcurrencyOffset = MaxSoundPriority + 1.0f;
    // 스테레오 정규화 배수(UE bApplyNormalizationToStereoSounds ×0.5)다.
    static constexpr float StereoNormalizationGain = 0.5f;
    // 믹스 테이블·override·분류 거리 배수 테이블 용량이다(3.43.6·3.43.7절 — 차면 무시하고 센다).
    static constexpr uint32 MaxActiveMixes = 64;
    static constexpr uint32 MaxMixOverrides = 128;
    static constexpr uint32 MaxCategoryDistanceScales = 256;
    // voice를 되찾을 때(SeekRestart 위치) 거는 fade-in 길이(mix frame)다.
    static constexpr uint32 ResumeFadeFrames = audio::DefaultParamRampFrames;
    // 여유가 없을 때 정지 fade 중 voice를 끊는 fade(mix frame)다(UE StopNow 대신 짧은 fade — 끊김
    // 방지).
    static constexpr uint32 MinStopFadeFrames = 64;
    // 동시 발음 그룹 테이블 용량이다(3.41.2절 — 차면 그 재생은 Failed).
    static constexpr uint32 MaxActiveConcurrencyGroups = 1024;
    // 이 값 이하인 동시 발음 volume scale은 0으로 본다(UE au.Concurrency.MinVolumeScale).
    static constexpr float MinConcurrencyVolumeScale = 1.0e-3f;
    // steal fader의 끝 dB다(UE FVolumeFader Logarithmic 바닥 KINDA_SMALL_NUMBER = −80 dB).
    static constexpr float StealFadeFloorDb = -80.0f;
    // volume scale ramp의 dB 바닥이다(MinConcurrencyVolumeScale = −60 dB).
    static constexpr float ConcurrencyScaleFloorDb = -60.0f;
    // cull 규칙 그룹의 loop가 이 초보다 짧게 voice를 냈으면 steal fade 없이 멈춘다(UE AS 825–856).
    static constexpr double StealImmediateSeconds = 0.1;
    // cull·순위 정렬의 동률 판정 폭이다(UE IsNearlyEqual·UE_KINDA_SMALL_NUMBER).
    static constexpr double ConcurrencyTieTolerance = 1.0e-4;

    // 믹서 범위로 자른 실효 pitch다(사용자 ramp 값 × 사운드 pitch — 믹서가 쓰는 값과 같다).
    static float ClampVoicePitch(float value) noexcept {
        return math::Clamp(value, audio::MinPitch, audio::MaxPitch);
    }

    // streams·decoders는 스트림 재생(3.40.3절)에 쓴다(null이면 스트림 재생은 Failed). 둘 다
    // context보다 오래 살아야 한다. chunkCache는 sidecar 스트림의 청크 캐시다(3.46.4절 — null이면
    // sidecar 재생은 Failed).
    AudioDeviceContext(Allocator& allocator, audio::AudioOutputDevice& device,
                       audio::AudioStreamService* streams, const audio::AudioDecoderTable* decoders,
                       SharedPtr<AudioChunkCache> chunkCache) noexcept;
    AudioDeviceContext(const AudioDeviceContext&) = delete;
    AudioDeviceContext& operator=(const AudioDeviceContext&) = delete;
    ~AudioDeviceContext() noexcept;

    // 테이블을 미리 잡는다(처리 중 할당을 줄인다). maxActiveVoices는 audio.voices.max, reverbQuad는
    // audio.reverb.quad다(3.47.6절).
    Result<void> Initialize(
        uint32 maxActiveVoices,
        audio::ReverbQuadBehavior reverbQuad = audio::ReverbQuadBehavior::QuadMatched) noexcept;
    // SoundGraph Wave Writer 공급자와 파일 폴더(비면 Saved/AudioCaptures — 복사한다)를
    // 둔다(3.57.44절 f7f, Initialize 앞).
    Result<void> InitializeGraphWaveWriters(StringView directory) noexcept;

    // 묶음 하나를 처리한다(3.41.4절 순서): 미룬 Play 재시도 → 시작·terminal 수거·회수 → 명령 →
    // 공간·추정 갱신 → voice 배정 → 마스터 gain·파라미터 게시.
    void Process(ControlBatch& batch) noexcept;

    // batch의 모듈레이션 명령만 적용하고 믹스 읽기의 답을 batch에 싣는다. 값은 다음 Process가
    // 갱신한다. 제어 쪽이 쉬는 동안 게임 스레드가 부른다(뒤로 간 앱의 프로필 저장 — 3.65.3절).
    void ApplyModulationCommands(ControlBatch& batch) noexcept;

    // 종료: 장치 stop-all epoch를 올리고 voice 없는 재생을 끝낸다. 이 뒤로는 수락·voice 배정을 하지
    // 않는다(종료 drain은 수거·회수만 — 3.41.4절).
    void StopAll(uint32 fadeFrames) noexcept;

    // 박자 재생 hook(3.52.4절 — 스케줄러가 확정·취소 때 부른다).
    engine_audio_detail::BeatPlayDecision CommitBeatPlay(uint32 slot, uint64 frame,
                                                         uint64 deadline) noexcept;
    void CancelBeatPlay(uint32 slot) noexcept;

    // 박자 시계 스케줄러 묶음 앞·끝이다(3.52절 — 확정은 voice 배정 앞의 CommitBatch).
    engine_audio_detail::BeatFrameContext BeatFrames() const noexcept;
    void BeginBeats(ControlBatch& batch) noexcept;
    void EndBeats(ControlBatch& batch) noexcept;
    // voice 없는 재생을 끝낸다(확정 전 박자 재생이면 박자 명령 Canceled — 3.52.4절).
    void EndWithoutVoice(uint32 slot, PlaybackEndReason reason, ControlBatch& batch) noexcept;
    // 수락의 남은 판정(가청·가상화·동시 발음)이다(박자 재생은 확정 때 부른다).
    void FinishAccept(uint32 slot, ControlBatch& batch, uint64 now) noexcept;

    // 살아 있는 재생·분리 voice·놓기 대기 voice·등록 clip이 모두 없다.
    bool IsIdle() const noexcept;

    // 장치를 닫고 디코드 서비스를 멈춘 뒤(AudioRT·콜백·디코드 스레드가 끝난 뒤) 모든 참조를 놓는다.
    // 믹서는 부르지 않는다.
    void Abandon() noexcept;

    AudioControlStats Stats() const noexcept;
    AudioControlStats StatsWithoutStreams() const noexcept;

private:
    // 박자 재생 시작 frame이 없음을 뜻한다.
    static constexpr uint64 NoBeatStartFrame = NumericLimits<uint64>::Max();
    // 페이드 끝 frame이 없음을 뜻한다(어느 시각보다도 뒤다).
    static constexpr uint64 NoFadeFrame = NumericLimits<uint64>::Max();

    enum class RecordState : uint8 {
        Inactive,
        // voice와 Play 명령을 만들었지만 명령 링이 차서 아직 보내지 못했다.
        Deferred,
        Submitted,
        // 살아 있지만 voice가 없다(3.41.1절 — 새 재생, 상한 밖 loop·remainActive, 무음 loop).
        Voiceless,
        // 가상이다(3.41.3절 — 가청 거리 밖 loop, 동시 발음 거부·빼앗김). voice 경쟁에 나가지 않고
        // 검사 간격마다 실현을 시도한다.
        Virtual,
        // 박자 재생의 확정 전이다(3.52.4절 AU10a3 — voice·동시 발음·가상화 밖, 커서 멈춤). 확정 때
        // 남은 수락 판정을 거쳐 Voiceless가 된다.
        BeatPending
    };

    // 동시 발음 그룹 모드다(UE FSoundConcurrencyManager 맵 넷 — SoundConcurrency.h:439–450).
    enum class ConcurrencyMode : uint8 {
        // 에셋 그룹(전역 공유).
        Group,
        // 에셋 그룹 × 소유자.
        Owner,
        // 사운드 재정의(사운드마다).
        Sound,
        // 사운드 재정의 × 소유자.
        OwnerPerSound
    };

    // dB 선형 ramp다(동시 발음 volume scale·steal fader — UE SC 200–240·FVolumeFader Logarithmic).
    // 선형값 0은 floorDb로 본다. frames가 0이면 목표값이다.
    struct DecibelRamp {
        float fromDb = 0.0f;
        float toDb = 0.0f;
        float floorDb = 0.0f;
        uint64 startFrame = 0;
        uint32 frames = 0;

        void Set(float linear, float floor) noexcept;
        void StartTo(float targetLinear, uint64 frame, uint32 length) noexcept;
        float At(uint64 frame) const noexcept;
        bool IsRamping(uint64 frame) const noexcept;
    };

    // 재생이 속한 동시 발음 그룹 하나다(멤버십은 재생 기록이 쥔다 — 그룹 테이블은 수만 센다).
    struct ConcurrencyLink {
        uint32 group = 0;
        // Default 순서의 세대(들어올 때 그룹 수)·Distance/Priority 순서의 자리다.
        uint32 generation = 0;
        // 이 그룹의 volume scale과 그 목표(선형)다.
        DecibelRamp scale;
        float target = 1.0f;
        // 이번 묶음에 들어왔다(Distance/Priority 순서의 첫 목표는 바로 적용 — UE).
        bool fresh = true;
    };

    // 동시 발음 그룹 테이블의 칸이다.
    struct ConcurrencyGroupState {
        bool used = false;
        ConcurrencyMode mode = ConcurrencyMode::Group;
        uint64 owner = 0;
        uint64 key = 0;
        SoundConcurrencySettings settings;
        uint32 count = 0;
        uint64 lastPlayMixFrame = 0;
    };

    // 제어 쪽 값 ramp다(3.35.6절 — mix clock으로 평가한다). frames가 0이면 target이다.
    struct ValueRamp {
        float from = 1.0f;
        float target = 1.0f;
        uint64 startFrame = 0;
        uint32 frames = 0;

        void Set(float value) noexcept {
            from = value;
            target = value;
            frames = 0;
        }

        float At(uint64 frame) const noexcept;
        bool IsRamping(uint64 frame) const noexcept;
        bool IsRising(uint64 frame) const noexcept;
        void StartFrom(float current, float value, uint64 frame, uint32 length) noexcept;
    };

    // 분류 실효값이다(3.43.2절 — 분류 없음이면 기본값).
    struct CategoryValues {
        float volume = 1.0f;
        float pitch = 1.0f;
        float lowPassFrequency = MaxAttenuationFilterFrequency;
        float distanceScale = 1.0f;
        bool alwaysPlay = false;
        bool isUiSound = false;
        bool isMusic = false;
        bool centerChannelOnly = false;
    };

    enum class MixPhase : uint8 {
        Inactive,
        FadingIn,
        Active,
        FadingOut,
        AwaitingRemoval
    };

    // 활성 믹스 하나다(3.43.7절, UE FSoundMixState). 시각은 mix frame이다.
    struct MixState {
        MixSnapshotRef ref;
        uint32 activeRefs = 0;
        uint32 passiveRefs = 0;
        bool base = false;
        bool remove = false;
        bool hasFadeOut = false;
        MixPhase phase = MixPhase::Inactive;
        float t = 0.0f;
        uint64 fadeInStart = 0;
        uint64 fadeInEnd = 0;
        uint64 fadeOutStart = 0;
        uint64 end = 0;
    };

    // 분류 override 하나다(3.43.6절 — UE FSoundMixClassOverride).
    struct MixOverride {
        uint64 mixKey = 0;
        uint64 categoryKey = 0;
        float targetVolume = 1.0f;
        float targetPitch = 1.0f;
        uint32 fadeFrames = 0;
        bool applyToChildren = false;
        bool applied = false;
        bool clearing = false;
        bool remove = false;
        ValueRamp volume;
        ValueRamp pitch;
    };

    // 이번 묶음 믹스 조정 하나다(보간·override가 반영된 배수).
    struct MixAdjustment {
        uint64 categoryKey = 0;
        float volume = 1.0f;
        float pitch = 1.0f;
        float lowPassFrequency = MaxAttenuationFilterFrequency;
        bool applyToChildren = false;
    };

    // 걸린 분류 감쇠 거리 배수다(3.43.6절 — 장치 수명 동안 남는다).
    struct CategoryScale {
        uint64 key = 0;
        ValueRamp ramp;
    };

    struct CategoryCache {
        const SoundCategoryChain* chain = nullptr;
        CategoryValues values;
    };

    // 지난 묶음에 passive로 건 믹스다.
    struct PassiveMix {
        uint64 mixKey = 0;
        bool seen = false;
    };

    // 신호 버스 칸이 없음이다(3.54.4절).
    static constexpr uint32 NoSignalBus = NumericLimits<uint32>::Max();

    // 재생 하나의 모듈레이션 대상(3.53.4절)이다: 대상마다 기본 단위 값·모듈레이터 칸과 계산한 값.
    struct RecordModulation {
        bool active = false;
        uint32 counts[audio::ControlDestinationCount] = {};
        uint32 entries[audio::ControlDestinationCount][MaxDestinationModulators] = {};
        float baseUnit[audio::ControlDestinationCount] = {};
        float volume = 1.0f;
        float pitch = 1.0f;
        float lowPassHz = audio::ControlMaxFilterFrequency;
        float highPassHz = audio::ControlMinFilterFrequency;
        uint64 version = 0;
    };

    struct Record {
        uint32 generation = 0;
        RecordState state = RecordState::Inactive;
        SoundSourceRef sound;
        uint32 clip = 0;
        audio::AudioVoiceHandle voice;
        audio::AudioRtCommand play;
        // 사용자 volume·pitch ramp(SetParameter·fadeInFrames)와 voice 복귀 fade-in(사용자 ramp와
        // 따로 — 사용자 SetParameter가 덮지 않게, 3.41.1절)이다.
        ValueRamp volume;
        ValueRamp pitch;
        ValueRamp resume;
        // 재생 페이드(3.63.7절)와 끝 시각이다. fadeInEndFrame에 FadedIn을 내고, fadeEndFrame에
        // 재생을 끝낸다. 모두 record 시계고 없으면 NoFadeFrame이다.
        engine_audio_detail::PlaybackFader fader;
        uint64 fadeInEndFrame = NoFadeFrame;
        uint64 fadeEndFrame = NoFadeFrame;
        uint32 scene = 0;
        uint32 sceneEpoch = 0;
        PlayPlacement placement = PlayPlacement::NonSpatial;
        Vec3d position;
        Quatd rotation = Quatd::Identity();
        AudioEmitterId emitter;
        // 재생 단위 감쇠다(없으면 사운드 것 — AttenuationOf로 읽는다, 3.63.5절).
        SoundAttenuationRef attenuation;
        // 고정 위치·emitter 재생이면서 감쇠 스냅숏이 있으면 묶음마다 공간 값을 다시 계산한다.
        bool spatialized = false;
        SpatialParams spatial;
        // 공간화(3.55.5절): plugin voice인지(voice를 받을 때 정한다)·Soundfield 재생인지(4채널
        // 앰비소닉 원본)와, 지난 plugin 게시의 소스 회전(UE LastEmitterWorldRotation)이다.
        bool pluginVoice = false;
        bool soundfield = false;
        Quatd lastEmitterRotation = Quatd::Identity();
        // focus(3.42.5절): 계수와 첫 갱신 마커·마지막 갱신 mix frame, 지금 배수다.
        float focusFactor = 1.0f;
        bool focusInitialized = false;
        uint64 focusMixFrame = 0;
        FocusScales focus;
        // 분류(3.43절): 수락 때의 사슬, 이번 묶음 실효값, 옵션 always-play·UI와 실효값, 재생
        // LPF·HPF, 차폐 간격 재정의, 처음 배정됐는지(passive 다시 걸기).
        SoundCategoryChainRef category;
        CategoryValues categoryValues;
        bool optionAlwaysPlay = false;
        bool optionUiSound = false;
        bool alwaysPlay = false;
        bool isUiSound = false;
        // 자막을 보일 재생이다: 거리·음량으로 들리지 않아도 끝내거나 가상화하지 않는다(3.59.3절).
        bool subtitled = false;
        // voice 없이 자막 시작을 알렸는지다(재생마다 한 번).
        bool subtitlesNoted = false;
        float playbackLowPass = MaxAttenuationFilterFrequency;
        float playbackHighPass = 0.0f;
        bool hasOcclusionInterval = false;
        float occlusionInterval = 0.0f;
        bool everAssigned = false;
        // 차폐(3.42.7절): 응답 대기, 첫 결과를 받음, 마지막 요청 mix frame, LPF·볼륨 보간(목표는
        // ramp target)이다.
        bool occlusionPending = false;
        bool occlusionChecked = false;
        // 마지막 차폐 질의의 답이다(들여다보기 — 3.61.3절).
        bool occluded = false;
        // 마지막 요청 순번이다(늦게 온 옛 요청의 응답을 새 요청의 답으로 받지 않게).
        uint32 occlusionSequence = 0;
        uint64 occlusionCheckFrame = 0;
        ValueRamp occlusionVolume;
        ValueRamp occlusionFilter;
        // 실효 우선순위(3.42.4절): voice 배정 W의 P_v와 동시 발음 우선순위 P_c다.
        float voicePriority = DefaultSoundPriority;
        float concurrencyPriority = DefaultSoundPriority;
        // 지금 voice가 시작했다(started)와 이 재생이 한 번이라도 시작했다(everStarted — Started
        // 이벤트는 한 번만).
        bool started = false;
        bool everStarted = false;
        // Clip·String·배열 파라미터 값 보유 상한 Warning을 냈다(재생마다 한 번 — 3.57.31절).
        bool graphHoldWarned = false;
        bool paramsDirty = false;
        // 보내기 전에 받은 Stop의 fade다(NoPendingStop이면 없음).
        uint32 pendingStopFade = 0;
        // 처음 받은 정지의 이유다(terminal Stopped를 이 사유로 바꾼다). 정지 요청 뒤에는 voice
        // 경쟁에 나가지 않는다.
        bool stopRequested = false;
        PlaybackEndReason stopReason = PlaybackEndReason::Stopped;
        // 정지 요청의 가장 짧은 fade다(여유 부족 때 이미 짧은 voice는 끊지 않는다).
        uint32 stopFade = NoPendingStop;
        // 복귀 fade-in을 실제 시작(Started)에서 시작한다(시작 대기·Deferred 동안 0을 유지
        // — 3.41.1절).
        bool resumePending = false;
        // 수락 순번(voice 배정 동률 — 먼저 수락한 쪽이 이긴다)·실효 우선순위·voice를 잃어도 남을지.
        uint64 sequence = 0;
        float priority = DefaultSoundPriority;
        bool remainActive = false;
        // SkipToNow로 수락했는지다(voice를 다시 시작할 때도 그대로 — 3.46.11절).
        bool startNow = false;
        // 박자 재생: 확정 때의 notReady 정책과 첫 voice 시작 mix frame(NoBeatStartFrame =
        // 없음)이다.
        PlayNotReadyPolicy beatNotReady = PlayNotReadyPolicy::StartWhenReady;
        uint64 beatStartFrame = NoBeatStartFrame;
        // 확정됐고 아직 Started를 내지 않은 박자 재생이다(그 전에 끝나면 박자 명령을 Canceled로).
        bool beatCommitted = false;
        // 모듈레이션(3.53.4절): 재생 층 설정(SetModulationRouting이 고친다)과 풀린 대상·값이다.
        bool hasPlaybackModulation = false;
        SoundModulationValue playbackModulation;
        RecordModulation modulation;
        // 신호 send(3.54.4절): 사운드 send와 재생 단위 재정의를 합친 값과 그 버스 칸이다.
        uint32 signalSendCount = 0;
        SignalBusSendValue signalSends[MaxSoundSignalBusSends];
        uint32 signalSendBuses[MaxSoundSignalBusSends] = {};
        uint32 signalOverrideCount = 0;
        PlaySignalBusSend signalOverrides[MaxSoundSignalBusSends];
        // 요청한 시작 위치와 지금 voice가 시작한 위치(원본 frame)다.
        uint32 startFrame = 0;
        uint32 voiceStartFrame = 0;
        // SoundGraph 재생의 seed와 voice가 있는 동안의 인스턴스다(3.57.5·3.57.6절 — 인스턴스는
        // 생성기 clip 칸이 소유한다, voice를 놓으면 null).
        uint64 graphSeed = 0;
        soundgraph::SoundGraphInstance* graphInstance = nullptr;
        // 소리에 거는 효과 체인과 그 생성 번호다(3.72.3절). playsTail은 지금 voice가 꼬리를
        // 내는지, tailCut은 꼬리를 자르는 정지를 보냈는지다.
        SoundEffectChainRef soundEffects;
        uint64 soundEffectSerial = 0;
        bool playsTail = false;
        bool tailCut = false;
        // 원본은 끝나고 효과의 꼬리만 난다. 동시 발음과 voice 경쟁에서 빠진다. tailFadeLevel은
        // 그때의 fader 값이다(뒤의 페이드는 이 값에 대한 비율로 꼬리를 줄인다).
        bool sourceEnded = false;
        float tailFadeLevel = 1.0f;
        // ReplaceGraph로 바꾼 그래프 원본이다(있으면 다음 인스턴스를 이것으로 만든다 — 3.57.10절).
        SoundSourceRef graphReplacement;
        // 중간 출력 감시 묶음이다(3.60b.4절 — voice를 다시 얻으면 새 인스턴스에 건다, 없으면 null).
        SharedPtr<soundgraph::SoundGraphProbeSet> graphProbes;
        // 마지막 교체가 실패했으면 그때 거절한 프로그램이다. 게임 쪽이 결과를 알기 전에 보낸
        // 파라미터의 입력 번호가 이 프로그램의 것이다(3.60b.3절).
        SharedPtr<const soundgraph::SoundGraphProgram> rejectedGraph;
        // 논리 커서(원본 frame — SeekRestart 복귀)와 그 값이 맞는 mix frame이다. cursorRunning이면
        // 묶음마다 실효 pitch로 진행한다(voice가 시작했거나 voice가 없을 때).
        double cursor = 0.0;
        uint64 cursorMixFrame = 0;
        bool cursorRunning = false;
        // 이번 묶음의 들리는 크기 추정 v와 볼륨 가중 우선순위 W다(3.41.1절).
        float estimate = 0.0f;
        float weight = 0.0f;
        // 동시 발음(3.41.2절): 속한 그룹, 감기지 않는 pitch 보정 재생 시간(mix frame — StopOldest),
        // 그룹 scale의 곱, scale을 빼기 전 크기(StopQuietest), 지금 voice가 시작한 mix frame,
        // steal fader(사용자 ramp와 따로)와 그 끝.
        uint32 linkCount = 0;
        ConcurrencyLink links[MaxConcurrencyGroups];
        double playbackTime = 0.0;
        uint64 playbackMixFrame = 0;
        // voice가 실제로 소리를 낸 pitch 보정 누적 시간(mix frame — UE PlaybackTimeNonVirtualized,
        // steal 즉시 예외)이다.
        double voicedTime = 0.0;
        float concurrencyScale = 1.0f;
        float unscaledEstimate = 0.0f;
        uint64 voiceStartMixFrame = 0;
        bool stealing = false;
        DecibelRamp stealFader;
        uint64 stealFadeEnd = 0;
        // 동시 발음 그룹 항목과 소유자다(가상 재생을 실현할 때 다시 평가한다 — 3.41.3절).
        uint64 owner = 0;
        uint32 concurrencyCount = 0;
        SoundConcurrencyEntry concurrency[MaxConcurrencyGroups];
        // 다음 가상 검사 mix frame과 마지막으로 정한 검사 간격(들리지만 실현이 거부되면 간격을
        // 그대로 다시 쓴다 — UE AVL 339–352)이다.
        uint64 virtualCheckFrame = 0;
        uint64 virtualInterval = 0;
        // 가상이 된 mix frame이다(들여다보기 — 3.61.3절).
        uint64 virtualStartFrame = 0;
        // 게임에 마지막으로 알린 가상 여부다(NotifyVirtualization).
        bool notifiedVirtual = false;
        // 끄기·solo 때문에 나가는 크기를 0으로 한다(배정과 상태는 그대로 — 3.61.3절).
        bool silenced = false;
        // 장면 일시정지(3.44.2·3.44.3절): 일시정지됐는지와 걸린 mix frame이다. 일시정지 동안 record
        // 시계 항목(사용자·resume·차폐 ramp, focus·차폐 검사 frame, 재생 시간, voice 없는 커서)은
        // pauseStartMixFrame에서 멈추고, 풀 때 멈춘 길이만큼 민다(그래서 필드는 모두 mix frame
        // 도메인이다).
        // paused는 실효값 scenePaused || manualPaused다(3.58.2절). scenePaused는 scene 전환 때만
        // 정하고(UI 아님), manualPaused는 SetPlaybackPaused·startPaused가 정한다(UI도 멈춤).
        bool paused = false;
        bool scenePaused = false;
        bool manualPaused = false;
        uint64 pauseStartMixFrame = 0;
        // 지금 voice에 paused를 낸 적이 있다(커서가 믹서의 읽지 않은 누적을 본다)와 커서가
        // 마지막으로 반영한 그 누적이다(3.44.6절).
        bool voicePaused = false;
        uint64 cursorUnread = 0;
        // 버스(3.45.7절): 거리를 재는 자리에서의 거리(거리 기반 send — 3.64.5절), 재생 단위 send,
        // 마지막으로 낸 라우팅, 다시 낼지, 거리 기반 send가 있는지, send 초과를 알렸는지다.
        float listenerDistance = 0.0f;
        // voice를 받을 때 정한 기본 버스다(BaseDefault는 그 뒤 voice를 받는 재생부터 — 3.45.2절).
        MixBusRef baseBus;
        bool routeFailureWarned = false;
        uint32 busOverrideCount = 0;
        PlayBusSend busOverrides[audio::MaxVoiceSends];
        audio::AudioVoiceRoute route;
        bool routeDirty = false;
        bool distanceSends = false;
        bool routeWarned = false;
        // 리버브(3.48.3절): 재생 옵션 reverb, 마지막 라우팅에 리버브 send가 있었는지다.
        bool reverb = false;
        bool reverbSend = false;
        // 리버브 존 안팎(UE FActiveSound — AU7h2b): 질의한 위치·영역·설정, Source·지금 볼륨·LPF,
        // 마지막 출발 frame, 리스너와 같은 영역인지(영역 send 판정)다.
        bool interiorQueried = false;
        Vec3d interiorPosition;
        uint64 interiorZone = 0;
        ZoneInteriorSettings interiorSettings;
        bool interiorStarted = false;
        uint64 interiorUpdate = 0;
        float interiorSourceVolume = 1.0f;
        float interiorSourceLowPass = MaxAttenuationFilterFrequency;
        float interiorVolume = 1.0f;
        float interiorLowPass = MaxAttenuationFilterFrequency;
        bool interiorInside = true;
    };

    // 버스 효과 체인의 효과 하나다(AudioBusEffects.cpp — 3.47.6절). 프리셋 키·kind·delay 최대
    // 길이·convolution 생성 값과 IR 스냅숏 주소(3.56.5절)로 같은 열인지 가리고, key 버스 키(0 =
    // 입력이 key)와 쥔 key 칸(없으면 NoBusEntry)을 둔다. convolution 분할 수·지연·출력 방식은
    // 진단(3.56.7절)이다.
    struct BusEffectSlot {
        audio::AudioEffectHandle handle;
        uint64 presetKey = 0;
        audio::AudioEffectKind kind = audio::AudioEffectKind::Eq;
        float maximumDelayMs = 0.0f;
        audio::ConvolutionEffectLayout convolutionLayout;
        const ImpulseResponseData* impulse = nullptr;
        uint32 convolutionPartitions = 0;
        uint32 convolutionLatency = 0;
        audio::ConvolutionOutputMode convolutionOutput = audio::ConvolutionOutputMode::Direct;
        uint64 keyBusKey = 0;
        uint32 keyEntry = NumericLimits<uint32>::Max();
        // key 칸의 참조를 쥐었는지다(사용 버스의 자손 key는 쥐지 않는다 — 자손이 부모 참조를 쥐어
        // 참조 순환이 되므로. 그 자손이 빠지면 key를 푼다).
        bool keyHeld = false;
        bool keyWarned = false;
    };

    // 체인 하나다(칸 0은 기본 체인 BaseEffectChainId, 뒤는 재정의). fade 목표·길이는 plan에 그대로
    // 싣는다. 목표 0인 재정의 체인은 그 목표를 실은 plan(retireSerial)의 채택을 본 묶음의 mix frame
    // + fade frame(retireFrame)이 지나면 뺀다.
    struct BusEffectChainState {
        uint32 id = 0;
        uint32 count = 0;
        BusEffectSlot slots[audio::MaxBusEffects];
        float fadeTarget = 1.0f;
        uint32 fadeFrames = 0;
        uint64 retireSerial = 0;
        uint64 retireFrame = 0;
        bool retireArmed = false;
    };

    // 버스 하나의 효과 상태다(버스 칸과 Master). published는 이 상태가 게시한 plan에 실린 적이
    // 있는지다(처음 적용하는 재정의는 fade 없이 — 3.47.6절).
    struct BusEffectState {
        uint32 chainCount = 0;
        BusEffectChainState chains[audio::MaxBusEffectChains];
        uint32 nextChainId = 2;
        bool autoDisable = true;
        uint32 autoDisableFrames = audio::DefaultAutoDisableFrames;
        uint64 overrideSequence = 0;
        bool published = false;
    };

    // 체인 재정의 테이블 칸이다(키마다 — 버스가 아직 없어도 남는다). chain이 null이면 해제다.
    // settled는 바뀐 뒤 모든 버스가 적용했는지다(해제된 칸은 적용된 뒤에만 다른 키가 다시 쓴다).
    struct BusChainOverride {
        uint64 key = 0;
        BusEffectChainRef chain;
        uint64 serial = 0;
        uint32 fadeFrames = 0;
        uint64 sequence = 0;
        bool settled = false;
    };

    // 프리셋 값 갱신 테이블 칸이다(serial보다 오래된 스냅숏으로 효과를 만들 때 이 값을 쓴다).
    struct PresetUpdate {
        uint64 serial = 0;
        BusEffectValue value;
    };

    // 버스 테이블(AudioBuses.cpp — 3.45.8절)의 칸이다. key 0은 빈 칸이다.
    // 출력 버스 세 볼륨(출력·wet·dry)의 모듈레이터 칸이다(3.53.4절).
    static constexpr uint32 BusModulationTargets = 3;
    static constexpr uint32 BusOutputTarget = 0;
    static constexpr uint32 BusWetTarget = 1;
    static constexpr uint32 BusDryTarget = 2;

    struct BusModulation {
        uint32 counts[BusModulationTargets] = {};
        uint32 entries[BusModulationTargets][MaxDestinationModulators] = {};

        bool Any() const noexcept {
            return counts[BusOutputTarget] != 0 || counts[BusWetTarget] != 0 ||
                   counts[BusDryTarget] != 0;
        }
    };

    struct BusEntry {
        uint64 key = 0;
        // 에셋의 부모 키(0 = 루트)다. 칸 대응(parent)은 Master 키에 따라 바뀔 수 있다.
        uint64 parentKey = 0;
        // 받은 스냅숏 가운데 가장 새 생성 번호와 그 값이다.
        uint64 serial = 0;
        MixBusLinkValue value;
        audio::AudioBusHandle handle;
        // 부모 칸(MasterBusEntry면 Master)과 참조 수(voice 수명·자식 버스)다.
        uint32 parent = NumericLimits<uint32>::Max();
        uint32 refs = 0;
        // plan에서 빠짐(칸은 채택 ACK 뒤 놓는다)·가장 최근 게시 plan에 있음이다.
        bool retiring = false;
        bool inPlan = false;
        bool sentValid = false;
        audio::AudioBusParams sent;
        // 효과(3.47.6절): 상태, 더 새 스냅숏을 받아 기본 체인을 맞춰야 함, 참조가 0인데 효과 꼬리를
        // 기다림(plan·부모 참조 그대로)이다.
        BusEffectState effects;
        bool effectsDirty = false;
        bool draining = false;
        // 출력 버스 모듈레이터 칸(3.53.4절)이다.
        BusModulation modulation;
    };

    // 버스 실행 배수다(키마다 — 버스가 아직 없어도 남는다).
    struct BusModifier {
        uint64 key = 0;
        float volume = 1.0f;
        float wet = 1.0f;
        float dry = 1.0f;
    };

    // 믹서 voice 하나가 쥔 버스 칸이다(놓을 때 참조를 내린다).
    static constexpr uint32 MaxVoiceBusRefs = audio::MaxVoiceSendSlots;

    struct VoiceBusRefs {
        uint32 count = 0;
        uint32 entries[MaxVoiceBusRefs] = {};
    };

    enum class RouteOutcome : uint8 {
        Ready,
        // 기본 버스가 아직 게시한 plan에 없다(voice 시작을 다음 묶음으로 미룬다).
        BusPending
    };

    struct ClipEntry {
        SharedPtr<const SoundPcm> pcm;
        uint32 loopBegin = 0;
        uint32 loopEnd = 0;
        audio::AudioClipId id;
        uint32 users = 0;
        bool registered = false;
        // 스트림 clip(3.40.3절 — 재생마다 하나, 공유하지 않는다): 압축 데이터·청크 공급자·생산자와
        // 서비스 슬롯이다. 디코더가 공급자·데이터를 가리키므로 ResetStream이 디코더부터 놓는다.
        SharedPtr<const SoundStreamData> stream;
        // 상주 데이터는 ResidentAudioChunkSource, sidecar는 CachedAudioChunkSource(3.46.4절)다.
        UniquePtr<audio::AudioChunkSource> chunks;
        UniquePtr<audio::AudioStreamDecoder> decoder;
        uint32 streamSlot = 0;
        bool hasStreamSlot = false;
        // 믹서 해제 뒤 서비스 반납을 기다린다.
        bool draining = false;
        // 신호 버스 원본 clip이면 그 버스 칸이다(3.54.4절 — 재생마다 하나, 공유하지 않는다).
        uint32 signalBus = NoSignalBus;
        // 생성기 원본 clip이다(3.57.11절 — 재생마다 하나, 해제 때 믹서가 돌려준 생성기를 놓는다).
        bool generator = false;
        // SoundGraph 생성기 clip의 인스턴스다(생성기가 소유 — 3.57.18절).
        soundgraph::SoundGraphInstance* graph = nullptr;
        soundgraph::SoundGraphGenerator* graphGenerator = nullptr;
        // 그 인스턴스의 출력 감시 칸이다(3.57.44절 f7a1b — 믹서가 생성기를 돌려준 뒤 함께 놓는다).
        UniquePtr<soundgraph::SoundGraphServices> graphServices;
        // 로그 링에서 이미 센 버린 기록 수(graphLogDropped 증분)와 로그 줄의 재생 id다(f7a2).
        uint64 graphLogDroppedSeen = 0;
        // 이미 센 WaveTable Get 섞지 못한 수(graphWaveTableUnblended 증분 — 3.57.47절 f10e1)다.
        uint64 graphWaveTableUnblendedSeen = 0;
        // 그 Warning을 이 재생에서 이미 냈는가(처음 한 번만 — 계수는 늘 더한다).
        bool graphWaveTableWarned = false;
        uint64 graphPlaybackId = 0;
        // 모듈레이터 칸(graphServices->modulation)마다 잡은 ModulationSystem 칸이다(3.57.44절 f7c —
        // clip 칸을 놓을 때 놓는다).
        uint32 graphModulatorCount = 0;
        uint32 graphModulatorEntries[soundgraph::MaxSoundGraphModulators] = {};
    };

    // 신호 버스 칸(3.54.4절): 키·채널·믹서 handle·참조 수(send voice·원본 clip·follower·수동)·수동
    // 마커.
    struct SignalBusEntry {
        uint64 key = 0;
        uint32 channels = 0;
        // 진단용 에셋이다(모르면 null).
        AssetId asset;
        audio::AudioSignalBusHandle handle;
        uint32 refs = 0;
        bool manual = false;
    };

    struct SignalFollowerEntry {
        audio::AudioSignalFollowerHandle handle;
        uint32 bus = NoSignalBus;
        bool used = false;
    };

    struct ControlScene {
        uint32 epoch = 0;
        // 리스너 리버브 영역(0 = 없음)과 리스너를 받았는지다(받지 않은 scene은 질의하지 않는다 —
        // 3.48.5절, UE는 실제 리스너만).
        uint64 reverbZone = 0;
        bool listenerSet = false;
        // 리스너 안팎 전환(UE FListener — AU7h2b): 적용한 영역·설정, 시작 frame과 값 넷의 끝 frame,
        // 이번 묶음 진행률 넷이다.
        bool interiorStarted = false;
        uint64 interiorZone = 0;
        ZoneInteriorSettings interiorSettings;
        uint64 interiorStart = 0;
        uint64 interiorVolumeEnd = 0;
        uint64 exteriorVolumeEnd = 0;
        uint64 interiorLowPassEnd = 0;
        uint64 exteriorLowPassEnd = 0;
        float interiorVolumeProgress = 1.0f;
        float exteriorVolumeProgress = 1.0f;
        float interiorLowPassProgress = 1.0f;
        float exteriorLowPassProgress = 1.0f;
        AudioListenerPlace listener;
        // 이번 묶음에 리스너나 거리를 재는 자리가 forceUpdateDistance보다 많이 움직였다(가상 재생을
        // 바로 검사 — 3.41.3절).
        bool listenerJumped = false;
        // scene 일시정지와 이번 묶음에 바뀌었는지다(3.44.1절).
        bool paused = false;
        bool pauseChanged = false;
    };

    struct ControlEmitter {
        uint32 generation = 0;
        Vec3d position;
        Quatd rotation = Quatd::Identity();
    };

    struct ReleasingVoice {
        audio::AudioVoiceHandle voice;
        uint32 clip = 0;
    };

    // 재생에서 떼어 낸 voice다(3.41.1절 분리 목록). terminal이 오면 이벤트 없이 놓기 대기로 간다.
    struct DetachedVoice {
        audio::AudioVoiceHandle voice;
        uint32 clip = 0;
        // 떼어 낼 때의 W와 순번(여유 부족 때 끊을 순서)과 지금 정지 fade다.
        float weight = 0.0f;
        uint64 sequence = 0;
        uint32 stopFade = audio::DefaultStopFadeFrames;
        // 떼어 낸 재생의 scene이다(scene 해제가 fade 중 voice도 짧게 끊는다 — 3.41.3절).
        uint32 scene = 0;
        uint32 sceneEpoch = 0;
        // 동시 발음 steal fade를 이 voice에서 마저 한다(재생은 가상이 됐다 — 3.41.2절). 떼어 낼
        // 때의 파라미터에 fader를 곱해 묶음마다 게시하고, 끝나면 믹서 정지 fade다.
        bool fading = false;
        DecibelRamp fader;
        uint64 fadeEnd = 0;
        // 떼어 낼 때의 파라미터(steal fade 게시·일시정지 전환 게시 — 3.44.2절)와 UI 재생이었는지다.
        audio::AudioVoiceParams params;
        bool uiSound = false;
    };

    // 사운드마다 한 번만 내는 Warning의 종류다.
    enum class SoundWarning : uint8 {
        None,
        Ambisonics,
        SpatializerPlugin,
        EffectChannels
    };

    // voice 하나에 건 효과다(3.72.3절). key는 만든 프리셋이다.
    struct VoiceEffectChain {
        uint64 chainKey = 0;
        uint32 count = 0;
        audio::AudioEffectHandle effects[audio::MaxVoiceEffects];
        uint64 presetKeys[audio::MaxVoiceEffects] = {};
    };

    // 소리 효과의 갱신 테이블 칸이다. serial보다 오래된 스냅숏은 이 값을 쓴다.
    struct SoundEffectPresetUpdate {
        uint64 serial = 0;
        SoundEffectValue value;
    };

    struct SoundEffectChainUpdate {
        // 갱신을 부른 때다. 이보다 먼저 만든 재생 스냅숏을 대신한다.
        uint64 serial = 0;
        // 체인의 프리셋 값을 만든 때다. 이보다 나중의 프리셋 갱신이 이긴다.
        uint64 valueSerial = 0;
        SoundEffectChainRef chain;
    };

    // voice 배정 후보다.
    struct VoiceCandidate {
        uint32 slot = 0;
        float weight = 0.0f;
        uint64 sequence = 0;
    };

    // 동시 발음 평가 결과다(3.41.2절).
    enum class ConcurrencyOutcome : uint8 {
        Accepted,
        // 그룹이 받지 않았다(Ended(Concurrency)).
        Rejected,
        // 그룹 테이블이 찼다(Failed).
        TableFull
    };

    // voice 시작 결과다.
    enum class StartOutcome : uint8 {
        Started,
        // 믹서 voice·스트림 슬롯이 없다(다음 묶음에 다시 — 3.41.1절 여유 부족).
        NoRoom,
        // 스트림 슬롯이 없다(좁은 풀·넓은 풀 — 3.50.7절).
        NoStreamSlot,
        NoWideStreamSlot,
        // 기본 버스 plan을 아직 게시하지 못했다(미채택 plan이 둘 — 다음 묶음에 다시, 3.45.8절).
        BusPending,
        // clip 등록 실패 등 시작할 수 없다.
        Failed
    };

    void RetryDeferred() noexcept;
    void ApplyPlay(ControlCommand& command, ControlBatch& batch) noexcept;
    void ApplyStop(const ControlCommand& command, ControlBatch& batch) noexcept;
    void ApplySetParameter(const ControlCommand& command, uint64 now) noexcept;
    void ApplyRemoveScene(const ControlCommand& command, ControlBatch& batch) noexcept;
    void ApplyRemoveEmitter(const ControlCommand& command, ControlBatch& batch) noexcept;
    void ApplySnapshots(const ControlBatch& batch) noexcept;
    // 장면 일시정지(AudioPause.cpp — 3.44절): scene 전환을 재생·분리 voice에 반영한다.
    void UpdatePause(ControlBatch& batch, uint64 now) noexcept;
    // 재생이 쓰는 감쇠다(없으면 nullptr — spatialized 재생은 언제나 있다).
    static const SoundAttenuation* AttenuationOf(const Record& record) noexcept;
    void ApplySetPlaybackAttenuation(ControlCommand& command, uint64 now) noexcept;
    // 재생 페이드(AudioPlaybackFade.cpp — 3.63.7절).
    // 수락한 재생의 시작 페이드를 건다.
    void BeginFadeIn(Record& record, const ControlCommand& command, uint64 now) noexcept;
    // 박자 재생이 frame에 시작한다: 시작 페이드와 fadeInFrames를 그때부터 잰다.
    static void RestartFadesAt(Record& record, uint64 frame) noexcept;
    void ApplyFadePlayback(const ControlCommand& command, ControlBatch& batch, uint64 now) noexcept;
    // 시작 페이드가 끝난 것을 알리고, 끝내기로 한 페이드가 다 된 재생을 끝낸다.
    void UpdateFades(ControlBatch& batch, uint64 now) noexcept;
    // 앞 묶음과 견주어 가상이 됐거나 돌아온 재생을 알린다(한 묶음 안에서 되돌아왔으면 알리지
    // 않는다).
    void NotifyVirtualization(ControlBatch& batch, uint64 now) noexcept;
    // 재생별 일시정지 명령(3.58.2절)이다.
    void ApplySetPlaybackPaused(const ControlCommand& command, ControlBatch& batch,
                                uint64 now) noexcept;
    // 원인 둘을 바꾸고 실효값이 바뀌면 PauseRecord·ResumeRecord를 부른다.
    void SetRecordPause(uint32 slot, bool scenePaused, bool manualPaused, ControlBatch& batch,
                        uint64 now) noexcept;
    void PauseRecord(uint32 slot, ControlBatch& batch, uint64 now) noexcept;
    static void ResumeRecord(Record& record, uint64 now) noexcept;
    // record 시계의 지금이다(일시정지 중이면 걸린 frame).
    static uint64 RecordNow(const Record& record, uint64 now) noexcept {
        return record.paused ? record.pauseStartMixFrame : now;
    }

    // 논리 커서를 진행한다. voiced면 voice가 읽은 frame만(mix 시계 − 읽지 않은 누적 — 3.44.6절),
    // 아니면 record 시계로 진행한다.
    void AdvanceCursor(Record& record, uint64 now, bool voiced) noexcept;
    // voice의 now 시점 읽지 않은 누적 frame이다(게시값이 없으면 0).
    // 읽지 못했으면 false다(값을 모른다 — 커서를 진행하지 않는다).
    bool VoiceUnreadAt(audio::AudioVoiceHandle voice, uint64 now, uint64& unread) const noexcept;
    // 공간 갱신(3.42.8절 — UE 순서: 우선순위 감쇠 → focus → 거리 감쇠 → 공기 흡수). accepting이면
    // UE 수락 때 규칙(focus 계수는 spatialize·focus일 때만, H = 1 — 3.42.5절)이다.
    void UpdateSpatial(Record& record, uint64 now, bool accepting) noexcept;
    // 분류(AudioCategories.cpp — 3.43.2·3.43.6절).
    CategoryValues ComputeCategory(const SoundCategoryChain* chain, uint64 now) noexcept;
    float CategoryDistanceScale(uint64 key, const SoundCategoryProperties& properties,
                                uint64 now) const noexcept;
    void UpdateCategories(uint64 now) noexcept;
    // 모듈레이션 대상(3.53.4절 — AudioModulationTargets.cpp).
    struct ResolvedDestination {
        float baseUnit = 0.0f;
        ControlModulatorList modulators;
    };
    ResolvedDestination ResolveDestination(const Record& record,
                                           audio::ControlDestination destination,
                                           uint64& dropped) const noexcept;
    void AcquireRecordModulation(Record& record) noexcept;
    void ReleaseRecordModulation(Record& record) noexcept;
    bool ComputeRecordModulation(Record& record) noexcept;
    void UpdateModulationTargets() noexcept;
    // 신호 버스(3.54.4절 — AudioSignalBuses.cpp).
    uint32 AcquireSignalBusEntry(const SignalBusTarget& target) noexcept;
    void ReleaseSignalBusEntry(uint32 entry) noexcept;
    uint32 FindSignalBusEntry(uint64 key) const noexcept;
    void ResolveRecordSignalSends(Record& record) noexcept;
    void ReleaseRecordSignalSends(Record& record) noexcept;
    // 공간화(AudioSpatialControl.cpp — 3.55.5절): voice를 받을 때 plugin voice·Soundfield를 정하고
    // (불가하면 사운드마다 한 번 Warning·계수), plugin 공간 파라미터를 만들고, Soundfield decode
    // 회전(청자 × 소스)을 낸다.
    void DecideSpatialization(Record& record) noexcept;
    audio::AudioSpatialParams SpatialParamsFor(Record& record) noexcept;
    Quat SoundfieldRotationFor(const Record& record) const noexcept;
    // 그 사운드에 kind의 Warning을 처음 내면 참이다.
    bool WarnSoundOnce(const SoundPlayable& playable, SoundWarning kind) noexcept;
    void AddSignalSends(const Record& record, audio::AudioVoiceRoute& route,
                        float distance) noexcept;
    Result<uint32> AcquireSignalClip(const SoundPlayable& playable, uint32 startFrame) noexcept;
    void ApplySignalBusCommand(const ControlCommand& command, ControlBatch& batch) noexcept;
    static uint32 AcquireFollowerHook(void* context,
                                      const ControlEnvelopeFollowerValue& follower) noexcept;
    static void UpdateFollowerHook(void* context, uint32 slot,
                                   const ControlEnvelopeFollowerValue& follower) noexcept;
    static void ReleaseFollowerHook(void* context, uint32 slot) noexcept;
    static float FollowerValueHook(void* context, uint32 slot) noexcept;
    void ApplySetModulationRouting(const ControlCommand& command) noexcept;
    float ModulatedEstimateScale(const Record& record) const noexcept;
    void AcquireBusModulation(BusModulation& modulation, const MixBusLinkValue& value) noexcept;
    void ReleaseBusModulation(BusModulation& modulation) noexcept;
    float ModulatedBusGain(const BusModulation& modulation, uint32 target,
                           float linear) const noexcept;
    void ApplySetCategoryDistanceScale(const ControlCommand& command, uint64 now) noexcept;
    // 믹스(AudioMixes.cpp — 3.43.6·3.43.7절).
    uint64 MixFrames(float seconds) const noexcept;
    MixState* FindMix(uint64 key) noexcept;
    void StartMix(MixState& state, uint64 now) noexcept;
    void RetriggerMix(MixState& state, uint64 now) noexcept;
    void PushMixState(const MixSnapshotRef& ref, bool passive, bool retrigger, uint64 now) noexcept;
    void PopMixState(uint64 key, bool passive, uint64 now) noexcept;
    void TryClearMix(MixState& state, uint64 now) noexcept;
    void ApplyMixCommand(const ControlCommand& command, uint64 now) noexcept;
    void ApplyBaseMix(const MixSnapshotRef& mix, uint64 now) noexcept;
    // 믹스·분류 명령인지다(묶음 앞에서 따로 적용한다 — 3.43.8절).
    static bool IsMixCommand(ControlCommandType type) noexcept;
    MixOverride* FindOverride(uint64 mixKey, uint64 categoryKey) noexcept;
    float AdjusterValueOf(uint64 mixKey, uint64 categoryKey, bool pitch,
                          bool interpolated) noexcept;
    void ApplySetMixOverride(const ControlCommand& command, uint64 now) noexcept;
    void ApplyClearMixOverride(const ControlCommand& command, uint64 now) noexcept;
    void UpdateMixes(uint64 now) noexcept;
    void UpdatePassiveMixes(uint64 now) noexcept;
    // 실효 pitch(사용자 × 사운드 × 분류, 자름 — 3.43.2절)와 동시 발음 우선순위(always-play면 +101 —
    // 3.43.4절)다.
    float EffectivePitch(const Record& record, uint64 frame) const noexcept;
    static float ConcurrencyPriorityOf(const Record& record) noexcept;
    // 차폐(3.42.7절): 간격이 된 재생의 질의를 묶음에 싣고, 응답·첫 검사 결과로 목표를 정한다.
    void UpdateOcclusion(ControlBatch& batch, uint64 now) noexcept;
    void ApplySetOcclusion(const ControlCommand& command, uint64 now) noexcept;
    // immediate면 보간 없이 바로 맞춘다(첫 결과·audio.occlusion.disable).
    void ApplyOcclusionResult(Record& record, bool occluded, uint64 now, bool immediate) noexcept;
    float OcclusionFilterAt(const Record& record, uint64 frame) const noexcept;
    void ApplyMasterGain(float gain) noexcept;
    void PublishParams(uint64 now) noexcept;
    void CollectStarted(ControlBatch& batch) noexcept;
    void CollectTerminals(ControlBatch& batch) noexcept;
    void ReclaimVoices() noexcept;
    void ReclaimClips() noexcept;

    // voice 배정(AudioVoiceAllocation.cpp — 3.41.1절).
    void UpdateEstimates(ControlBatch& batch, uint64 now) noexcept;
    void UpdateWeights(uint64 now) noexcept;
    void AssignVoices(ControlBatch& batch, uint64 now) noexcept;
    void HandleSilent(uint32 slot, ControlBatch& batch, uint64 now) noexcept;
    void DropVoice(uint32 slot, ControlBatch& batch, uint64 now) noexcept;
    StartOutcome StartVoice(uint32 slot, uint64 now) noexcept;
    void OnStartFailure(uint32 slot, StartOutcome outcome, ControlBatch& batch) noexcept;
    void DetachVoice(uint32 slot, ControlBatch& batch, uint64 now,
                     uint32 stealFadeFrames = 0) noexcept;
    void ReleaseDeferredVoice(uint32 slot, uint64 now) noexcept;
    // 끊을 정지 voice의 범위다(3.50.7절): 아무 voice, 좁은 풀·넓은 풀 스트림 슬롯을 쥔 voice.
    enum class StreamPool : uint8 {
        Any,
        Narrow,
        Wide
    };

    bool CutStoppingVoice(StreamPool streamPool) noexcept;
    void EndVoiceless(uint32 slot, PlaybackEndReason reason, ControlBatch& batch) noexcept;
    // shortSound면 짧은 one-shot 판정(UE SoundIsAudible — AD 6355–6380)이다: PlayWhenSilent는
    // 허용값과 상관없이, focus 거리 배수(에셋·전역)가 1이 아니면 늘 들린다. 아니면 가상화
    // 판정(focus Distance 배수로 나눔)이다.
    bool IsAudible(const Record& record, bool shortSound = false) const noexcept;

    // 동시 발음(AudioConcurrency.cpp — 3.41.2절).
    ConcurrencyOutcome EvaluateConcurrency(uint32 slot, ControlBatch& batch, uint64 now,
                                           bool realization) noexcept;

    // 가상화(AudioVirtualization.cpp — 3.41.3절).
    bool IsVirtualizable(const Record& record) const noexcept;
    // voice를 놓고(steal이면 stealFadeFrames 동안 분리 fade) 그룹에서 빼고 가상으로 둔다.
    void Virtualize(uint32 slot, ControlBatch& batch, uint64 now,
                    uint32 stealFadeFrames = 0) noexcept;
    // 상태를 Virtual로 바꾸고 첫 검사를 정한다(voice·그룹은 이미 정리됐다).
    void EnterVirtual(uint32 slot, uint64 now) noexcept;
    void UpdateVirtualization(ControlBatch& batch, uint64 now) noexcept;
    // 가상 재생을 voice 후보(Voiceless)로 돌린다(공간 값·크기 추정을 지금으로).
    void Realize(Record& record, uint64 now) noexcept;
    float UnscaledEstimate(const Record& record, uint64 now) const noexcept;
    uint64 VirtualCheckDelay(const Record& record) const noexcept;
    uint32 FindConcurrencyGroup(ConcurrencyMode mode, uint64 owner, uint64 key) const noexcept;
    void GatherGroupMembers(uint32 group, uint32 except) noexcept;
    bool CanPlayInGroup(uint32 group, uint32 slot, bool realization, uint64 now,
                        uint32& victim) noexcept;
    void JoinConcurrencyGroup(uint32 slot, uint32 group, uint64 now) noexcept;
    void LeaveConcurrencyGroups(uint32 slot, uint64 now) noexcept;
    void StealPlayback(uint32 slot, bool evict, ControlBatch& batch, uint64 now) noexcept;
    void UpdateConcurrency(ControlBatch& batch, uint64 now) noexcept;
    void CullConcurrencyGroup(uint32 group, ControlBatch& batch, uint64 now) noexcept;
    void RankConcurrencyGroup(uint32 group, uint64 now) noexcept;
    double ListenerDistanceSquared(const Record& record) const noexcept;
    // 재생의 지금 자리다(emitter 재생이면 emitter의 것 — NonSpatial이면 뜻이 없다). rotation은
    // null이면 쓰지 않는다.
    Vec3d SourcePositionOf(const Record& record, Quatd* rotation = nullptr) const noexcept;
    uint32 SecondsToMixFrames(double seconds) const noexcept;
    bool ConcurrencyRamping(const Record& record, uint64 now) const noexcept;

    // 버스(AudioBuses.cpp — 3.45.7·3.45.8절).
    static constexpr uint32 NoBusEntry = NumericLimits<uint32>::Max();
    static constexpr uint32 MasterBusEntry = NumericLimits<uint32>::Max() - 1;
    static constexpr uint32 MaxBusModifiers = AudioBusModifierCapacity;
    static constexpr uint32 MaxLoggedBusFallbacks = 64;
    uint32 FindBusEntry(uint64 key) const noexcept;
    audio::AudioBusHandle BusHandleOf(uint32 entry) const noexcept;
    bool IsBusLive(uint32 entry) const noexcept;
    void RetainBus(uint32 entry) noexcept;
    void ReleaseBusRef(uint32 entry) noexcept;
    void RetireBus(uint32 entry) noexcept;
    bool BusHasAncestor(uint32 entry, uint32 ancestor) const noexcept;
    void LogBusFallback(uint64 key) noexcept;
    // 사슬을 등록하고 그 버스 칸(Master면 MasterBusEntry)을 돌려준다. 칸이 모자라면 fallback을
    // 켜고 가장 가까운 등록 조상을 돌려준다.
    uint32 RegisterBus(const MixBusRef& ref, bool& fallback) noexcept;
    audio::AudioBusParams BusParamsFor(const MixBusLinkValue& value,
                                       const BusModulation& modulation) const noexcept;
    MixBusLinkValue MasterBusValue() const noexcept;
    bool PublishPlan() noexcept;
    void ApplyBusSettings(const ControlBatch& batch) noexcept;
    // 재생의 라우팅을 만든다(entries는 send마다 버스 칸). 아직 plan에 없는 send는 빼고 pending을
    // 켠다.
    // resolveBase면 기본 버스를 지금 설정으로 다시 정한다(voice를 받을 때).
    RouteOutcome BuildRoute(Record& record, audio::AudioVoiceRoute& route, uint32* entries,
                            bool& pending, bool resolveBase) noexcept;
    void WarnRouteFailure(Record& record) noexcept;
    bool AddVoiceBusRefs(uint32 voiceIndex, const audio::AudioVoiceRoute& route,
                         const uint32* entries) noexcept;
    void ReleaseVoiceBusRefs(uint32 voiceIndex) noexcept;
    void ApplySetBusSend(const ControlCommand& command) noexcept;
    // SoundGraph 파라미터(3.57.6절 — AudioSoundGraph.cpp): 캐시에 두고 voice가 있으면 인스턴스에
    // 바로 쓴다. ApplyGraphStart는 voice를 받은 재생의 인스턴스에 StartTime과 캐시를 적용한다.
    void ApplySetGraphParameter(const ControlCommand& command) noexcept;
    void ApplyGraphStart(Record& record) noexcept;
    void PruneGraphCaches() noexcept;
    // 소유자를 record의 clip 칸에 쥔다(같은 내용이면 이미 쥔 것을 돌려준다). 재생마다
    // MaxGraphValueHolds를 넘으면 null(재생마다 한 번 Warning·graphParameterDropped)이다.
    SharedPtr<const soundgraph::SoundGraphParameterValue>
    HoldGraphValue(Record& record,
                   const SharedPtr<const soundgraph::SoundGraphParameterValue>& holder) noexcept;
    void ReleaseGraphValueHolds(uint32 clip) noexcept;
    // SoundGraphClipStreamingHost(3.60.4a절): sidecar clip의 청크를 캐시에서 받는다.
    Result<UniquePtr<audio::AudioChunkSource>>
    OpenClipChunks(Allocator& allocator,
                   const SharedPtr<const SoundStreamData>& data) noexcept override;
    audio::AudioStreamService* ClipStreamService() noexcept override;
    soundgraph::SoundGraphClipStreamCounters& ClipStreamCounters() noexcept override;
    // 스트림 재생 실패가 늘었으면 Warning을 남긴다(AudioRT는 로그를 쓰지 않는다).
    void ReportGraphStreamFailures() noexcept;
    // 압축 clip의 디코더를 인스턴스에 준비한다(3.57.34절 — 실패는
    // Warning·graphClipUnsupported). value는 Clip·Clip 배열 값이다(그 밖 타입은 아무것도 하지
    // 않는다).
    void PrepareGraphClips(soundgraph::SoundGraphInstance& instance,
                           const soundgraph::SoundValue& value) noexcept;
    void PrepareGraphProgramClips(soundgraph::SoundGraphInstance& instance) noexcept;
    // 교체를 건다. 결과(페이드 끝이나 실패)는 FillGraphReplacements가 묶음에 싣는다.
    void ApplyReplaceGraph(const ControlCommand& command) noexcept;
    // 새 인스턴스를 만들어 내놓는다. 실패하면 앞 그래프가 그대로 돌고 거짓이다.
    bool TryReplaceGraph(Record& record, const ControlCommand& command,
                         soundgraph::SoundGraphGeneratorFactory& graph,
                         const soundgraph::SoundGraphProgram& from) noexcept;
    void FillGraphReplacements(ControlBatch& batch) noexcept;
    void ApplySetGraphProbes(const ControlCommand& command) noexcept;
    // record가 지금 쓰는 프로그램이다(마지막 교체나 처음 사운드 — 그래프가 아니면 null).
    SharedPtr<const soundgraph::SoundGraphProgram>
    GraphProgramOf(const Record& record) const noexcept;
    // 캐시의 입력 번호를 옛 프로그램 이름으로 새 프로그램에서 다시 찾는다(같은 이름·타입만 남기고
    // trigger는 버린다).
    void RemapGraphCache(const Record& record, const soundgraph::SoundGraphProgram& from,
                         const soundgraph::SoundGraphProgram& to) noexcept;
    // SoundGraph 출력 감시(3.57.44절 f7a1b — AudioSoundGraph.cpp): 명령 적용, 재생 인스턴스 칸
    // 켜기(감시를 걸 때·voice를 받을 때·교체 뒤), 교체 때 이름·형식으로 다시 찾기, 묶음 채우기.
    void ApplyGraphWatchCommand(const ControlCommand& command) noexcept;
    void BindGraphWatches(const Record& record, soundgraph::SoundGraphServices& services,
                          const soundgraph::SoundGraphProgram& program, bool freshCells) noexcept;
    // 거절된 교체의 program으로 켠 감시 칸을 끈다(program은 주소만 비교한다 — 이미 놓였을 수 있다).
    void ReleaseGraphWatchCells(const Record& record,
                                const soundgraph::SoundGraphProgram* program) noexcept;
    // RemapGraphWatches가 옮기거나 끝낸 감시를 되돌린다.
    void RestoreGraphWatches(const Record& record) noexcept;
    void RemapGraphWatches(const Record& record, const soundgraph::SoundGraphProgram& from,
                           const soundgraph::SoundGraphProgram& to) noexcept;
    void FillGraphWatches(ControlBatch& batch) noexcept;
    // Debug Log 링을 비워 로그로 쓴다(3.57.44절 f7a2 — 묶음마다·clip 칸을 놓기 직전).
    void DrainGraphLogs(ClipEntry& entry) noexcept;
    // SoundGraph 모듈레이터(3.57.44절 f7c — AudioSoundGraph.cpp): 재생 스냅숏의 테이블로 칸을
    // 만들고 ModulationSystem 칸을 잡는다(테이블이 없으면 null), 잡은 칸을 놓는다, 묶음마다 값을
    // 쓴다.
    Result<SharedPtr<soundgraph::SoundGraphModulation>>
    AcquireGraphModulation(const SoundPlayable& playable,
                           uint32 (&entries)[soundgraph::MaxSoundGraphModulators],
                           uint32& count) noexcept;
    void ReleaseGraphModulators(const uint32* entries, uint32 count) noexcept;
    void UpdateGraphModulation() noexcept;
    // SoundGraph 신호 버스 patch(3.57.44절 f7d — AudioGraphSignalBuses.cpp): 장치 고리를 만든다,
    // 떼어 낸다(종료), 재생 스냅숏의 버스 테이블로 patcher를 만든다(테이블이 없으면 null), 버스 칸
    // 참조·링·믹서 patch를 잡는다, 놓는다(링은 믹서가 알린 frame 뒤 놓는 목록), 묶음마다 놓을 링을
    // 놓는다, 계수를 채운다.
    // 그래프 BeatClock 노드가 읽는 장치 시계 테이블에 스케줄러 시계를 낸다(3.57.44절 f7e — 박자
    // 묶음 앞 명령 적용 뒤와 묶음 끝).
    void PublishGraphBeatClocks() noexcept;
    Result<void> InitializeGraphPatches() noexcept;
    void DetachGraphPatches() noexcept;
    Result<SharedPtr<soundgraph::SoundGraphSignalPatcher>>
    MakeGraphPatcher(const SoundPlayable& playable) noexcept;
    Result<audio::AudioSignalPatchRing*>
    AcquireGraphPatch(const SignalBusTarget& target, audio::AudioSignalPatchDirection direction,
                      uint32 channels) noexcept;
    void ReleaseGraphPatch(audio::AudioSignalPatchRing* ring) noexcept;
    void CollectGraphPatches() noexcept;
    struct SignalPatchRef;
    // 버스 칸과 믹서 patch를 잡는다. 실패하면 patch는 그대로다. 오류: 칸 부족 CapacityExceeded.
    Result<void> OpenSignalPatch(const SignalBusTarget& target,
                                 audio::AudioSignalPatchDirection direction,
                                 audio::AudioSignalPatchRing* ring, SignalPatchRef& patch) noexcept;
    // 잡은 것을 놓고 링을 놓아도 되는 mix frame을 준다.
    uint64 CloseSignalPatch(SignalPatchRef& patch) noexcept;
    // 게임 스레드의 신호 버스·최종 출력 듣기다(3.60c.6·3.61.5절 — SignalBusListener.cpp).
    void ApplyListen(const ControlCommand& command) noexcept;
    // 믹서 출력의 patch를 잡는다. 놓기는 CloseSignalPatch다. 오류: 칸 부족 CapacityExceeded.
    Result<void> OpenOutputPatch(audio::AudioSignalPatchRing* ring, SignalPatchRef& patch) noexcept;
    // 게임이 놓은 듣기를 정리한다(묶음마다).
    void CollectSignalListeners() noexcept;
    void FillGraphPatchStats(AudioControlStats& stats) const noexcept;
    // SoundGraph Wave Writer(3.57.44절 f7f — AudioGraphWaveWriters.cpp): 떼어 내고 열린 파일을
    // 닫는다(종료), 쓰기 칸을 잡는다·놓는다(놓은 칸은 다음 묶음에 남은 표본을 쓰고 지운다),
    // 묶음마다 사건·표본을 파일에 쓴다, 계수를 채운다.
    void DetachGraphWaveWriters() noexcept;
    Result<soundgraph::SoundGraphWaveWriterLink*>
    AcquireGraphWaveWriter(uint32 channels, uint32 sampleRate) noexcept;
    void ReleaseGraphWaveWriter(soundgraph::SoundGraphWaveWriterLink* link) noexcept;
    void CollectGraphWaveWriters() noexcept;
    void FillGraphWaveStats(AudioControlStats& stats) const noexcept;
    void UpdateBuses() noexcept;
    void PublishRoutes() noexcept;

    // 소리마다 거는 효과(AudioVoiceEffects.cpp — 3.72.3절).
    static constexpr uint32 MaxSoundEffectUpdates = 128;
    // 재생의 체인으로 voice의 효과를 만든다. 체인이 없거나 걸 수 없으면 빈 값이다(소리는 난다).
    audio::AudioVoiceEffects AcquireVoiceEffects(const Record& record) noexcept;
    // voice를 놓은 뒤(또는 Play를 준비하지 못했을 때) 그 효과를 놓는다.
    void ReleaseVoiceEffects(uint32 voice) noexcept;
    const SoundEffectValue& SoundEffectValueFor(const SoundEffectValue& value,
                                                uint64 serial) const noexcept;
    void ApplyUpdateSoundEffectPreset(const ControlCommand& command) noexcept;
    void ApplyUpdateSoundEffectChain(const ControlCommand& command) noexcept;
    void WarnSoundEffectTableFull() noexcept;
    // 원본이 끝나고 꼬리만 나는 재생을 찾아 동시 발음에서 뺀다.
    void CollectSourceEnded(uint64 now) noexcept;
    // 꼬리가 voice 여유의 절반을 넘으면 작은 것부터 자른다.
    void TrimTails() noexcept;
    void CutTail(Record& record) noexcept;

    // 버스 효과(AudioBusEffects.cpp — 3.47.6절).
    static constexpr uint32 BaseEffectChainId = 1;
    static constexpr uint32 MaxBusChainOverrides = 64;
    static constexpr uint32 MaxPresetUpdates = 128;
    BusEffectState& EffectsOf(uint32 entry) noexcept;
    uint64 BusKeyOf(uint32 entry) const noexcept;
    static bool HasBusEffects(const BusEffectState& state) noexcept;
    static void SetChainTarget(BusEffectChainState& chain, float target, uint32 frames) noexcept;
    static void EnsureBaseChain(BusEffectState& state) noexcept;
    static bool SameEffectRow(const BusEffectSlot& slot, const BusEffectValue& value) noexcept;
    uint32 AutoDisableFramesFor(float seconds) const noexcept;
    // 값 소스(snapshot serial)보다 새 프리셋 갱신이 있으면 그 값이다.
    const BusEffectValue& EffectValueFor(const BusEffectValue& value, uint64 serial) const noexcept;
    // 장치 값(리버브 quad CVar)을 덮은 효과 값이다.
    audio::AudioEffectParams EffectParamsOf(const BusEffectValue& value) const noexcept;
    // value의 효과를 만들어 믹서 칸에 두고 slot의 열 정보(kind·delay·convolution 값·진단)를 채운다
    // (handle·presetKey·key는 호출자가 둔다). Convolution은 공유 분할 캐시를 쓴다(3.56.5절).
    Result<audio::AudioEffectHandle> CreateBusEffect(const BusEffectValue& value,
                                                     BusEffectSlot& slot) noexcept;
    // IR 스냅숏·분할 크기·mix rate의 분할 스펙트럼이다(캐시 — 살아 있는 효과가 쥔 것을 다시 쓴다,
    // 없으면 만들고 생성 시간을 통계에 둔다).
    Result<SharedPtr<const audio::PartitionedImpulse>>
    AcquirePartitionedImpulse(const ImpulseResponseRef& impulse, uint32 partitionFrames) noexcept;
    // slot의 convolution 통계 몫을 뺀다(놓기·교체).
    void ForgetSlotConvolution(BusEffectSlot& slot) noexcept;
    // 캐시의 죽은 항목을 지우고 공유 분할 메모리를 통계에 둔다.
    void RefreshConvolutionStats() noexcept;
    // state 체인의 첫 convolution 효과를 sample에 싣는다(진단).
    static void DescribeConvolutionOf(const BusEffectState& state,
                                      AudioBusMeterSample& sample) noexcept;
    static uint32 CountEffects(const BusEffectState& state) noexcept;
    // 신호 버스 칸의 소리를 읽는 수다(진단 — AudioSignalBusMeterSample::readers).
    uint32 CountSignalBusReaders(uint32 bus) const noexcept;
    void WarnEffectCreateFailure(const BusEffectValue& value, ErrorCode error) noexcept;
    void BuildEffectChain(BusEffectChainState& chain, const BusEffectChainValue& value,
                          uint64 serial) noexcept;
    void SetEffectKey(BusEffectSlot& slot, uint64 keyBusKey) noexcept;
    void ReleaseEffectSlot(BusEffectSlot& slot) noexcept;
    void ReleaseEffectChain(BusEffectChainState& chain) noexcept;
    void ReleaseBusEffects(BusEffectState& state) noexcept;
    void SyncBaseEffects(uint32 entry) noexcept;
    void ApplyChainOverrideTo(uint32 entry) noexcept;
    void ResolveEffectKeys(uint32 entry) noexcept;
    // 지금 key로 쓰이는 서로 다른 버스 칸 수다(plan당 audio::MaxKeyBuses — 3.47.6절).
    uint32 CountKeyBuses() noexcept;
    bool IsKeyBus(uint32 entry) const noexcept;
    // 부모 이동 뒤 key 참조를 다시 맞춘다(자손이 된 key는 놓고, 자손이 아니게 된 key는 쥔다 —
    // 쥐기를 먼저 한다).
    void RebalanceEffectKeys() noexcept;
    // plan이 계약 위반으로 거부됐을 때 모든 key를 풀고 이 장치의 key 버스를 끈다(회복 — 원인 로그).
    bool DisableEffectKeys() noexcept;
    // 빠지는 버스를 key로 쓰던 효과의 key를 푼다(쥐지 않은 자손 key — 다시 등록되면 다시 푼다).
    void DropEffectKeysOn(uint32 entry) noexcept;
    // 처리 순서 간선(자식 → 부모, key 버스 → 그 key를 쓰는 버스)을 따라 from에서 to에 닿는지다.
    // user가 key를 쓰면 ProcessingPathExists(user, key)일 때, entry를 parent 밑으로 옮기면
    // ProcessingPathExists(parent, entry)일 때 순환이다(조상·자기 자신 포함).
    bool ProcessingPathExists(uint32 from, uint32 to) noexcept;
    // 기본 체인 맞추기·재정의 적용·key 풀기다(PublishPlan 앞 — 바뀐 것이 있을 때만).
    void SyncBusEffects() noexcept;
    audio::AudioBusEffects EffectsLinkOf(const BusEffectState& state) const noexcept;
    void MarkEffectsPublished(BusEffectState& state, uint64 serial) noexcept;
    void RetireFadedChains(BusEffectState& state) noexcept;
    void ReleasePendingEffects() noexcept;
    void ApplyBusEffectChainOverride(const ControlCommand& command) noexcept;
    void ApplyUpdateBusEffectPreset(const ControlCommand& command) noexcept;
    void UpdatePresetTable(uint64 serial, const BusEffectValue& value) noexcept;

    // 장치 리버브(AudioReverb.cpp — 3.48.3절). ReverbReturn 자동 비활성 시간, bypass 지연(early
    // 기한, late는 lateDelay + decayTime × 배수), 리버브를 늘 켜는 채널 수다.
    static constexpr float ReverbReturnAutoDisableSeconds = 0.5f;
    static constexpr float ReverbEarlyBypassHoldSeconds = 0.4f;
    static constexpr float ReverbLateBypassHoldSeconds = 0.5f;
    static constexpr uint32 MaxReverbStereoChannels = 2;
    Result<void> RegisterReverbReturn() noexcept;
    // ReverbReturn에서 지금 fade 목표가 1인 가장 새 체인의 효과다(종류 전환 중에는 새 체인 —
    // 3.56.6절). 없으면 null·빈 handle이다.
    const BusEffectSlot* ActiveReverbSlot() const noexcept;
    audio::AudioEffectHandle ReverbEffectHandle() const noexcept;
    // ReverbReturn 체인들의 효과 수다(엔진 효과라 liveEffects에서 뺀다).
    uint32 ReverbEffectCount() const noexcept;
    // 지금 종류·IR·분할 크기의 끝값 효과 하나로 된 체인이다(종류 전환 재정의 — 실패하면 null).
    BusEffectChainRef MakeReverbChain() noexcept;
    void ApplyReverbTarget(const ReverbSettingsValue& next, uint64 now) noexcept;
    // 리버브 영역(AudioReverbZones.cpp — 3.48.5절).
    struct ControlReverbZone {
        uint64 id = 0;
        uint32 scene = 0;
        uint32 sceneEpoch = 0;
        VolumeShape shape;
        ReverbZoneRef value;
        // 이번 묶음에 값이 바뀌었다. 안의 재생이 라우팅을 다시 낸 뒤 지운다.
        bool valueChanged = false;
    };

    const ControlReverbZone* FindReverbZone(uint64 id) const noexcept;
    void SortReverbZones() noexcept;
    // 묶음의 영역 밖 설정(엔진 값과 scene마다의 값)이 지금과 같은가다.
    bool HasSameInteriorDefaults(const ControlBatch& batch) const noexcept;
    void ApplyReverbZoneUpdates(const ControlBatch& batch) noexcept;
    void RemoveReverbZonesOf(uint32 scene, uint32 epoch) noexcept;
    uint64 QueryReverbZone(uint32 scene, const Vec3d& point, uint64 current) const noexcept;
    void SetZoneChainOverride(uint64 busKey, const BusEffectChainRef& chain,
                              float seconds) noexcept;
    void UpdateReverbZones(uint64 now) noexcept;
    // 진단(AudioDiagnostics.cpp — 3.49절).
    void ApplyStartCapture(const ControlCommand& command, ControlBatch& batch) noexcept;
    void ApplyStopCapture() noexcept;
    void FillDiagnostics(ControlBatch& batch) noexcept;
    // 들여다보기(AudioInspection.cpp — 3.61.3절).
    void ApplyAudition(const ControlBatch& batch) noexcept;
    static PlaybackActivity ActivityOf(const Record& record) noexcept;
    void FillInspection(ControlBatch& batch, uint64 now) noexcept;
    void ApplyListenerInterior(ControlScene& scene, const ZoneInteriorSettings& settings,
                               uint64 now) noexcept;
    void UpdateInterior(uint64 now) noexcept;
    // scene의 기본값이다(3.63.11절 AU11e). 받지 않은 scene이면 엔진 기본값이다.
    const SceneReverbDefaults* FindSceneDefaults(uint32 scene) const noexcept;
    const ReverbSettingsValue& DefaultReverbOf(uint32 scene) const noexcept;
    const ZoneInteriorSettings& DefaultInteriorOf(uint32 scene) const noexcept;
    void UpdateReverb(uint64 now) noexcept;
    // distanceDependent는 거리 방법이라 묶음마다 다시 볼지다(양이 0이어도).
    float ReverbSendLevelFor(const Record& record, bool& distanceDependent) const noexcept;
    static audio::ReverbEffectParams InterpolateReverb(const audio::ReverbEffectParams& start,
                                                       const audio::ReverbEffectParams& end,
                                                       float t) noexcept;
    static audio::ReverbEffectParams ClampReverb(audio::ReverbEffectParams value) noexcept;

    Record* FindRecord(PlaybackHandle handle) noexcept;
    audio::AudioVoiceParams ParamsFor(const Record& record, uint64 frame) const noexcept;
    // startNow는 스트림 clip의 SkipToNow다(상주 clip은 무시 — 3.46.11절).
    // 생성기 원본 clip이다(팩토리로 재생마다 생성기를 만든다 — 3.57.11절).
    Result<uint32> AcquireGeneratorClip(const SoundPlayable& playable,
                                        const Record& record) noexcept;
    Result<uint32> AcquireClip(const SoundPlayable& playable, const Record& record,
                               uint32 startFrame, bool startNow, bool& slotRejected) noexcept;
    Result<uint32> AcquireStreamClip(const SoundPlayable& playable, uint32 startFrame,
                                     bool startNow, bool& slotRejected) noexcept;
    static void ResetStream(ClipEntry& entry) noexcept;
    void ReleaseClipUser(uint32 clip) noexcept;
    // tail은 효과의 꼬리를 남길지다(3.72.2절 — 체인이 없으면 같다).
    void RequestStop(Record& record, uint32 fadeFrames, PlaybackEndReason reason,
                     audio::AudioStopTail tail = audio::AudioStopTail::Cut) noexcept;
    bool TrySubmitPlay(uint32 slot) noexcept;
    // voice를 받지 못한 재생의 자막을 띄우라고 알린다(3.59.3절 — 시작했거나 일시정지면 아무 일도
    // 하지 않는다).
    void NoteSubtitles(uint32 slot, ControlBatch& batch) noexcept;
    static void Emit(ControlBatch& batch, PlaybackHandle handle, PlaybackEventKind kind,
                     PlaybackEndReason reason, uint64 mixFrame) noexcept;

    Allocator& allocator_;
    audio::AudioOutputDevice& device_;
    audio::AudioMixer& mixer_;
    audio::AudioStreamService* streams_ = nullptr;
    const audio::AudioDecoderTable* decoders_ = nullptr;
    SharedPtr<AudioChunkCache> chunkCache_;
    // 그래프 Clip Player의 스트림 재생 누계(AudioRT가 더한다)와 마지막으로 알린 실패 수다.
    soundgraph::SoundGraphClipStreamCounters graphStreamCounters_;
    uint64 reportedGraphStreamFailures_ = 0;
    // 그래프 Send·Receive 채널 테이블이다(3.57.44절 f7b — 인스턴스도 쥐어 테이블이 인스턴스보다
    // 오래 산다).
    SharedPtr<GraphTransmitTable> graphTransmit_;
    uint32 maxActiveVoices_ = 0;
    // 지금 실효 상한이다(묶음의 voiceLimit — maxActiveVoices_ 이하, 3.50.9절).
    uint32 activeVoiceLimit_ = 0;
    // 게임 재생 슬롯과 같은 색인이다(MaxPlaybacks).
    Array<Record> records_;
    // voice 색인 → 재생 슬롯 + 1(0 = 없음 — 분리 voice도 0이다).
    Array<uint32> voiceOwners_;
    Array<ClipEntry> clips_;
    // SoundGraph 재생마다 마지막 파라미터 값·보내지 못한 trigger 수다(3.57.6절 — voice를 받을 때·
    // Restart 뒤 다시 적용, 끝난 재생은 PruneGraphCaches가 지운다).
    struct GraphCachedValue {
        uint32 input = 0;
        soundgraph::SoundValue value;
        // Clip·String·배열 값의 소유자다(value는 그 안 주소).
        SharedPtr<const soundgraph::SoundGraphParameterValue> holder;
        bool hasValue = false;
        uint32 pendingTriggers = 0;
    };

    struct GraphParameterCache {
        explicit GraphParameterCache(Allocator& allocator) noexcept : values(allocator) {
        }

        PlaybackHandle handle;
        Array<GraphCachedValue> values;
    };

    Array<GraphParameterCache> graphCaches_;

    // SoundGraph 출력 감시다(3.57.44절 f7a1b). services·program은 묶은 감시 칸 묶음과 그 칸을 켠
    // 프로그램(voice가 없으면 null)이고 triggersSeen은 그 칸에서 이미 돌려준 trigger 누계다.
    // ended면 다음 묶음에 끝을 알리고 지운다.
    struct GraphWatch {
        PlaybackHandle handle;
        GraphOutputWatch watch;
        uint32 output = 0;
        // 마지막 교체 앞의 출력 번호다. 교체가 거절되면 되돌린다(없으면 NoSoundSlot).
        uint32 previousOutput = soundgraph::NoSoundSlot;
        uint64 triggersSeen = 0;
        const soundgraph::SoundGraphServices* services = nullptr;
        const soundgraph::SoundGraphProgram* program = nullptr;
        bool ended = false;
    };

    void BindGraphWatch(GraphWatch& watch, soundgraph::SoundGraphServices& services,
                        const soundgraph::SoundGraphProgram& program, bool freshCells) noexcept;
    Array<GraphWatch> graphWatches_;
    // 끝나지 않은 그래프 교체다(kept가 있으면 이미 실패했다).
    Array<GraphReplaceRecord> graphReplacing_;

    // 재생 clip 칸이 쥔 파라미터 값 소유자다(노드 상태가 주소를 블록 너머로 쥘 수 있어 칸이 끝날
    // 때까지 — 3.57.31절).
    struct GraphValueHold {
        uint32 clip = 0;
        SharedPtr<const soundgraph::SoundGraphParameterValue> value;
    };

    Array<GraphValueHold> graphValueHolds_;
    // 엔진 seed 흐름이다(재생마다 하나씩 — 3.57.5절).
    uint64 graphSeedCounter_ = 0;
    // audio.graph.* 설정과 seed 흐름이 시작한 값이다.
    GraphSettings graph_;
    uint64 graphSeedBase_ = 0;
    Array<ControlScene> scenes_;
    // 박자 시계 스케줄러(3.52절 AU10a2)다.
    engine_audio_detail::BeatScheduler beats_;
    // 모듈레이션 상태(3.53절 AU10b3)다.
    engine_audio_detail::ModulationSystem modulation_;
    // 신호 버스 칸·follower 칸과 칸이 없어 뺀 수(3.54.4절)다.
    Array<SignalBusEntry> signalBuses_;
    Array<SignalFollowerEntry> signalFollowers_;
    uint64 signalBusDropped_ = 0;
    uint64 signalBusChannelMismatches_ = 0;
    // 믹서의 신호 버스 patch 하나와 그 버스 칸 참조다. 출력 patch는 버스가 없다.
    struct SignalPatchRef {
        audio::AudioSignalPatchHandle patch;
        uint32 bus = NoSignalBus;

        bool IsOpen() const noexcept {
            return patch.IsValid();
        }
    };

    // 게임 스레드의 듣기 하나다(3.60c.6절). 게임이 놓으면 patch를 놓고, freeAfter 뒤에 링을 놓는다.
    struct SignalListenerEntry {
        SharedPtr<engine_audio_detail::SignalBusListening> listening;
        SignalPatchRef patch;
        uint64 freeAfter = 0;
    };

    Array<SignalListenerEntry> signalListeners_;
    // 그래프 신호 버스 링 장부(3.57.44절 f7d): 링·믹서 patch·버스 칸 참조, 산 마커, 놓은 링을
    // 놓아도 되는 완료 mix frame이다. 놓은 링의 계수는 누계로 옮기고, patch를 못 잡은 수도 센다.
    struct GraphPatchEntry {
        UniquePtr<audio::AudioSignalPatchRing> ring;
        SignalPatchRef patch;
        uint64 freeAfter = 0;
        bool live = false;
        // 버스를 읽는 patch다(거짓이면 쓴다).
        bool reads = false;
    };

    SharedPtr<GraphSignalHub> graphSignalHub_;
    // 그래프 BeatClock 노드가 읽는 장치 시계 테이블이다(3.57.44절 f7e — 인스턴스도 쥔다).
    SharedPtr<soundgraph::SoundGraphBeatClocks> graphBeatClocks_;
    Array<GraphPatchEntry> graphPatches_;
    // 그래프 Wave Writer 장부(3.57.44절 f7f): 칸마다 표본 링·사건 링(link)·파일·채널·rate·꺼낸
    // frame 누계·놓은 마커·실패 Warning 마커다. prefix 번호 캐시(대문자 무시)·저장 폴더·꺼낼 때
    // 쓰는 scratch·계수가 뒤따른다.
    struct GraphWaveEntry {
        UniquePtr<audio::AudioSignalPatchRing> ring;
        UniquePtr<soundgraph::SoundGraphWaveWriterLink> link;
        UniquePtr<audio::WavFloatFileWriter> file;
        uint32 channels = 0;
        uint32 sampleRate = 0;
        uint64 framesRead = 0;
        bool released = false;
        bool warned = false;
    };

    struct GraphWaveCounter {
        explicit GraphWaveCounter(Allocator& allocator) noexcept : prefix(allocator) {
        }

        String prefix;
        uint32 next = 1;
    };

    void DrainGraphWave(GraphWaveEntry& entry, uint64 frames) noexcept;
    void ApplyGraphWaveEvent(GraphWaveEntry& entry,
                             const soundgraph::SoundGraphWaveEvent& event) noexcept;
    void FailGraphWave(GraphWaveEntry& entry, StringView what, ErrorCode error) noexcept;
    Result<uint32> NextGraphWaveNumber(StringView prefix) noexcept;

    SharedPtr<GraphWaveWriterHost> graphWaveHost_;
    Array<GraphWaveEntry> graphWaves_;
    Array<GraphWaveCounter> graphWaveCounters_;
    Array<float> graphWaveScratch_;
    String graphCaptureDirectory_;
    uint64 graphWaveFrames_ = 0;
    uint64 graphWaveDroppedRetired_ = 0;
    uint64 graphWaveFailures_ = 0;
    uint64 graphBusUnderrunsRetired_ = 0;
    uint64 graphBusDroppedRetired_ = 0;
    uint64 signalPatchRejected_ = 0;
    // 공간화(3.55.5절): voice 색인마다 plugin 설정 참조(믹서 voice를 놓을 때까지), plugin을 쓰지
    // 못한 재생 수·4채널이 아닌 앰비소닉 마커 수(누계), 한 번 Warning한 사운드 고리다.
    Array<SpatializerSettingsRef> voiceSpatializerSettings_;
    uint64 spatializerFallbacks_ = 0;
    uint64 ambisonicsIgnored_ = 0;
    struct WarnedSound {
        AssetId asset;
        const SoundPlayable* playable = nullptr;
        SoundWarning kind = SoundWarning::None;
    };

    static constexpr uint32 MaxWarnedSounds = 64;
    WarnedSound warnedSounds_[MaxWarnedSounds] = {};
    uint32 warnedSoundsNext_ = 0;
    // 소리마다 거는 효과(AudioVoiceEffects.cpp — 3.72.3절): voice 색인마다 그 voice가 쥔 효과(믹서
    // voice를 놓을 때까지), 프리셋 값과 체인의 갱신 테이블, 새 재생에 걸지, 처음 한 번 알림
    // 마커다.
    Array<VoiceEffectChain> voiceEffects_;
    Array<SoundEffectPresetUpdate> soundEffectPresets_;
    Array<SoundEffectChainUpdate> soundEffectChains_;
    bool voiceEffectsEnabled_ = true;
    bool voiceEffectFailureWarned_ = false;
    bool soundEffectTableWarned_ = false;
    // Master 버스 모듈레이터 칸(3.53.4절)이다.
    BusModulation masterModulation_;
    // 모듈레이터가 걸린 값의 게시 ramp 길이(지난 묶음 간격, frame — 0이면 기본)와 그 계산용
    // frame이다.
    uint32 modulationRampFrames_ = 0;
    uint64 lastProcessMixFrame_ = 0;
    bool haveLastProcessMixFrame_ = false;
    // 재생 routing 합집합이 넘쳐 뺀 모듈레이터 수(누계)다.
    uint64 modulationRoutingDropped_ = 0;
    // 박자 묶음 동안의 지금 묶음(hook이 재생 결과를 싣는다)이다.
    ControlBatch* beatBatch_ = nullptr;
    Array<ControlEmitter> emitters_;
    Array<ReleasingVoice> releasing_;
    Array<DetachedVoice> detached_;
    // 미룬 Play의 슬롯(받은 순서 — 순서를 지키려고 앞이 남아 있으면 뒤도 미룬다).
    Array<uint32> deferred_;
    // 시작 결과를 아직 내지 않은 Submitted 재생의 슬롯이다.
    Array<uint32> awaitingStart_;
    Array<audio::AudioVoiceTerminal> terminalScratch_;
    Array<VoiceCandidate> candidates_;
    Array<ConcurrencyGroupState> groups_;
    // cull·순위 정렬의 재생 슬롯 scratch다.
    Array<uint32> groupScratch_;
    float masterGain_ = audio::DefaultMasterGain;
    // 첫 마스터 gain은 ramp 0으로 보낸다(음소거·비활성 시작에서 처음 블록이 새지 않게).
    bool masterGainSent_ = false;
    // StopAll 뒤다(수락·voice 배정을 하지 않는다).
    bool shuttingDown_ = false;
    // 다음 수락 순번이다.
    uint64 nextSequence_ = 0;
    // 이 묶음의 audio.concurrency.mindistancedelta(cm)·audio.virtual.* 값이다.
    float minDistanceDelta_ = 0.0f;
    VirtualizationSettings virtual_;
    GlobalFocusSettings focus_;
    bool focusInitializeOnFirstUpdate_ = true;
    OcclusionSettings occlusion_;
    UserVolumeSettings userVolume_;
    // 믹스 테이블(MaxActiveMixes)·override(MaxMixOverrides)·이번 묶음 조정·분류 거리 배수·사슬
    // 캐시·passive 집합이다(3.43절 — 모두 미리 잡는다).
    Array<MixState> mixes_;
    Array<MixOverride> overrides_;
    Array<MixAdjustment> adjustments_;
    Array<CategoryScale> categoryScales_;
    Array<CategoryCache> categoryCache_;
    Array<PassiveMix> passive_;
    // 믹스 fade·override ramp가 움직인다(분류 있는 재생을 묶음마다 다시 게시).
    bool mixesChanging_ = false;
    // 차폐 요청 순회 시작 slot이다(요청 칸이 찰 때 뒤 slot이 늘 밀리지 않게 묶음마다 이어 간다).
    uint32 occlusionCursor_ = 0;
    // 버스(3.45.8절): 테이블(믹서 칸 수 − 1), voice별 참조, 실행 배수, 칸 부족을 알린 키, plan 게시
    // scratch, Master·BaseDefault 설정과 Master 키, 다시 게시할지, Master에 낸 값이다.
    Array<BusEntry> busEntries_;
    Array<VoiceBusRefs> voiceBusRefs_;
    Array<BusModifier> busModifiers_;
    Array<uint64> loggedBusFallbacks_;
    bool busFallbackLogFull_ = false;
    Array<audio::AudioBusLink> busLinks_;
    MixBusRef masterBus_;
    MixBusRef baseDefaultBus_;
    uint64 masterBusKey_ = 0;
    bool busPlanDirty_ = false;
    bool masterBusSentValid_ = false;
    audio::AudioBusParams masterBusSent_;
    // 버스 효과(3.47.6절): Master 효과 상태, 다시 맞출 것이 있는지, 재정의 테이블·순번, 프리셋 갱신
    // 테이블, 놓기 대기 효과, 순환 검사 scratch, 리버브 quad(CVar), 잡은 효과 수, 처음 한 번 알림
    // 마커다.
    BusEffectState masterEffects_;
    bool masterEffectsDirty_ = false;
    bool effectsSyncNeeded_ = false;
    bool keyHoldDirty_ = false;
    bool effectKeysDisabled_ = false;
    Array<BusChainOverride> chainOverrides_;
    uint64 nextOverrideSequence_ = 0;
    Array<PresetUpdate> presetUpdates_;
    Array<audio::AudioEffectHandle> releasingEffects_;
    Array<uint32> keyWalk_;
    Array<uint8> keyVisited_;
    audio::ReverbQuadBehavior reverbQuad_ = audio::ReverbQuadBehavior::QuadMatched;
    uint32 liveEffects_ = 0;
    // 공유 분할 캐시(약한 참조 — 효과가 놓이면 사라진다)와 지금 convolution 효과·분할 수다
    // (3.56.3·3.56.7절).
    struct ConvolutionCacheEntry {
        WeakPtr<const ImpulseResponseData> source;
        const ImpulseResponseData* key = nullptr;
        uint32 partitionFrames = 0;
        uint32 sampleRate = 0;
        WeakPtr<const audio::PartitionedImpulse> partitioned;
    };
    Array<ConvolutionCacheEntry> convolutionCache_;
    uint32 convolutionEffects_ = 0;
    uint32 convolutionPartitions_ = 0;
    bool effectFailureWarned_ = false;
    bool chainOverflowWarned_ = false;
    bool overrideTableWarned_ = false;
    bool presetTableWarned_ = false;
    // 장치 리버브(3.48.3절): ReverbReturn 사슬·칸, 지금 목표, 전환 시작·끝·지금·게시 값, 직전 목표
    // 프리셋(끄기 전환의 끝값), 전환 시각, bypass를 잡아 둔 단계와 기한, send 활성, multichannel.
    MixBusRef reverbReturnRef_;
    uint32 reverbEntry_ = NumericLimits<uint32>::Max();
    ReverbSettingsValue reverbTarget_;
    bool reverbHasTarget_ = false;
    audio::ReverbEffectParams reverbStart_ = DefaultReverbPresetParams();
    audio::ReverbEffectParams reverbEnd_ = DefaultReverbPresetParams();
    audio::ReverbEffectParams reverbCurrent_ = DefaultReverbPresetParams();
    audio::ReverbEffectParams reverbPublished_;
    bool reverbPublishedValid_ = false;
    audio::ReverbEffectParams reverbLastPreset_ = DefaultReverbPresetParams();
    // 지금 목표 체인의 종류·IR·분할 크기와 마지막으로 게시한 종류다(3.56.6절 — 처음은 기본 체인의
    // 알고리즘 리버브).
    ReverbPresetKind reverbKind_ = ReverbPresetKind::Algorithmic;
    ImpulseResponseRef reverbImpulse_;
    uint32 reverbBlockFrames_ = audio::DefaultConvolutionPartitionFrames;
    ReverbPresetKind reverbPublishedKind_ = ReverbPresetKind::Algorithmic;
    uint64 reverbEndKey_ = 0;
    uint64 reverbStartFrame_ = 0;
    uint32 reverbLengthFrames_ = 0;
    bool reverbDone_ = true;
    bool reverbEarlyHeld_ = false;
    bool reverbLateHeld_ = false;
    uint64 reverbEarlyDeadline_ = 0;
    uint64 reverbLateDeadline_ = 0;
    bool reverbActive_ = false;
    bool reverbMultichannel_ = true;
    // 리버브 영역(3.48.5절): 테이블(질의 순서로 정렬), 켠 리버브 최상위·기본 리버브 입력, 장치
    // 영역과 그 값(효과 교체)이다.
    Array<ControlReverbZone> reverbZones_;
    bool reverbHasActivated_ = false;
    ReverbSettingsValue reverbActivated_;
    float reverbActivatedPriority_ = 0.0f;
    ReverbSettingsValue reverbDefault_;
    uint64 deviceZone_ = 0;
    ReverbZoneRef deviceZoneValue_;
    ZoneInteriorSettings defaultInterior_;
    Array<SceneReverbDefaults> sceneReverbDefaults_;
    bool zonesMoved_ = false;
    // 진행 중 출력 캡처 버퍼다(다 차거나, 중단을 RT가 채택하거나, 장치가 멈춘 뒤에만 놓는다 —
    // 3.49.4절). 중단 대기 중이면 captureStopping_이고 돌려줄 표본 수를 둔다.
    SharedPtr<AudioCaptureBuffer> captureBuffer_;
    bool captureStopping_ = false;
    usize captureStopSamples_ = 0;
    SoundAudition audition_;
    // 앞 묶음에서 들여다보기를 켰는지다.
    bool inspectedLastBatch_ = false;
    AudioControlStats stats_;
};

} // namespace rocks

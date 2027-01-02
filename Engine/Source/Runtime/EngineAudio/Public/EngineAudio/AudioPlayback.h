#pragma once

#include <AudioAssets/Modulation/SoundModulationData.h>
#include <Audio/AudioMixerTypes.h>
#include <Base/Types.h>
#include <Core/Function.h>
#include <Core/Optional.h>
#include <EngineAudio/AudioBeatClock.h>
#include <AudioAssets/MixBusData.h>
#include <AudioAssets/SignalBus/SignalBusData.h>
#include <AudioAssets/SoundCategoryChain.h>
#include <AudioAssets/SoundConcurrencyEntry.h>
#include <AudioAssets/SoundEffectTypes.h>
#include <AudioAssets/SoundPlaybackSettings.h>
#include <AudioAssets/SoundSourceRef.h>
#include <EngineAudio/AudioFadeCurve.h>
#include <Object/ObjectHandle.h>

// 재생 handle·상태·결과·옵션이다(Docs/Design/AudioSystem 3.4·3.35.4절).
namespace rocks {

// 게임 쪽 재생 표의 용량이다(3.5.1절 — 차면 CapacityExceeded).
inline constexpr uint32 MaxPlaybacks = 1024;

// scene 표 용량(엔진 scene 0 포함)과 엔진 scene의 색인·epoch다(3.35.7절). World마다 scene 하나다.
inline constexpr uint32 MaxAudioScenes = 64;
inline constexpr uint32 EngineSceneIndex = 0;
inline constexpr uint32 EngineSceneEpoch = 1;

// emitter 표 용량(엔진 전체)이다(3.35.7절 — 차면 CapacityExceeded).
inline constexpr uint32 MaxAudioEmitters = 4096;

// scene 해제(World 파괴)가 그 scene 재생에 쓰는 fade다(3.35.7절).
inline constexpr uint32 SceneRemoveFadeFrames = 256;

// 게임이 시작한 재생 하나다. generation 0은 무효다. 슬롯은 Ended 결과를 전달한 뒤 재사용되며
// generation이 올라가므로, 이전 handle의 명령은 아무 일도 하지 않는다.
struct PlaybackHandle {
    uint32 slot = 0;
    uint32 generation = 0;

    bool IsValid() const noexcept {
        return generation != 0;
    }

    friend bool operator==(PlaybackHandle left, PlaybackHandle right) noexcept {
        return left.slot == right.slot && left.generation == right.generation;
    }
};

// SoundGraph 출력 감시 handle이다(Docs/Design/AudioSystem 3.57.44절 f7a1b —
// AudioEngineSubsystem::WatchGraphOutput). generation 0은 무효다.
struct GraphOutputWatch {
    uint32 slot = 0;
    uint32 generation = 0;

    bool IsValid() const noexcept {
        return generation != 0;
    }

    friend bool operator==(GraphOutputWatch left, GraphOutputWatch right) noexcept {
        return left.slot == right.slot && left.generation == right.generation;
    }
};

// 동시에 걸 수 있는 SoundGraph 출력 감시 수다(게임 쪽 표 — 3.57.44절 f7a1b).
inline constexpr uint32 MaxGraphOutputWatches = 64;

enum class PlaybackStatus : uint8 {
    // 수락했고 아직 시작 결과가 없다.
    Pending,
    // 시작 frame을 받았다.
    Playing,
    // 장치 없음·무음 실행이라 소리가 나지 않는다(다음 프레임에 Ended(Ignored)).
    Ignored,
    // terminal을 받았거나 이미 수거되어 handle이 낡았다.
    Finished
};

enum class PlaybackEndReason : uint8 {
    None,
    // clip 끝(loop가 아닌 재생).
    NaturalEnd,
    // Stop 호출.
    Stopped,
    // 소유 World가 사라졌다(맵 교체·Tryout Stop 포함).
    SceneRemoved,
    // 부착 emitter(AudioComponent)가 해제됐다.
    EmitterRemoved,
    // 실제 voice 상한(audio.voices.max)에 걸렸다: 들리는 크기 × 우선순위가 낮아 시작하지 못했거나
    // voice를 빼앗겼다(3.41.1절), 또는 스트림 슬롯이 없다(3.40.3절).
    VoiceLimit,
    // 들리지 않아 끝냈다: 무음 컬링(들리는 크기 ≤ 1e-4) 또는 가청 거리 밖의 짧은 소리(3.41.1절).
    Inaudible,
    // 동시 발음 그룹이 빼앗았다(3.41.2절).
    Stolen,
    // 동시 발음 그룹이 받지 않아 시작하지 못했다(3.41.2절).
    Concurrency,
    // 장치가 없다.
    Ignored,
    // 엔진 종료가 끊었다.
    ShuttingDown,
    // clip 등록 실패 등 시작할 수 없었다.
    Failed,
    // 박자 재생 확정 때 sidecar 청크가 준비되지 않았고 notReady가 FailIfNotReady다(3.52.4절).
    NotReady
};

enum class PlaybackEventKind : uint8 {
    Started,
    Ended,
    // PlayOptions::fadeIn이 끝났거나 다른 페이드가 그 자리를 대신했다(3.63.7절).
    FadedIn,
    // voice를 놓고 가상이 됐다.
    Virtualized,
    // 가상에서 돌아왔다. voice는 다시 경쟁해서 얻는다.
    Realized
};

// 재생마다 Started 0–1번, Ended 정확히 1번 온다(3.5.4절). FadedIn은 fadeIn을 준 재생에 0–1번 오고,
// Virtualized와 Realized는 번갈아 온다. 이 셋은 Started보다 먼저 올 수 있지만 Ended 뒤에는 오지
// 않는다. mixFrame은 Started면 시작 frame, Ended면 끝 frame이고(소리를 내지 않고 끝났으면
// audio::UnsetMixFrame), 나머지는 엔진이 알아챈 frame이다.
struct PlaybackEvent {
    PlaybackHandle handle;
    PlaybackEventKind kind = PlaybackEventKind::Started;
    PlaybackEndReason reason = PlaybackEndReason::None;
    uint64 mixFrame = audio::UnsetMixFrame;
};

using PlaybackEventCallback = Function<void(const PlaybackEvent&)>;

// 버스 실행 배수 표의 용량이다(게임 쪽·제어 쪽 표가 같이 쓴다 — 3.45.8절).
inline constexpr uint32 AudioBusModifierCapacity = 256;

// 재생 단위 버스 send다(UE UAudioComponent::SetSubmixSend — 3.45.7절). 사운드 send에 같은 버스가
// 있으면 level만 바꾸고, 없으면 Constant·post·필터 없음으로 덧붙인다. level ≥ 0이고 [0, 1]로
// 자른다.
struct PlayBusSend {
    MixBusRef bus;
    float level = 1.0f;
};

// 재생 단위 신호 버스 send다(UE SetAudioBusSendPreEffect·PostEffect·PostAttenuation — 3.54.4절):
// 사운드에 같은 대상·지점 send가 있으면 level만 바꾸고, 없으면 Constant·필터 없음으로 덧붙인다.
// level은 [0, 1]로 자른다.
struct PlaySignalBusSend {
    SignalBusTarget bus;
    audio::AudioSignalStage stage = audio::AudioSignalStage::PostEffect;
    float level = 1.0f;
};

// 스트림 재생의 시작 청크가 아직 없을 때의 정책이다(3.12.4·3.46.11절).
enum class PlayNotReadyPolicy : uint8 {
    // 시작 수위를 채울 때까지 기다렸다가 시작한다(기본 — 기다린 frame은 streamStartDelayFrames).
    StartWhenReady,
    // 수락 때 시작 청크가 캐시에 없으면 Play가 NotReady 오류다(handle·결과 이벤트 없음).
    FailIfNotReady,
    // 기다리지 않고 바로 시작하고, 처음 PCM이 올 때까지 굶은 시간만큼 원본 위치를 건너뛴다(음악
    // transport 유지).
    SkipToNow
};

// 재생 옵션이다(AU3, 우선순위 AU7a, 동시 발음 AU7b, 버스 AU7f). 시작 시각 지정은 AU10.
// 박자 재생 지정이다(PlayOptions::beat). onBeat는 박자 명령 단계(Queued·AboutToStart·Rescheduled·
// Started·Canceled — 비어도 된다)다.
struct BeatPlay {
    BeatClockId clock;
    audio::BeatBoundary boundary;
    BeatCommandCallback onBeat;
};

// 재생 페이드 하나다. seconds는 유한한 0 이상, level은 [0, MaxVoiceGain]이다. 재생의 volume과 따로
// 곱하므로 페이드 중에 volume을 바꿔도 페이드가 끊기지 않는다.
struct PlayFade {
    float seconds = 0.0f;
    float level = 1.0f;
    AudioFadeCurve curve = AudioFadeCurve::Linear;
};

// ReplaceGraph 교차 페이드 상한(초)이다(3.57.10절).
inline constexpr float MaxGraphReplaceFadeSeconds = 60.0f;

struct PlayOptions {
    // 사운드 값에 곱하는 배수다. volume [0, MaxVoiceGain], pitch [MinPitch, MaxPitch](곱한 결과도
    // 같은 범위로 자른다).
    float volume = 1.0f;
    float pitch = 1.0f;
    // SoundGraph 재생의 seed다(3.57.5절 — 없으면 엔진 seed 흐름에서 뽑는다, 같은 seed·mix rate·
    // 입력이면 같은 출력). 그래프 재생이 아니면 무시한다.
    Optional<uint64> graphSeed;
    // 시작 위치(원본 frame)다. clip frame 수 미만이어야 하고, loop면 loop 끝 미만이어야 한다.
    uint32 startFrame = 0;
    // 0에서 volume까지 올리는 길이(mix frame)다. 0이면 바로 volume이다. 제어 쪽이 묶음마다
    // 평가하므로 해상도는 게임 프레임 간격이다(3.35.6절).
    uint32 fadeInFrames = 0;
    // 있으면 0에서 level까지 올리며 시작한다(UE FadeIn — 3.63.7절). 끝나면 FadedIn이 온다. 시계는
    // 재생 시계라 일시정지 동안 멈추고, 박자 재생은 확정한 시작에서 잰다. 범위 밖은
    // InvalidArgument다. 예: options.fadeIn = PlayFade{2.0f};
    Optional<PlayFade> fadeIn;
    // 있으면 사운드 우선순위 대신 쓴다([MinSoundPriority, MaxSoundPriority] — UE
    // bOverridePriority·Priority, 3.41.1절). 범위 밖은 InvalidArgument다.
    Optional<float> priority;
    // 켜면 one-shot도 voice 상한·무음 컬링으로 voice를 잃을 때 끝나지 않고 voice 없이 남아 다시
    // 경쟁한다(UE bShouldRemainActiveIfDropped — 3.41.1절). loop는 언제나 그렇다.
    bool remainActiveIfDropped = false;
    // 동시 발음 소유자다(UE owner actor — limitToOwner 그룹이 소유자마다 따로 센다, 0이면 없음).
    // AudioComponent는 소유 Actor의 키(AudioObjectKey)를 넣는다.
    uint64 owner = 0;
    // 재생을 낸 컴포넌트다(들여다보기가 이름을 찾는다 — 3.61.5절). 소리에는 영향이 없다.
    // AudioComponent가 자기 handle을 넣는다.
    ObjectHandle component;
    // 켜면 사운드의 동시 발음 그룹 대신 concurrency 앞 concurrencyCount개를 쓴다(UE PlaySound의
    // ConcurrencySettings·UAudioComponent::ConcurrencySet — 3.41.2절). 항목은
    // ConcurrencyGroup::MakeEntry로 만든다. 키 0·범위 밖 설정은 InvalidArgument, 수 초과는
    // CapacityExceeded다.
    bool overrideConcurrency = false;
    uint32 concurrencyCount = 0;
    SoundConcurrencyEntry concurrency[MaxConcurrencyGroups];
    // 사운드 분류 대신 쓸 분류 사슬이다(UE UAudioComponent::SoundClassOverride — 3.43.1절).
    // 비었으면 사운드 것, 그것도 없으면 엔진 기본 분류(SetDefaultCategory)다.
    SoundCategoryChainRef category;
    // 사운드의 감쇠 대신 쓸 감쇠다(UE PlaySoundAtLocation의 AttenuationSettings — 3.63.5절). 감쇠가
    // 없는 사운드도 이 값으로 공간에 놓인다. 2D 재생은 쓰지 않는다. 범위 밖은 InvalidArgument다.
    SoundAttenuationRef attenuation;
    // 사운드의 효과 체인 대신 걸 체인이다(UE UAudioComponent::SourceEffectChain — 3.72.3절).
    // 비었으면 사운드 것을 건다. SoundEffectChain::MakeRef로 만든다. 사운드의 효과를 끄려면
    // entries가 빈 체인을 넣는다. 범위 밖은 InvalidArgument다.
    SoundEffectChainRef effectChain;
    // 분류 값과 OR한다(UE bAlwaysPlay·bIsUISound — 3.43.4절).
    bool alwaysPlay = false;
    bool isUiSound = false;
    // 리버브 send를 켠다(UE UAudioComponent::bReverb — 분류 reverb와 OR, 3.48.3절).
    bool reverb = false;
    // 재생 LPF·HPF(Hz, [0, 20000] — UE bEnableLowPassFilter·LowPassFilterFrequency,
    // bEnableHighPassFilter·HighPassFilterFrequency, 3.43.1절)다. 범위 밖은 InvalidArgument다.
    Optional<float> lowPassFrequency;
    Optional<float> highPassFrequency;
    // 차폐 검사 간격(초, [−1, 60] — UE OcclusionCheckInterval)이다. 없으면
    // audio.occlusion.checkinterval이다.
    Optional<float> occlusionCheckInterval;
    // 재생 단위 버스 send다(앞 busSendCount개 — UE PendingSubmixSends). 버스 null·level
    // 음수·비유한은 InvalidArgument, 수 초과는 CapacityExceeded다.
    uint32 busSendCount = 0;
    PlayBusSend busSends[audio::MaxVoiceSends];
    // 재생 단위 신호 버스 send(3.54.4절)다.
    uint32 signalBusSendCount = 0;
    PlaySignalBusSend signalBusSends[MaxSoundSignalBusSends];
    // 시작 청크가 아직 없을 때의 정책이다(스트림 재생만 — 3.46.11절). FailIfNotReady는 수락 때만
    // 보고, 가상화 실현·재시작은 StartWhenReady처럼 기다린다.
    PlayNotReadyPolicy notReady = PlayNotReadyPolicy::StartWhenReady;
    // 박자 재생이다(3.52.4절 AU10a3 — UE PlayQuantized). 있으면 시계의 경계에 시작한다. 기한까지
    // voice를 잡지 않고, 확정 때 sidecar 청크가 없으면 notReady를 박자 재생 규칙으로 본다
    // (StartWhenReady는 다음 경계로 미룸·Rescheduled, FailIfNotReady는 Ended(NotReady), SkipToNow는
    // 기한에 시작하고 건너뜀). 실제 시작 frame은 재생 결과 Started의 mixFrame이다.
    Optional<BeatPlay> beat;
    // 재생 층 모듈레이션 대상·routing이다(UE UAudioComponent::ModulationRouting — 3.53.4절). 없으면
    // 모든 대상이 Inherit(사운드 설정을 따른다)다.
    Optional<SoundModulationValue> modulation;
    // 켜면 재생별 일시정지 상태로 수락한다(UE UAudioComponent::bIsPaused를 새 재생에 넘김
    // — 3.58.1절). 소리와 시계가 멈춘 채 열리고 Started는 SetPlaybackPaused(handle, false) 뒤
    // 실제 시작에서 온다.
    bool startPaused = false;
    // 켜면 사운드의 자막을 띄우지 않는다(UE bSuppressSubtitles — 3.59.3절). 자막 때문에 들리지 않는
    // 재생을 유지하는 일도 없다.
    bool suppressSubtitles = false;
    // 있으면 사운드 자막 모두의 우선순위 대신 쓴다(UE bOverrideSubtitlePriority·SubtitlePriority).
    // 유한해야 한다(아니면 InvalidArgument).
    Optional<float> subtitlePriority;
    // 결과 콜백이다(게임 스레드의 OnFrameBegin — 비어도 된다). 잡은 대상의 수명은 호출자 책임이다.
    // 엔진 종료 뒤에는 부르지 않는다.
    PlaybackEventCallback onEvent;
};

// SetParameter로 바꾸는 값이다. 필터는 ramp 없이 바로 바뀌고 20000(LPF)·0(HPF)이 끔이다(UE
// SetLowPassFilterFrequency — 3.43.1절).
enum class PlaybackParameter : uint8 {
    Volume,
    Pitch,
    LowPassFrequency,
    HighPassFrequency
};

inline constexpr uint32 PlaybackParameterCount = 4;

inline constexpr uint32 PlaybackParameterIndex(PlaybackParameter parameter) noexcept {
    return static_cast<uint32>(parameter);
}

// 재생 위치 원천이다.
enum class PlayPlacement : uint8 {
    // 2D(감쇠·패닝 없음 — 감쇠 스냅숏이 있어도 2D, UE PlaySound2D).
    NonSpatial,
    // 고정 world 위치(PlayAt). 감쇠 스냅숏이 없으면 2D다.
    Fixed,
    // emitter 위치(PlayAttached). 감쇠 스냅숏이 없으면 2D다.
    Emitter
};

// 엔진 소유 재생(World 교체를 넘는 음악 등)과 World 소유 재생을 가른다.
enum class PlaybackOwnership : uint8 {
    World,
    Engine
};

// World 하나의 재생 공간이다. epoch는 슬롯 재사용을 가른다(0은 무효).
struct AudioSceneId {
    uint32 index = 0;
    uint32 epoch = 0;

    bool IsValid() const noexcept {
        return epoch != 0;
    }
};

// 준비 티켓 표 용량과 티켓 하나가 pin하는 청크 수 상한이다(3.46.11절 — 넘으면 CapacityExceeded).
inline constexpr uint32 MaxReadyTickets = 256;
inline constexpr uint32 MaxReadyTicketChunks = 8;

// 재생 준비 티켓이다(PreparePlayback — 3.12.4·3.46.11절). generation 0은 무효다. 해제된 뒤에는
// 낡아서 Query가 Cancelled다.
struct AudioReadyTicket {
    uint32 slot = 0;
    uint32 generation = 0;

    bool IsValid() const noexcept {
        return generation != 0;
    }
};

// 준비 상태다(계획 AAA10의 결과 집합).
enum class AudioReadyState : uint8 {
    // 아직 읽는 중이다.
    Pending,
    // 범위의 청크가 모두 캐시에 있고 티켓이 쥐고 있다(바로 시작할 수 있다).
    Ready,
    // 기한(deadlineMixFrame)까지 준비하지 못했다(끝 상태 — pin은 해제까지 쥔다).
    MissedDeadline,
    // 장치 없음·죽은 scene이라 준비할 것이 없다(재생은 Ignored다).
    Unavailable,
    // 해제됐거나(ReleaseReadyTicket) World가 사라졌다(scene 해제).
    Cancelled,
    // 청크 읽기 오류다(IO·검증).
    Failed
};

// 부착 재생의 위치 원천(AudioComponent 하나)이다. generation 0은 무효다.
struct AudioEmitterId {
    uint32 slot = 0;
    uint32 generation = 0;

    bool IsValid() const noexcept {
        return generation != 0;
    }
};

// 준비 티켓 옵션이다(3.46.11절).
struct AudioReadyOptions {
    // 이 mix frame(AudioEngineSubsystem::CompletedMixFrame 기준)까지 Ready가 아니면
    // MissedDeadline이다. UnsetMixFrame이면 기한이 없다.
    uint64 deadlineMixFrame = audio::UnsetMixFrame;
    // 무효면 엔진 소유(World 제거와 무관)다. 있으면 그 scene 해제가 티켓을 해제한다.
    AudioSceneId scene;
};

} // namespace rocks

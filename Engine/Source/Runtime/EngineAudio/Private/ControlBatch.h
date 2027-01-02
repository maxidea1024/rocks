#pragma once

#include "AudioModulationTypes.h"
#include "AudioBeatScheduler.h"
#include "SignalBusListening.h"
#include <SoundGraph/SoundGraphParameterValue.h>
#include <SoundGraph/SoundGraphProbes.h>
#include <SoundGraph/SoundGraphProgram.h>
#include <SoundGraph/SoundGraphTypes.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <EngineAudio/AudioAttenuation.h>
#include <EngineAudio/AudioControlStats.h>
#include <EngineAudio/AudioInspection.h>
#include <EngineAudio/AudioListenerPlace.h>
#include <EngineAudio/AudioPlayback.h>
#include <EngineAudio/AudioSpatialization.h>
#include <AudioAssets/BusEffectTypes.h>
#include <AudioAssets/ReverbPreset.h>
#include <AudioAssets/SoundSourceRef.h>
#include <EngineAudio/ReverbZone.h>

// 게임 ↔ 제어 pipe 일괄 묶음이다(Docs/Design/AudioSystem 3.35.5절). 게임이 한 프레임 명령을 모아
// OnFrameEnd에 넘기고, 제어 쪽이 처리한 뒤 결과를 같은 묶음에 적어 돌려준다. 한 묶음은 한 번에 한
// 쪽만 만진다(넘기기는 lane Post, 돌려주기는 반환 SPSC 큐 — 둘 다 happens-before를 준다).
namespace rocks {

enum class ControlCommandType : uint8 {
    Play,
    Stop,
    SetParameter,
    // scene(World) 해제: 그 scene 재생을 SceneRemoved로 끝낸다(scene·sceneEpoch).
    RemoveScene,
    // emitter 해제: 붙은 재생을 EmitterRemoved로 끝낸다(emitter).
    RemoveEmitter,
    // 차폐 질의 응답(3.42.7절 — handle·occluded).
    SetOcclusion,
    // 믹스 스냅숏(3.43.7절 — mix): push·pop·clear·전부 clear·base.
    PushMix,
    PopMix,
    ClearMix,
    ClearAllMixes,
    SetBaseMix,
    // 분류 override(3.43.6절 — mix·categoryKey·value(volume)·pitch·seconds·applyToChildren)와 해제.
    SetMixCategoryOverride,
    ClearMixCategoryOverride,
    // 분류 감쇠 거리 배수(3.43.6절 — categoryKey·assetValue·value·seconds).
    SetCategoryDistanceScale,
    // 재생 단위 버스 send(3.45.9절 — handle·busSends[0]).
    SetBusSend,
    // SoundGraph 재생 파라미터(3.57.6절 — handle·graphInput·graphValue·graphTrigger).
    SetGraphParameter,
    // SoundGraph 재생 교체(3.57.10절 — handle·sound(새 그래프 원본)·seconds(교차 페이드)).
    ReplaceGraph,
    // 출력 캡처 시작(3.49.4절 — capture)·중단.
    StartCapture,
    StopCapture,
    // 버스 효과 체인 재정의·해제(3.47.6절 — busKey·effectChain(해제면 null)·effectSerial·seconds).
    SetBusEffectChainOverride,
    ClearBusEffectChainOverride,
    // 소리 효과의 프리셋 값과 체인 갱신(3.72.3절 — soundEffects·effectSerial). 프리셋 갱신은
    // entries[0] 하나다.
    UpdateSoundEffectPreset,
    UpdateSoundEffectChain,
    // 프리셋 값 갱신(3.47.6절 — effectChain의 entries[0]·effectSerial).
    UpdateBusEffectPreset,
    // 재생 중 모듈레이션 routing(3.53.4절 — handle·modulationDestination·modulationEdit, 바꿀 값은
    // modulation의 그 대상).
    SetModulationRouting,
    // 신호 버스(3.54.4절): 수동 시작·멈춤(signalBus·fadeFrames), 재생 단위 send(handle·signalSend).
    StartSignalBus,
    StopSignalBus,
    SetSignalBusSend,
    // 게임 스레드의 신호 버스 듣기(3.60c.6절 — signalBus·signalListening)와 최종 출력 듣기(3.61.5절
    // — signalListening). 놓기는 상태로 안다.
    ListenSignalBus,
    ListenOutput,
    // SoundGraph 출력 감시(3.57.44절 f7a1b — handle·graphInput(값 출력 번호)·graphWatch)와 놓기
    // (graphWatch).
    WatchGraphOutput,
    UnwatchGraphOutput,
    // 중간 출력 감시 묶음(3.60b.4절 — handle·graphProbes, null이면 끈다).
    SetGraphProbes,
    // 재생별 일시정지(3.58.2절 — handle·paused).
    SetPlaybackPaused,
    // 재생 단위 감쇠(3.63.5절 — handle·attenuation, null이면 사운드 것).
    SetPlaybackAttenuation,
    // 재생 페이드(3.63.7절 — handle·fade·fadeOut).
    FadePlayback
};

// 재생 중 모듈레이션 routing 바꾸기 방식이다(UE SetModulationRouting·Add·Remove).
enum class ModulationRoutingEdit : uint8 {
    Set,
    Add,
    Remove
};

// 출력 캡처 버퍼다(3.49.4절 — 게임이 잡아 0으로 채운 뒤 넘기고, 다 차면 돌려받아 WAV로 쓴다).
struct AudioCaptureBuffer {
    explicit AudioCaptureBuffer(Allocator& allocator) noexcept : samples(allocator) {
    }

    Array<float> samples;
};

// 재생이 쓰는 감쇠다(재생 단위 값, 없으면 사운드 값 — 3.63.5절). 둘 다 없으면 nullptr이다.
inline const SoundAttenuation* EffectiveAttenuation(const SoundAttenuationRef& own,
                                                    const SoundPlayable& playable) noexcept {
    if (own) {
        return own.Get();
    }

    return playable.attenuation.HasValue() ? &playable.attenuation.Value() : nullptr;
}

struct ControlCommand {
    ControlCommandType type = ControlCommandType::Play;
    PlaybackHandle handle;
    // Play.
    SoundSourceRef sound;
    uint32 scene = 0;
    uint32 sceneEpoch = 0;
    PlayPlacement placement = PlayPlacement::NonSpatial;
    Vec3d position;
    // 고정 위치 재생의 회전(상자·캡슐·원뿔 감쇠 축 — 3.42.2절)이다.
    Quatd rotation = Quatd::Identity();
    AudioEmitterId emitter;
    float volume = 1.0f;
    float pitch = 1.0f;
    uint32 startFrame = 0;
    uint32 fadeInFrames = 0;
    // 실효 우선순위(옵션 재정의 또는 사운드 값)와 voice를 잃어도 남을지다(3.41.1절).
    float priority = DefaultSoundPriority;
    bool remainActiveIfDropped = false;
    // SkipToNow(3.46.11절 — 스트림 시작 대기 없이 시작)다.
    bool startNow = false;
    // 박자 재생(3.52.4절 AU10a3): 시계·박자 명령 id·경계와 확정 때 볼 notReady 정책이다.
    bool hasBeat = false;
    BeatClockId beatClock;
    BeatCommandId beatCommand;
    audio::BeatBoundary beatBoundary;
    PlayNotReadyPolicy beatNotReady = PlayNotReadyPolicy::StartWhenReady;
    // Play: 재생 층 모듈레이션(3.53.4절). SetModulationRouting: 대상 하나·방식(값은 modulation).
    bool hasModulation = false;
    SoundModulationValue modulation;
    // Play: 재생 단위 신호 send(3.54.4절). StartSignalBus·StopSignalBus: signalBus.
    // SetSignalBusSend: signalSends[0].
    uint32 signalSendCount = 0;
    PlaySignalBusSend signalSends[MaxSoundSignalBusSends];
    SignalBusTarget signalBus;
    // ListenSignalBus·ListenOutput: 듣는 상태다.
    SharedPtr<engine_audio_detail::SignalBusListening> signalListening;
    audio::ControlDestination modulationDestination = audio::ControlDestination::Volume;
    ModulationRoutingEdit modulationEdit = ModulationRoutingEdit::Set;
    // Play: 재생 단위 감쇠(없으면 사운드 것 — 3.63.5절). SetPlaybackAttenuation: 새 값.
    SoundAttenuationRef attenuation;
    // Play: 시작 페이드(hasFade). FadePlayback: 바꿀 크기, fadeOut이면 다 내린 뒤 끝낸다(3.63.7절).
    bool hasFade = false;
    PlayFade fade;
    bool fadeOut = false;
    // Play: 분류 사슬과 재생 옵션(3.43.1절 — 사슬은 옵션 > 사운드 > 엔진 기본).
    SoundCategoryChainRef category;
    bool alwaysPlay = false;
    bool isUiSound = false;
    // Play: 재생별 일시정지로 연다(PlayOptions::startPaused). SetPlaybackPaused: 새 값(3.58.2절).
    bool paused = false;
    // Play: 자막을 보일 재생이다(들리지 않아도 유지한다 — 3.59.3절).
    bool subtitled = false;
    // 리버브 send를 켤지(재생 옵션 OR 사운드 — 분류 reverb와 OR, 3.48.3절)다.
    bool reverb = false;
    float lowPassFrequency = MaxAttenuationFilterFrequency;
    float highPassFrequency = 0.0f;
    bool hasOcclusionInterval = false;
    float occlusionInterval = 0.0f;
    // 믹스·분류 명령(3.43.6·3.43.7절).
    MixSnapshotRef mix;
    uint64 categoryKey = 0;
    float overridePitch = 1.0f;
    float seconds = 0.0f;
    // ReplaceGraph: 바뀌지 않은 노드의 상태를 잇는가다(3.60b절).
    soundgraph::SoundGraphReplaceMode replaceMode = soundgraph::SoundGraphReplaceMode::Restart;
    float assetValue = 1.0f;
    bool applyToChildren = false;
    // Play: 게임 쪽 첫 차폐 검사 결과(occlusionChecked면 occluded — 3.42.7절). SetOcclusion: 응답.
    bool occlusionChecked = false;
    bool occluded = false;
    uint32 occlusionSequence = 0;
    // 동시 발음 소유자와 실효 그룹(옵션 재정의 또는 사운드 것 — 3.41.2절)이다.
    uint64 owner = 0;
    uint32 concurrencyCount = 0;
    SoundConcurrencyEntry concurrency[MaxConcurrencyGroups];
    // Play: SoundGraph seed(hasGraphSeed가 거짓이면 엔진 seed 흐름 — 3.57.5절). SetGraphParameter:
    // 입력 번호(NoSoundSlot = 그래프가 아님·모르는 이름·다른 타입)·값·trigger다(3.57.6절).
    bool hasGraphSeed = false;
    uint64 graphSeed = 0;
    uint32 graphInput = 0;
    soundgraph::SoundValue graphValue;
    // Clip·String·배열 값의 소유자다(graphValue는 그 안 주소 — 3.57.31절).
    SharedPtr<const soundgraph::SoundGraphParameterValue> graphHolder;
    bool graphTrigger = false;
    // SetGraphParameter·WatchGraphOutput: graphInput을 찾은 프로그램이다(비교만 한다 — 이미 놓았을
    // 수 있다).
    const soundgraph::SoundGraphProgram* graphProgram = nullptr;
    // WatchGraphOutput·UnwatchGraphOutput: 게임 쪽 감시 handle이다.
    GraphOutputWatch graphWatch;
    // SetGraphProbes.
    SharedPtr<soundgraph::SoundGraphProbeSet> graphProbes;
    // Play: 재생 단위 버스 send. SetBusSend: busSends[0] 하나(3.45.7절).
    uint32 busSendCount = 0;
    PlayBusSend busSends[audio::MaxVoiceSends];
    // 버스 효과 명령: 대상 버스 키, 체인 스냅숏(프리셋 갱신은 값 하나), 게임 쪽 생성 번호(같은
    // 프리셋의 더 오래된 스냅숏보다 새 값 — NextMixBusSerial)다. fade는 seconds다.
    uint64 busKey = 0;
    BusEffectChainRef effectChain;
    uint64 effectSerial = 0;
    // Play: 소리에 거는 효과 체인(옵션 것, 없으면 사운드 것 — 3.72.3절). 스냅숏의 생성 번호가 0이면
    // effectSerial을 쓴다.
    SoundEffectChainRef soundEffects;
    // StartCapture.
    SharedPtr<AudioCaptureBuffer> capture;
    // Stop.
    uint32 fadeFrames = 0;
    // Stop: 확정 전 박자 재생의 내부 준비 티켓이 실패했다(그 재생만 Ended(Failed) — 이미 확정됐으면
    // 무시, 3.52.4절).
    bool beatTicketFailed = false;
    // SetParameter.
    PlaybackParameter parameter = PlaybackParameter::Volume;
    float value = 0.0f;
    uint32 rampFrames = 0;
};

// 가상화 설정 기본값이다(UE au.VirtualLoops.UpdateRate.Min·Max·PerfDistance·
// ForceUpdateListenerMoveDistance — AudioVirtualLoop.cpp:9–42). CVar 정의도 이 값을 쓴다.
inline constexpr float DefaultVirtualUpdateMinSeconds = 0.1f;
inline constexpr float DefaultVirtualUpdateMaxSeconds = 3.0f;
inline constexpr float DefaultVirtualPerfDistance = 15000.0f;
inline constexpr float DefaultVirtualForceUpdateDistance = 2500.0f;

// SoundGraph 설정이다(Docs/Design/AudioSystem 3.57.5·3.57.8절 — audio.graph.*).
struct GraphSettings {
    // seed 흐름의 시작값이다(audio.graph.seed — 바뀌면 흐름을 그 값에서 다시 시작한다).
    uint64 seed = 0;
    // 블록 예산(블록 기간 대비 %)과 연속 블록 수다(audio.graph.budgetpercent·budgetblocks — 0이면
    // 끔).
    float budgetPercent = 50.0f;
    uint32 budgetBlocks = 8;
};

// 가상화 설정이다(Docs/Design/AudioSystem 3.41.3절, UE au.VirtualLoops.* —
// AudioVirtualLoop.cpp:9–42).
struct VirtualizationSettings {
    // audio.virtual.enabled다(UE au.VirtualLoops.Enabled).
    bool enabled = true;
    // audio.virtual.allowplaywhensilent다(UE bAllowPlayWhenSilent). 끄면 PlayWhenSilent를 Restart로
    // 본다.
    bool allowPlayWhenSilent = true;
    // 검사 간격 하한·상한(초)과 그 사이를 거리로 보간하는 길이(cm)다(UE
    // UpdateRate.Min·Max·PerfDistance).
    float updateMinSeconds = DefaultVirtualUpdateMinSeconds;
    float updateMaxSeconds = DefaultVirtualUpdateMaxSeconds;
    float perfDistance = DefaultVirtualPerfDistance;
    // 리스너가 묶음 사이에 이만큼(cm)보다 많이 움직이면 바로 검사한다(UE
    // ForceUpdateListenerMoveDistance).
    float forceUpdateDistance = DefaultVirtualForceUpdateDistance;
    // 최대 가청 거리가 이 값 이상이면 늘 들린다(UE au.MaxWorldDistance).
    float maxWorldDistance = MaxAudioWorldDistance;
};

// audio.occlusion.checkinterval 범위(초)다.
inline constexpr float MinOcclusionCheckSeconds = -1.0f;
inline constexpr float MaxOcclusionCheckSeconds = 60.0f;

// 차폐 설정이다(3.42.7절 — audio.occlusion.*, 묶음마다 읽는다).
struct OcclusionSettings {
    // audio.occlusion.disable(UE au.DisableOcclusion): 질의하지 않고 바로 차폐되지 않음으로 맞춘다.
    bool disabled = false;
    // 장치 mute(UE IsAudioDeviceMuted — ActiveSound.cpp:2178): 질의만 건너뛰고 지금 값은 둔다.
    bool muted = false;
    // 검사 간격(초 — audio.occlusion.checkinterval, UE DefaultOcclusionCheckInterval). 0보다 작으면
    // 첫 검사만이다.
    float checkIntervalSeconds = 0.1f;
    // 차폐 LPF를 0.25배 한다(audio.occlusion.filterscale — UE au.EnableOcclusionFilterScale).
    bool filterScale = false;
};

// 제어 → 게임 차폐 질의 요청이다(3.42.7절). 게임 쪽이 다음 프레임 시작에 scene의 공급자로 답한다.
struct OcclusionRequest {
    PlaybackHandle handle;
    // 재생 기록의 요청 순번이다(응답 명령이 그대로 돌려준다).
    uint32 sequence = 0;
    uint32 scene = 0;
    uint32 sceneEpoch = 0;
    Vec3d source;
    Vec3d listener;
    uint64 owner = 0;
};

// 사용자 볼륨 CVar 값이다(3.43.3절 — SoundUserVolume 색인, None은 1).
struct UserVolumeSettings {
    float values[SoundUserVolumeCount] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
};

// scene 리스너 스냅숏이다(바뀐 프레임에만).
struct SceneUpdate {
    uint32 index = 0;
    uint32 epoch = 0;
    AudioListenerPlace listener;
    // scene 일시정지(World 값 OR SetScenePaused — 3.44.1절)다.
    bool paused = false;
    // 리스너를 받았는지다(리버브 영역 질의 — 3.48.5절).
    bool listenerSet = false;
};

// scene의 기본 리버브와 영역 밖 안팎 설정이다(3.63.11절 AU11e — 빈 값이면 엔진 기본값을 쓴다).
struct SceneReverbDefaults {
    uint32 scene = 0;
    uint32 sceneEpoch = 0;
    Optional<ReverbSettingsValue> reverb;
    Optional<ZoneInteriorSettings> interior;
};

// 버스 실행 배수(3.45.8절 — 선형, UE SetSubmixOutputVolume·WetLevel·DryLevel)다. 바뀐 버스만
// 싣는다.
struct BusModifierUpdate {
    uint64 key = 0;
    float volume = 1.0f;
    float wet = 1.0f;
    float dry = 1.0f;
};

// 리버브 영역 표 증분이다(3.48.5절 — 게임 쪽 표가 원본).
enum class ReverbZoneUpdateKind : uint8 {
    Add,
    Shape,
    Value,
    Remove
};

struct ReverbZoneUpdate {
    ReverbZoneUpdateKind kind = ReverbZoneUpdateKind::Add;
    uint64 id = 0;
    uint32 scene = 0;
    uint32 sceneEpoch = 0;
    VolumeShape shape;
    ReverbZoneRef value;
};

// emitter 위치 스냅숏이다(등록·이동한 프레임에만).
struct EmitterUpdate {
    AudioEmitterId emitter;
    Vec3d position;
    Quatd rotation = Quatd::Identity();
};

// SoundGraph 출력 감시 결과다(3.57.44절 f7a1b — 제어 → 게임, 묶음마다 감시마다 하나). bits는 값
// 출력의 64비트 표현(hasValue일 때), triggers는 앞 묶음 뒤 trigger 수, ended면 재생이 끝났거나
// 교체로 출력이 사라졌다(그 뒤 기록 없음).
struct GraphWatchRecord {
    GraphOutputWatch watch;
    uint64 bits = 0;
    uint32 triggers = 0;
    bool hasValue = false;
    bool ended = false;
};

// ReplaceGraph 하나가 끝났다(3.60b.3절 — 제어 → 게임). 페이드가 끝났거나, voice가 없어 다음
// 인스턴스에 넘겼거나, 실패했다. 실패면 kept가 계속 도는 앞 프로그램이다(그래프가 아니었으면 null).
struct GraphReplaceRecord {
    PlaybackHandle handle;
    bool failed = false;
    SharedPtr<const soundgraph::SoundGraphProgram> kept;
};

struct ControlBatch {
    explicit ControlBatch(Allocator& allocator) noexcept
        : scenes(allocator), emitters(allocator), commands(allocator), busModifiers(allocator),
          sceneReverbDefaults(allocator), zoneUpdates(allocator), busMeters(allocator),
          signalBusMeters(allocator), events(allocator), subtitleStarts(allocator),
          occlusionRequests(allocator), beatCommands(allocator), beatEvents(allocator),
          modulationCommands(allocator), modulationValues(allocator), modulationNames(allocator),
          modulationMixEnded(allocator), modulationMixCaptures(allocator), graphWatches(allocator),
          graphReplaced(allocator), playbackSnapshots(allocator), listenerSnapshots(allocator),
          controlMixSnapshots(allocator) {
    }

    // 게임 → 제어. 스냅숏(scenes·emitters)을 명령보다 먼저 적용한다(같은 프레임에 등록하고 재생한
    // emitter가 위치를 가진다).
    Array<SceneUpdate> scenes;
    Array<EmitterUpdate> emitters;
    Array<ControlCommand> commands;
    float masterGain = 1.0f;
    // audio.concurrency.mindistancedelta(cm — StopFarthest 동거리 폭, 3.41.2절)다.
    float concurrencyMinDistanceDelta = 0.0f;
    // audio.virtual.* 값이다(3.41.3절 — 묶음마다 읽는다).
    VirtualizationSettings virtualization;
    GraphSettings graph;
    // 장치 전체 focus 배수와 audio.focus.initializeonfirstupdate다(3.42.5절).
    GlobalFocusSettings focus;
    bool focusInitializeOnFirstUpdate = true;
    OcclusionSettings occlusion;
    // 새 재생에 효과 체인을 건다(audio.effects.voices — 3.72.3절).
    bool voiceEffects = true;
    UserVolumeSettings userVolume;
    // 버스(3.45.8·3.45.9절): Master·BaseDefault 설정(바뀐 묶음에만 — 지금 값 전체)과 실행 배수.
    bool busSettingsChanged = false;
    MixBusRef masterBus;
    MixBusRef baseDefaultBus;
    Array<BusModifierUpdate> busModifiers;
    // 리버브(3.48.3·3.48.5절): 켠 리버브 최상위·기본 리버브(바뀐 묶음과 제어 첫 묶음에만 — 지금
    // 값 전체), 영역 표(zonesReset이면 비운 뒤 증분 — 첫 묶음은 전체), audio.reverb.multichannel.
    bool reverbChanged = false;
    bool reverbHasActivated = false;
    ReverbSettingsValue reverbActivated;
    float reverbActivatedPriority = 0.0f;
    ReverbSettingsValue reverbDefault;
    ZoneInteriorSettings interiorDefault;
    // scene마다의 기본값이다(reverbChanged면 가진 scene 전체).
    Array<SceneReverbDefaults> sceneReverbDefaults;
    bool zonesReset = false;
    Array<ReverbZoneUpdate> zoneUpdates;
    bool reverbMultichannel = true;
    // 진단(3.49절): 버스 meter 켜기(게임 → 제어), meter·캡처 결과(제어 → 게임)다.
    bool busMetering = false;
    // 실효 voice 상한(3.50.9절 — OnFrameEnd가 묶음마다 정한다). 0이면 제어 쪽이 이전 상한을 둔다
    // (OnFrameEnd를 거치지 않는 Drain 묶음 — Recycle이 0으로 되돌린다).
    uint32 voiceLimit = 0;
    Array<AudioBusMeterSample> busMeters;
    Array<AudioSignalBusMeterSample> signalBusMeters;
    bool captureCompleted = false;
    // 완료한 캡처에서 쓴 표본 수다(다 차면 버퍼 크기, 중단이면 그때까지 쓴 수).
    usize captureSamples = 0;
    bool captureRejected = false;
    ErrorCode captureError = ErrorCode::None;
    // 제어 → 게임.
    Array<PlaybackEvent> events;
    // voice를 받지 못해 소리 없이 진행하는 재생 가운데 자막을 띄울 것이다(재생마다 한 번 —
    // 3.59.3절).
    Array<PlaybackHandle> subtitleStarts;
    // 차폐 질의 요청이다(용량은 미리 잡고 넘치면 다음 묶음에 다시 낸다).
    Array<OcclusionRequest> occlusionRequests;
    AudioControlStats stats;
    // 박자 시계(3.52절 AU10a2): 게임 명령과 제어 쪽 이벤트·시계 스냅숏(묶음마다 전부 다시 쓴다).
    Array<engine_audio_detail::BeatControlCommand> beatCommands;
    Array<engine_audio_detail::BeatEventRecord> beatEvents;
    engine_audio_detail::BeatClockSnapshot beatClocks[MaxBeatClocks];
    // 모듈레이션(3.53.5절): 게임 → 제어 명령·CVar 값, 제어 → 게임 조회 값·믹스 끝 통지.
    Array<engine_audio_detail::ModulationCommand> modulationCommands;
    engine_audio_detail::ModulationSettings modulation;
    Array<engine_audio_detail::ModulationValueRecord> modulationValues;
    Array<engine_audio_detail::ModulationNameRecord> modulationNames;
    Array<engine_audio_detail::ModulationMixEnded> modulationMixEnded;
    Array<engine_audio_detail::ModulationMixCapture> modulationMixCaptures;
    // SoundGraph 출력 감시 결과(3.57.44절 f7a1b — 제어 → 게임)다.
    Array<GraphWatchRecord> graphWatches;
    // 끝난 그래프 교체다(재생마다 많아야 하나 — 끝나기 전의 ReplaceGraph는 Busy다).
    Array<GraphReplaceRecord> graphReplaced;
    // 들여다보기(3.61.3절): 켰는지와 바뀐 끄기·solo(게임 → 제어), 재생·듣는 자리·컨트롤 믹스(제어 →
    // 게임 — 켠 묶음은 게임이 용량을 미리 잡는다)다.
    bool inspecting = false;
    bool auditionChanged = false;
    SoundAudition audition;
    Array<AudioPlaybackSnapshot> playbackSnapshots;
    Array<AudioListenerSnapshot> listenerSnapshots;
    Array<AudioControlMixSnapshot> controlMixSnapshots;

    // 돌려받은 묶음을 다음 프레임에 쓰도록 비운다(용량은 둔다 — 사운드 참조는 여기서 놓는다).
    void Recycle() noexcept {
        scenes.Clear();
        emitters.Clear();
        commands.Clear();
        busModifiers.Clear();
        busSettingsChanged = false;
        reverbChanged = false;
        sceneReverbDefaults.Clear();
        zonesReset = false;
        zoneUpdates.Clear();
        busMeters.Clear();
        signalBusMeters.Clear();
        captureCompleted = false;
        captureSamples = 0;
        captureRejected = false;
        captureError = ErrorCode::None;
        masterBus = MixBusRef{};
        baseDefaultBus = MixBusRef{};
        events.Clear();
        voiceLimit = 0;
        beatCommands.Clear();
        beatEvents.Clear();
        occlusionRequests.Clear();
        modulationCommands.Clear();
        modulationValues.Clear();
        modulationNames.Clear();
        modulationMixEnded.Clear();
        modulationMixCaptures.Clear();
        graphWatches.Clear();
        graphReplaced.Clear();
        subtitleStarts.Clear();
        inspecting = false;
        auditionChanged = false;
        playbackSnapshots.Clear();
        listenerSnapshots.Clear();
        controlMixSnapshots.Clear();
    }
};

} // namespace rocks

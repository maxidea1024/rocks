#pragma once

#include <Audio/AudioFormat.h>
#include <Audio/DynamicsProcessor.h>
#include <Audio/Panner.h>
#include <Base/NumericLimits.h>
#include <Core/Math/Quaternion.h>

// 믹서 설정·handle·명령·파라미터·결과 형식이다(Docs/Design/AudioSystem 3.22절).
namespace rocks::audio {

// 블록 크기 Q의 기본값이다(계획 §18). 허용값은 64·128·256·512·1024다.
inline constexpr uint32 DefaultMixBlockFrames = 256;
inline constexpr uint32 MinMixBlockFrames = 64;
inline constexpr uint32 MaxMixBlockFrames = 1024;

// voice·clip 표 크기의 기본값과 상한이다.
inline constexpr uint32 DefaultMaxVoices = 128;
inline constexpr uint32 MaxMixerVoices = 1024;
inline constexpr uint32 DefaultMaxClips = 256;
inline constexpr uint32 MaxMixerClips = 65536;

// 한 블록을 명령 offset으로 나눈 구간 수의 상한이다(3.3절 AD16).
inline constexpr uint32 MaxBlockSegments = 16;

// clip의 채널 수 상한과 원본 rate 범위다. 채널 수는 1·2·4·6·8이고 배치는 채널 수로 정한다
// (ClipLayoutForChannels — 3.50.2절).
inline constexpr uint32 MaxClipChannels = 8;
// 스트림 clip(링)의 채널 수 상한과, 스트림 서비스 좁은 풀 링의 채널 수다(3.50.7절 — 2채널
// 초과는 8채널 넓은 풀).
inline constexpr uint32 MaxStreamChannels = 8;
inline constexpr uint32 NarrowStreamChannels = 2;
inline constexpr uint32 MinClipSampleRate = 1000;
// 생성기 FIFO 용량(frame)이다(3.57.8절): 소비 뒤 FIFO 앞이 늘 voice cursor라 믹서 조각 하나의
// 입력(resampler 앞 읽기 포함 ≤ MaxBlockFrames)이면 된다.
inline constexpr uint32 GeneratorFifoFrames = MaxBlockFrames;
inline constexpr uint32 MaxClipSampleRate = 384000;

// voice 파라미터 범위다. pitch는 UE GlobalMin/MaxPitchScale 기본값이다.
inline constexpr float MaxVoiceGain = 4.0f;

// attenuationGain(거리 감쇠 × 차폐 볼륨)의 상한이다(감쇠는 키우지 않는다).
inline constexpr float MaxAttenuationGain = 1.0f;

// 마스터 이득의 상한과 기본값이다(SetMasterGain).
inline constexpr float MaxMasterGain = 4.0f;
inline constexpr float DefaultMasterGain = 1.0f;
inline constexpr float MinPitch = 0.4f;
inline constexpr float MaxPitch = 2.0f;

// 제어 쪽 기본값이다. stop fade는 UE au.SourceFadeMin(512 frame)이다.
inline constexpr uint32 DefaultStopFadeFrames = 512;
inline constexpr uint32 DefaultParamRampFrames = 256;

// voice 효과다(3.72.2절): voice 하나의 효과 수, 받을 수 있는 채널 수, 칸 수의 기본값과 상한, 꼬리
// 길이 상한의 기본값(48 kHz에서 30초)이다.
inline constexpr uint32 MaxVoiceEffects = 8;
inline constexpr uint32 MaxVoiceEffectChannels = 2;
inline constexpr uint32 DefaultMaxVoiceEffects = 256;
inline constexpr uint32 MaxMixerVoiceEffects = 4096;
inline constexpr uint32 DefaultMaxTailFrames = 1440000;
// 꼬리가 끝났다고 보는 크기(−96 dB, UE ENVELOPE_TAIL_THRESHOLD)다.
inline constexpr float VoiceTailSilence = 1.58489e-5f;
// 게시 ramp 길이 상한(frame — 0.1 s × 192 kHz, 모듈레이션 묶음 간격 ramp — 3.53.5절)이다.
inline constexpr uint32 MaxParamRampFrames = 19200;

// 장면 일시정지의 fade 길이다(3.44.5절 — 0에서 1까지 전체 길이, 중간에서 바뀌면 남은 비율만큼).
inline constexpr uint32 PauseFadeFrames = 64;

// 버스 칸 수의 기본값과 상한이다(3.45.3절, Master 칸 포함).
inline constexpr uint32 DefaultMaxBuses = 64;
inline constexpr uint32 MaxMixerBuses = 256;

// voice 하나의 send 수 상한(기본 버스 send 포함)과, 빠지는 중인 칸까지 센 RT 칸 수다(3.45.5절).
inline constexpr uint32 MaxVoiceSends = 8;
inline constexpr uint32 MaxVoiceSendSlots = 16;

// 채택되지 않은 plan 수의 상한이다(3.5절·3.45.4절). plan 버퍼는 이것보다 하나 많다.
inline constexpr uint32 MaxPendingPlans = 2;

// 버스 gain(output·wet·dry, 선형)의 상한이다.
inline constexpr float MaxBusGain = 4.0f;

// send 필터 차단 주파수 범위다(UE FSoundSubmixSendInfoBase LPFCutoff·HPFCutoff).
inline constexpr float MinSendFilterHz = 20.0f;
inline constexpr float MaxSendFilterHz = 20000.0f;

// dry 경로를 건너뛰는 판정 허용치다(UE FMath::IsNearlyZero·IsNearlyEqual 기본 UE_SMALL_NUMBER —
// 3.45.3절).
inline constexpr float NegligibleBusGain = 1.0e-8f;

// 다음 블록 시작에 실행하라는 mixFrame 표지다. 호출자가 RenderBlock 전에 블록 시작 frame으로
// 바꾼다.
inline constexpr uint64 ImmediateMixFrame = NumericLimits<uint64>::Max();

// 아직 정해지지 않은 mix frame(시작 전·끝 전)이다.
inline constexpr uint64 UnsetMixFrame = NumericLimits<uint64>::Max();

// voice 슬롯 handle이다. generation 0은 무효다.
struct AudioVoiceHandle {
    uint32 index = 0;
    uint32 generation = 0;
};

class AudioStreamRing;
class AudioSpatializer;

} // namespace rocks::audio

namespace rocks::platform {

class RealtimeWakeSignal;

} // namespace rocks::platform

namespace rocks::audio {

// 스트림 원본이 시작하는 링 수위(frame)다(3.40.1절 시작 대기 — StreamRingMinFrames의 절반).
inline constexpr uint32 StreamStartFrames = 4096;

// 시작한 스트림이 굶는 중이라고 보는 링 수위(frame)다(3.46.9절). 채우기 깨우기 문턱(링 절반 =
// 시작 수위)보다 낮게 둬, 청크 경계의 보통 얻기는 Playback으로 남고 실제로 바닥나는 중인 얻기만
// Starving(Critical)이 된다.
inline constexpr uint32 StreamStarvingFrames = StreamStartFrames / 2;

// clip 표 handle이다. generation 0은 무효다.
struct AudioClipId {
    uint32 index = 0;
    uint32 generation = 0;
};

// 버스 칸 handle이다(3.45.3절). generation 0은 무효다. Master는 AudioMixer::MasterBus()다.
struct AudioBusHandle {
    uint32 index = 0;
    uint32 generation = 0;
};

// Master 칸의 색인과 generation이다(늘 plan에 있고 놓을 수 없다).
inline constexpr uint32 MasterBusIndex = 0;
inline constexpr uint32 MasterBusGeneration = 1;

// send를 갈라 내는 신호 지점이다(UE ESubmixSendStage — 3.45.5절). post는 필터·거리 감쇠 뒤, pre는
// 그 앞이다.
enum class AudioSendStage : uint8 {
    PostAttenuation,
    PreAttenuation
};

// voice 하나의 send다. 필터는 켰을 때만 [MinSendFilterHz, MaxSendFilterHz] 차단 주파수를 본다.
// 신호 버스(3.54.3절 AU10c — UE FMixerAudioBus)다: 칸 수, 채널 상한(1·2·4·6·8), voice당 신호 send
// 수, envelope follower 칸 수.
inline constexpr uint32 MaxSignalBuses = 64;
inline constexpr uint32 MaxSignalBusChannels = 8;
inline constexpr uint32 MaxSignalBusSends = 8;
inline constexpr uint32 MaxSignalBusFollowers = 64;

// 신호 버스 칸이다. generation 0은 무효다.
struct AudioSignalBusHandle {
    uint32 index = 0;
    uint32 generation = 0;

    bool IsValid() const noexcept {
        return generation != 0;
    }

    friend bool operator==(AudioSignalBusHandle left, AudioSignalBusHandle right) noexcept {
        return left.index == right.index && left.generation == right.generation;
    }
};

// 신호 send 지점이다(UE EBusSendType — 3.54.3절).
enum class AudioSignalStage : uint8 {
    // 리샘플 직후, 재생 gain 앞(정지 fade·일시정지 gain은 곱한다).
    PreEffect,
    // gain·fade·일시정지 gain 뒤, 필터 앞.
    PostEffect,
    // 필터·감쇠 뒤, pan 앞.
    PostAttenuation
};

// 신호 send 하나다(pan 없이 원본 채널 → 버스 채널 2D 채널 맵).
struct AudioSignalSend {
    AudioSignalBusHandle bus;
    float level = 1.0f;
    AudioSignalStage stage = AudioSignalStage::PostEffect;
    bool lowPassEnabled = false;
    float lowPassCutoffHz = MaxSendFilterHz;
    bool highPassEnabled = false;
    float highPassCutoffHz = MinSendFilterHz;
};

// 신호 버스를 원본으로 읽는 clip이다(채널 1·2, frameCount 0 = 무한 loop — 3.54.3절).
struct AudioSignalClipDesc {
    AudioSignalBusHandle bus;
    uint32 channelCount = 1;
    uint32 frameCount = 0;
};

// envelope follower 칸이다. generation 0은 무효다.
struct AudioSignalFollowerHandle {
    uint32 index = 0;
    uint32 generation = 0;

    bool IsValid() const noexcept {
        return generation != 0;
    }
};

// envelope follower 설정이다(UE FEnvelopeFollower peak·analog — attack·release 초 > 0, gain ≥ 0).
struct AudioSignalFollowerSettings {
    AudioSignalBusHandle bus;
    float attackSeconds = 0.010f;
    float releaseSeconds = 0.100f;
    float gain = 1.0f;
};

class AudioSignalPatchRing;

// 신호 버스 patch 칸 수다(3.57.44절 f7d — 그래프 Read·Write 노드마다 하나, 게임 쪽 듣기마다 하나).
inline constexpr uint32 MaxSignalPatches = 128;

// patch 방향이다: Read는 믹서가 버스 블록을 링에 쓰고, Write는 링에서 꺼내 버스에 더한다.
enum class AudioSignalPatchDirection : uint8 {
    Read,
    Write,
    // 버스 대신 최종 출력(limiter와 자르기 뒤)을 링에 쓴다(3.61.5절).
    Output
};

// 신호 버스 patch 칸이다. generation 0은 무효다.
struct AudioSignalPatchHandle {
    uint32 index = 0;
    uint32 generation = 0;

    bool IsValid() const noexcept {
        return generation != 0;
    }
};

// patch 설정이다(링은 호출자 소유 — ReleaseSignalPatch가 알려 준 mix frame까지 살아야 한다).
struct AudioSignalPatchDesc {
    // Output이면 쓰지 않는다.
    AudioSignalBusHandle bus;
    AudioSignalPatchDirection direction = AudioSignalPatchDirection::Read;
    AudioSignalPatchRing* ring = nullptr;
};

struct AudioVoiceSend {
    AudioBusHandle bus;
    float level = 1.0f;
    AudioSendStage stage = AudioSendStage::PostAttenuation;
    bool lowPassEnabled = false;
    float lowPassCutoffHz = MaxSendFilterHz;
    bool highPassEnabled = false;
    float highPassCutoffHz = MinSendFilterHz;
};

// voice 라우팅이다(3.45.5절). 기본 버스 send도 한 칸이다. 같은 버스가 둘 이상이면 안 된다.
struct AudioVoiceRoute {
    uint32 sendCount = 0;
    AudioVoiceSend sends[MaxVoiceSends] = {};
    // 신호 버스 send(3.54.3절 — 같은 버스·지점 둘은 안 된다)다.
    uint32 signalSendCount = 0;
    AudioSignalSend signalSends[MaxSignalBusSends] = {};
};

// 버스 하나의 meter다(3.49.3절 — 마지막 ResetBusMeters 이후 처리한 블록의 출력 y에 대해 peak =
// max |y|, rms = √(모든 채널·frame 표본의 평균 제곱)). 건너뛴 칸은 누적을 그대로 둔다. 신호 버스는
// 그 블록에 모인 소리를 잰다.
struct AudioBusMeter {
    float peak = 0.0f;
    float rms = 0.0f;
};

// 버스 파라미터다(선형, [0, MaxBusGain] — 3.45.3절). 버스 출력 = output × (wet 경로 + dry × 입력).
// wet은 효과 체인(AU7g)이 있을 때만 건다.
struct AudioBusParams {
    float outputGain = 1.0f;
    float wetGain = 1.0f;
    float dryGain = 0.0f;
    // 이 값으로 옮기는 ramp 길이(frame — 0이면 한 블록)다. 모듈레이터가 걸린 버스는 묶음 간격으로
    // 둬 계단 없이 잇는다(3.53.5절). 상한 MaxParamRampFrames로 자른다.
    uint32 rampFrames = 0;
};

// 버스 효과 칸 수의 기본값과 상한이다(3.47.6절).
inline constexpr uint32 DefaultMaxEffects = 128;
inline constexpr uint32 MaxMixerEffects = 1024;

// 버스 하나의 효과 체인 수(기본 + 교차 페이드 재정의), 체인 하나의 효과 수, plan 하나의 key 버퍼
// 수다(3.47.6절).
inline constexpr uint32 MaxBusEffectChains = 4;
inline constexpr uint32 MaxBusEffects = 8;
inline constexpr uint32 MaxKeyBuses = 8;

// 자동 비활성 기본 길이(UE AutoDisableTime 0.1 s × 48 kHz)와 무음 판정 허용치(UE SMALL_NUMBER —
// IsAudioBufferSilent)다.
inline constexpr uint32 DefaultAutoDisableFrames = 4800;
inline constexpr float BusSilenceThreshold = 1.0e-8f;

// 믹서 효과 칸 handle이다(generation 0은 무효).
struct AudioEffectHandle {
    uint32 index = 0;
    uint32 generation = 0;

    bool IsValid() const noexcept {
        return generation != 0;
    }
};

// voice 하나에 거는 효과 체인이다(3.72.2절, UE FMixerSourceVoiceInitParams::SourceEffectChain).
// 앞에서부터 차례로 걸린다.
struct AudioVoiceEffects {
    uint32 count = 0;
    AudioEffectHandle effects[MaxVoiceEffects];
    // bit가 켜진 효과는 건너뛴다(재생 중에는 AudioMixer::PublishVoiceEffectBypass로 바꾼다).
    uint32 bypassMask = 0;
    // 원본이 끝나거나 멈춘 뒤에도 메아리와 잔향을 마저 낸다(UE bPlayEffectChainTails). 거짓이면
    // 짧게 줄이고 끝낸다.
    bool playTails = false;
};

// 버스 효과 체인 하나다(3.47.6절). id는 버스 안에서 체인을 가리고(같은 id면 fade 상태를 잇는다),
// keys[i]가 유효하면 효과 i(dynamics)의 외부 key 버스다. fadeTarget은 [0, 1]이고 fadeFrames 동안
// ramp한다(0이면 바로 — 새 체인은 0에서 시작).
struct AudioBusEffectChain {
    uint32 id = 0;
    uint32 effectCount = 0;
    AudioEffectHandle effects[MaxBusEffects];
    AudioBusHandle keys[MaxBusEffects];
    float fadeTarget = 1.0f;
    uint32 fadeFrames = 0;
};

// 버스 하나의 효과 묶음이다(앞 chainCount개 체인, 자동 비활성 — UE bAutoDisable·AutoDisableTime).
struct AudioBusEffects {
    uint32 chainCount = 0;
    AudioBusEffectChain chains[MaxBusEffectChains];
    bool autoDisable = true;
    uint32 autoDisableFrames = DefaultAutoDisableFrames;
};

// 버스 형식이다(3.55.3절). Ambisonics는 내부 4채널 FOA(ACN)인 청자 기준 장이다 — 효과 체인·key·
// 스피커 버스의 부모가 될 수 없고, 부모가 스피커 버스면 회전 없는 가상 decode로 더한다.
enum class AudioBusFormat : uint8 {
    Speakers,
    Ambisonics
};

// plan의 버스 연결이다(3.45.4절). parent는 Master거나 같은 plan의 다른 버스다. initialParams는 이
// generation이 처음 plan에 들어올 때 ramp 없이 쓰는 값이다. effects는 효과 체인이다(3.47.6절).
struct AudioBusLink {
    AudioBusHandle bus;
    AudioBusHandle parent;
    AudioBusParams initialParams;
    AudioBusEffects effects;
    AudioBusFormat format = AudioBusFormat::Speakers;
};

// 소유하지 않는 planar float PCM이다. 메모리는 UnregisterClip이 성공할 때까지 살아 있어야 한다.
// loopBegin·loopEnd가 둘 다 0이면 loop 구간은 clip 전체다.
struct AudioClipDesc {
    const float* channels[MaxClipChannels] = {};
    uint32 channelCount = 0;
    uint32 frameCount = 0;
    uint32 sampleRate = 0;
    uint32 loopBegin = 0;
    uint32 loopEnd = 0;
};

// 스트림 clip이다(3.40.1절). ring은 RegisterStreamClip이 성공한 뒤 UnregisterClip이 성공할 때까지
// 살아 있어야 한다. 링의 첫 frame은 startFrame이고, 생산자가 재생 순서대로(loop면 loop 구간을
// 감아서) 쓴다. startFrame·loop는 PreparePlay에 같은 값을 넘겨야 한다(생산자와 RT가 같은 값을 쓰게
// 한 곳에 둔다). loopBegin·loopEnd가 둘 다 0이면 loop 구간은 clip 전체다.
struct AudioStreamClipDesc {
    AudioStreamRing* ring = nullptr;
    uint32 channelCount = 0;
    uint32 frameCount = 0;
    uint32 sampleRate = 0;
    uint32 loopBegin = 0;
    uint32 loopEnd = 0;
    uint32 startFrame = 0;
    bool loop = false;
    // 굶음 정책(3.46.11절): skipStarvation이면 굶은 시간만큼 원본 위치를 건너뛴다(Skip). startNow면
    // 시작 수위를 기다리지 않고 Play가 적용된 블록에서 시작하고, 처음 PCM이 올 때까지는
    // skipStarvation과 상관없이 건너뛴다(SkipToNow).
    bool skipStarvation = false;
    bool startNow = false;
};

enum class AudioPanMode : uint8 {
    // 2D 채널 맵(UE Create2DChannelMap — mono는 앞 두 칸 0.5, stereo는 L→L·R→R, 다채널은 AC-3
    // downmix, 3.50.4절).
    Direct,
    // 방위각 equal-power(3.20.6절). mono clip은 azimuthDegrees 하나, stereo clip은 L 채널
    // azimuthDegrees·R 채널 rightAzimuthDegrees(stereo spread — 3.42.6절). 3채널 이상 clip은 2D
    // 채널 맵으로 바꾼다(UE IsUsing3DPanning — 3.50.4절, 바꾼 수는 clampedParams).
    Azimuth,
    // 4채널 FOA 원천을 soundfieldRotation으로 돌려 가상 decode한다(3.55.3절). 4채널이 아닌 clip은
    // Direct로 바꾼다(clampedParams).
    Soundfield
};

// voice 파라미터다. 분류·사용자·동시 발음 gain은 제어 쪽이 gain에 곱해 넣고, 거리 감쇠 × 차폐
// 볼륨은 attenuationGain이다(3.45.5절).
struct AudioVoiceParams {
    float gain = 1.0f;
    float pitch = 1.0f;
    AudioPanMode panMode = AudioPanMode::Direct;
    float azimuthDegrees = 0.0f;
    float rightAzimuthDegrees = 0.0f;
    // 청자 기준 앙각(도, 위가 +)이다. 앰비소닉 버스 인코드 send만 쓴다(방위각 패닝은 수평이다).
    float elevationDegrees = 0.0f;
    // Soundfield decode 회전(청자 × 원천)이다. 정규화할 수 없으면 항등으로 바꾼다(clampedParams).
    Quat soundfieldRotation;
    float nonSpatializedAmount = 0.0f;
    // 비공간화 비율로 섞는 이득의 배치다(3.42.6절).
    AudioOmniMode omniMode = AudioOmniMode::OmniDirectional;
    float lowPassCutoffHz = 20000.0f;
    float highPassCutoffHz = 0.0f;
    // 거리 감쇠 × 차폐 볼륨이다([0, 1] — 3.45.5절). LPF·HPF 뒤에 건다(post 신호). gain은 그
    // 앞에 건다(pre 신호).
    float attenuationGain = 1.0f;
    // voice 효과 뒤에 거는 이득이다([0, MaxVoiceGain] — 3.72.2절). gain은 효과 앞이라 원본이 끝난
    // 뒤의 꼬리에는 들리지 않는다. 음소거처럼 꼬리까지 줄일 것은 여기에 둔다. 효과가 없으면 gain에
    // 곱한 것과 같다.
    float outputGain = 1.0f;
    // mono clip의 2D 재생을 center 칸에만 보낸다(center가 있는 출력에서 — UE SoundClass
    // bCenterChannelOnly, 3.50.4절). 방위각 패닝·2채널 이상 clip에는 영향이 없다.
    bool centerChannelOnly = false;
    // 이 값으로 옮기는 ramp 길이(frame — 0이면 DefaultParamRampFrames)다. 모듈레이터가 걸린 재생은
    // 묶음 간격으로 둬 계단 없이 잇는다(3.53.5절). 상한 MaxParamRampFrames로 자른다.
    uint32 rampFrames = 0;
    // 장면 일시정지다(3.44.5절). 켜지면 PauseFadeFrames 동안 줄인 뒤 원본을 읽지 않고(출력 0),
    // 꺼지면 같은 길이로 이어 낸다. 시작 전 voice는 시작을 미룬다. 정지 중 voice는 일시정지되면
    // 소리 없이 정지 fade만 마친다.
    bool paused = false;
};

// 정지가 효과의 꼬리(메아리·잔향)를 남기는지다(3.72.2절).
enum class AudioStopTail : uint8 {
    // 원본만 fade로 끝내고, 꼬리를 내는 voice(AudioVoiceEffects::playTails)면 꼬리를 마저 낸다.
    Play,
    // 꼬리까지 fade로 끝낸다. voice를 빼앗거나 가상화할 때 쓴다.
    Cut
};

enum class AudioRtCommandType : uint8 {
    Play,
    Stop,
    SetParams,
    SetMasterGain
};

inline constexpr uint32 AudioRtCommandTypeCount = 4;

// 믹서에 넘기는 고정 크기 POD 명령이다(3.5.2절). 문자열·소유 포인터를 담지 않는다. 제어
// API(PreparePlay· MakeStop·MakeSetParams·MakeSetMasterGain)가 만들고 sequence를 매긴다. 손으로
// 채운 명령은 시험 전용이다.
// - Play: params가 초기 파라미터, clip 묶음(clipIndex·startFrame·loop)과 제출 시점의 stopAllEpoch를
// 싣는다.
// - Stop: fadeFrames(0이면 그 frame에서 바로 끝).
// - SetParams: params와 rampFrames.
// - SetMasterGain: masterGain(선형)과 rampFrames.
struct AudioRtCommand {
    AudioRtCommandType type = AudioRtCommandType::Play;
    AudioVoiceHandle voice;
    uint64 mixFrame = ImmediateMixFrame;
    uint64 sequence = 0;
    AudioVoiceParams params;
    uint32 rampFrames = DefaultParamRampFrames;
    uint32 fadeFrames = DefaultStopFadeFrames;
    float masterGain = DefaultMasterGain;
    uint32 clipIndex = NumericLimits<uint32>::Max();
    uint32 startFrame = 0;
    bool loop = false;
    uint32 stopAllEpoch = 0;
    // plugin voice로 시작한다(3.55.2절 — PreparePlay가 plugin·채널 수를 검사했다).
    bool spatialize = false;
    // Stop이 효과의 꼬리를 남기는지다(3.72.2절).
    AudioStopTail stopTail = AudioStopTail::Play;
};

enum class AudioVoiceState : uint8 {
    Idle,
    Reserved,
    Prepared,
    Playing,
    Stopping,
    Finished
};

enum class AudioVoiceEndReason : uint8 {
    None,
    NaturalEnd,
    // Stop 명령·RequestStop.
    Stopped,
    // StopAll(장치 stop-all epoch).
    StoppedAll,
    // clip 묶음이 잘못된 Play(제어 API를 거치지 않은 손 명령).
    StartFailed,
    // 스트림 링이 Failed이거나 Ended인데 남은 PCM이 모자람(3.40.1절).
    StreamFailed
};

// QueryVoice 결과다. 제어 쪽은 RT의 Stopping을 따로 보지 못하므로 재생 중이면 Playing이다.
struct AudioVoiceStatus {
    AudioVoiceState state = AudioVoiceState::Idle;
    uint64 startMixFrame = UnsetMixFrame;
    uint64 endMixFrame = UnsetMixFrame;
    AudioVoiceEndReason endReason = AudioVoiceEndReason::None;
    // terminal을 게시한 블록의 끝 frame이다. CompletedMixFrame()이 이 값에 닿아야 voice를 놓을 수
    // 있다.
    uint64 releaseMixFrame = UnsetMixFrame;
    // 일시정지로 원본을 읽지 않은 누적 mix frame과 그 값이 맞는 frame, 그 frame에 Paused였는지다
    // (3.44.5절). 이 수명에서 게시한 적이 없으면 unreadAsOfFrame이 UnsetMixFrame이다(누적 0).
    uint64 unreadFrames = 0;
    uint64 unreadAsOfFrame = UnsetMixFrame;
    bool pausedAtAsOf = false;
    // 읽지 않은 누적 seqlock을 MaxUnreadReadAttempts번 모두 찢어진 채로 읽었다(값을 모른다 — 0으로
    // 보지 말고 다음 조회에 다시 본다).
    bool unreadReadFailed = false;
    // 원본은 끝났고 효과의 꼬리만 나고 있다(3.72.2절 — Finished면 거짓).
    bool sourceEnded = false;
};

// CollectFinished가 돌려주는 terminal 기록이다.
struct AudioVoiceTerminal {
    AudioVoiceHandle voice;
    AudioVoiceEndReason reason = AudioVoiceEndReason::None;
    uint64 endMixFrame = UnsetMixFrame;
};

// 믹서 계수다(진단·시험).
struct AudioMixerCounters {
    uint64 lateCommands = 0;
    uint64 lateFrames = 0;
    uint64 deferredCommands = 0;
    uint64 staleCommands = 0;
    // 상태 표(3.22.4절)가 무시한 명령을 종류별로 센다. 색인은 AudioRtCommandType이다.
    uint64 ignoredCommands[AudioRtCommandTypeCount] = {};
    // 홀수 version·찢어진 읽기로 건너뛴 seqlock 읽기 수다.
    uint64 skippedSeqlockReads = 0;
    uint64 clampedParams = 0;
    uint64 nonFiniteSamples = 0;
    uint64 clippedSamples = 0;
    // 스트림 원본이 링에 PCM이 없어 무음으로 낸 frame 수와, 시작 수위를 기다린 frame
    // 수다(3.40.1절).
    uint64 streamStarvedFrames = 0;
    uint64 streamStartDelayFrames = 0;
    // 굶음 Skip으로 버린 원본 frame 수다(3.46.11절).
    uint64 streamSkippedFrames = 0;
    // 지금 일시정지로 원본을 읽지 않는(Paused·시작 미룸) voice 수다(누적이 아닌 현재값 — 3.44.5절).
    uint64 pausedVoices = 0;
    // 채택한 plan에 없는 버스로 가는 send를 건너뛴 수(계약 위반 방어 — 정상 0)와, send 칸이 넘쳐
    // 빠지는 중인 send를 끊은 수다(3.45.4·3.45.5절).
    uint64 staleBusSends = 0;
    // 놓인(다른 generation) 신호 버스로 간 신호 send·읽기 수다(3.54.3절 — 계약 위반 방어).
    uint64 staleSignalBusUses = 0;
    uint64 cutBusSends = 0;
    // 지금 채택한 plan의 버스 칸 수(Master 포함, 현재값)다.
    uint64 activeBuses = 0;
    // 효과 실행 누적 수, 지금 자동 비활성으로 건너뛴 효과 버스 수, 지금 plan의 효과 수(현재값)다
    // (3.47.6절).
    uint64 effectsProcessed = 0;
    uint64 disabledBuses = 0;
    uint64 activeEffects = 0;
    // 지금 plugin voice 수·Soundfield voice 수·plan의 앰비소닉 버스 수(현재값)와, 공간 파라미터
    // seqlock을 정해진 횟수 안에 못 읽어 지난 값을 쓴 수(누적)다(3.55절).
    uint64 spatializerVoices = 0;
    uint64 ambisonicVoices = 0;
    uint64 ambisonicBuses = 0;
    uint64 spatialParamsStale = 0;
    // 자동 비활성·fade 0으로 건너뛰었다가 다시 돌며 상태를 지운 효과 수(누적 — 3.56.2절)다.
    uint64 effectResets = 0;
};

// 마스터 limiter 기본 프리셋이다(3.22.7절): −1 dBFS, 지연 0, 즉시 어택, 100 ms 릴리스.
inline DynamicsSettings DefaultMasterLimiterSettings() noexcept {
    DynamicsSettings settings;
    settings.mode = DynamicsMode::Limiter;
    settings.thresholdDb = -1.0f;
    settings.kneeBandwidthDb = 0.0f;
    settings.peakMode = EnvelopePeakMode::Peak;
    settings.linkMode = DynamicsLinkMode::Peak;
    settings.attackMs = 0.0f;
    settings.releaseMs = 100.0f;
    settings.lookaheadMs = 0.0f;
    settings.analogMode = false;
    return settings;
}

struct AudioMixerConfig {
    uint32 sampleRate = DefaultMixSampleRate;
    ChannelLayout layout = ChannelLayout::Stereo;
    uint32 blockFrames = DefaultMixBlockFrames;
    uint32 maxVoices = DefaultMaxVoices;
    uint32 maxClips = DefaultMaxClips;
    // 버스 칸 수다([1, MaxMixerBuses], Master 포함 — 3.45.3절).
    uint32 maxBuses = DefaultMaxBuses;
    // 효과 칸 수다([1, MaxMixerEffects] — 3.47.6절).
    uint32 maxEffects = DefaultMaxEffects;
    // voice 효과 칸 수다([0, MaxMixerVoiceEffects] — 3.72.2절). 버스 효과 칸과 따로라 소리가 많아도
    // 버스의 효과가 자리를 잃지 않는다.
    uint32 maxVoiceEffects = DefaultMaxVoiceEffects;
    // 원본이 끝난 뒤 효과의 꼬리를 낼 수 있는 가장 긴 시간(frame)이다. 넘으면 짧게 내리고 끝낸다.
    uint32 maxTailFrames = DefaultMaxTailFrames;
    DynamicsSettings masterLimiter = DefaultMasterLimiterSettings();
    bool masterLimiterEnabled = true;
    // 스트림 링이 refill 수위(용량의 절반) 아래로 내려가면 블록 끝에 Signal할 신호다(디코드
    // 서비스가 기다린다 — 3.40.1절). null이면 알리지 않는다(Inline 시험). 믹서보다 오래 살아야
    // 한다.
    platform::RealtimeWakeSignal* streamRefillSignal = nullptr;
    // 공간화 plugin(3.55.2절)이다. null이면 없다. 믹서보다 오래 살아야 하고, TryCreate가
    // Initialize를 부른다(실패하면 TryCreate가 그 오류로 실패한다).
    AudioSpatializer* spatializer = nullptr;
};

// RenderBlock 결과다. consumedCommands는 commands 앞에서부터 소비한 수다.
struct RenderBlockResult {
    uint32 consumedCommands = 0;
};

} // namespace rocks::audio

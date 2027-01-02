#pragma once

#include <Audio/AudioBuffer.h>
#include <Audio/ControlModulationMath.h>
#include <Audio/DynamicsProcessor.h>
#include <Audio/OscillatorShapes.h>
#include <Core/Memory/UniquePtr.h>

// 버스와 소리에 거는 효과의 인터페이스와
// 파라미터다(Docs/Design/AudioSystem 3.47.3–3.47.4·3.72.4절). UE
// FSoundEffectSubmix·FSoundEffectSource와 그 설정에 해당한다.
// - 생성(CreateAudioEffect — 제어 쪽)이 모든 할당을 한다. SetParameters·Process·Reset은 AudioRT에서
//   무할당·무잠금이다.
// - 값 범위는 UE ClampMin/ClampMax를 검사로 옮긴다(범위 밖은 InvalidArgument — UE는 자른다).
//
// 사용 예(제어 쪽):
//   AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::Eq);
//   params.eq.bandCount = 1;
//   params.eq.bands[0] = {true, 1000.0f, 1.0f, 6.0f};
//   auto effect = CreateAudioEffect(params, 48000, 2, MaxBlockFrames, allocator);
//   effect.Value()->Process(input, nullptr, output);   // AudioRT
namespace rocks::audio {

enum class AudioEffectKind : uint8 {
    Eq,
    Dynamics,
    Delay,
    Reverb,
    // convolution 리버브(3.56절 — IR이 필요해 CreateConvolutionEffect로만 만든다).
    Convolution,
    Filter,
    Chorus,
    Phaser,
    BitCrusher,
    WaveShaper,
    Foldback,
    RingModulation,
    StereoDelay,
    MidSideSpreader,
    Panner
};

inline constexpr uint32 AudioEffectKindCount = 15;

// EQ 밴드 칸 수다(UE는 배열 길이 제한이 없다 — 07장).
inline constexpr uint32 MaxEqBands = 8;

// EQ 값 범위다(UE FSubmixEffectEQBand ClampMin/ClampMax).
inline constexpr float MinEqFrequency = 20.0f;
inline constexpr float MaxEqFrequency = 20000.0f;
inline constexpr float MinEqBandwidth = 0.1f;
inline constexpr float MaxEqBandwidth = 2.0f;
inline constexpr float MinEqGainDb = -90.0f;
inline constexpr float MaxEqGainDb = 20.0f;

// EQ 밴드다(UE FSubmixEffectEQBand 기본값).
struct EqBand {
    bool enabled = false;
    float frequency = 500.0f;
    float bandwidth = 2.0f;
    float gainDb = 0.0f;
};

// EQ 효과 값이다(UE FSubmixEffectSubmixEQSettings — 앞 bandCount개).
struct EqEffectParams {
    uint32 bandCount = 0;
    EqBand bands[MaxEqBands];
};

// dynamics 값 범위다(UE FSubmixEffectDynamicsProcessorSettings ClampMin/ClampMax — gain은 UI 범위만
// 있어 ±MaxDynamicsGainDb).
inline constexpr float MinDynamicsThresholdDb = -60.0f;
inline constexpr float MaxDynamicsThresholdDb = 0.0f;
inline constexpr float MinDynamicsEffectRatio = 1.0f;
inline constexpr float MaxDynamicsEffectRatio = 20.0f;
inline constexpr float MaxDynamicsKneeDb = 20.0f;
inline constexpr float MaxDynamicsLookaheadMs = 50.0f;
inline constexpr float MinDynamicsAttackMs = 1.0f;
inline constexpr float MaxDynamicsAttackMs = 300.0f;
inline constexpr float MinDynamicsReleaseMs = 20.0f;
inline constexpr float MaxDynamicsReleaseMs = 5000.0f;
inline constexpr float MinKeyShelfHz = 20.0f;
inline constexpr float MaxKeyShelfHz = 20000.0f;
inline constexpr float MinKeyShelfGainDb = -60.0f;
inline constexpr float MaxKeyShelfGainDb = 6.0f;

// dynamics 효과 값이다(UE FSubmixEffectDynamicsProcessorSettings 기본값 — MakeAudioEffectParams가
// 채운다). key 원천(Default·Bus)은 믹서가 고른다(AU7g2).
struct DynamicsEffectParams {
    DynamicsSettings settings;
    bool bypass = false;
};

// delay 값 범위와 하한이다(UE SubmixEffectDelay — MaximumDelayLength ClampMin 10, 길이 하한
// MinLengthDelaySec = 0.4를 ms로 쓴다. 상한 20000 ms는 UE UI 상한을 검사로 옮김).
inline constexpr float MinDelayMaximumMs = 10.0f;
inline constexpr float MaxDelayMaximumMs = 20000.0f;
inline constexpr float MinDelayMs = 0.4f;

// delay 효과 값이다(UE FSubmixEffectDelaySettings 기본값). maximumDelayMs는 생성 때 지연선 크기다
// (바꾸려면 효과를 새로 만든다 — UE도 재초기화).
struct DelayEffectParams {
    float maximumDelayMs = 2000.0f;
    float interpolationMs = 400.0f;
    float delayMs = 1000.0f;
};

// 리버브 다채널 출력 배치다(3.47.5절 — UE FPlateReverbFastSettings::EQuadBehavior, UE는 CVar로
// 고른다).
enum class ReverbQuadBehavior : uint8 {
    StereoOnly,
    QuadMatched,
    QuadFlipped
};

// 리버브 값 범위다(UE FSubmixEffectReverbSettings ClampMin/ClampMax).
inline constexpr float MaxReverbReflectionsDelay = 0.3f;
inline constexpr float MaxReverbReflectionsGain = 3.16f;
inline constexpr float MaxReverbLateDelay = 0.1f;
inline constexpr float MinReverbDecayTime = 0.1f;
inline constexpr float MaxReverbDecayTime = 20.0f;
inline constexpr float MinReverbDecayHfRatio = 0.1f;
inline constexpr float MaxReverbDecayHfRatio = 2.0f;
inline constexpr float MaxReverbLateGain = 10.0f;
inline constexpr float MaxReverbWetLevel = 10.0f;

// 리버브 효과 값이다(UE FSubmixEffectReverbSettings 필드·기본값 — gain은 UE 새 에셋 값 1, quad는
// UE CVar 기본 QuadMatched — 3.47.5절).
struct ReverbEffectParams {
    bool bypassEarlyReflections = false;
    float reflectionsDelay = 0.007f;
    float gainHf = 0.89f;
    float reflectionsGain = 0.05f;
    bool bypassLateReflections = false;
    float lateDelay = 0.1f;
    float decayTime = 1.49f;
    float density = 0.85f;
    float diffusion = 0.85f;
    float airAbsorptionGainHf = 0.994f;
    float decayHfRatio = 0.83f;
    float lateGain = 1.26f;
    float gain = 1.0f;
    float wetLevel = 0.3f;
    float dryLevel = 0.0f;
    bool bypass = false;
    ReverbQuadBehavior quad = ReverbQuadBehavior::QuadMatched;

    bool operator==(const ReverbEffectParams&) const noexcept = default;
};

// convolution 선형 이득의 상한이다(UE NormalizationVolumeDb·SurroundRearChannelBleedDb 상한 15 dB =
// 5.6234 — float 반올림 여유를 둔다).
inline constexpr float MaxConvolutionLinearGain = 5.6235f;

// convolution 효과 값이다(3.56.2절 — UE FSubmixEffectConvolutionReverbSettings를 선형으로).
// wet·dry는 [0, 1](UE dB [−96, 0]), normalizationGain은 IR normalizationVolumeDb의 선형값,
// rearBleed는 선형이고 음수면 위상 반전이다(UE bInvertRearChannelBleedPhase). 생성 때만 정하는 값은
// ConvolutionEffectLayout(ConvolutionEffect.h)이다.
struct ConvolutionEffectParams {
    float wetLevel = 1.0f;
    float dryLevel = 0.0f;
    float normalizationGain = 1.0f;
    float rearBleed = 0.0f;
    bool rearFlip = false;
    bool bypass = false;
};

// 필터 회로다(UE ESourceEffectFilterCircuit).
enum class FilterEffectCircuit : uint8 {
    OnePole,
    StateVariable,
    Ladder
};

// 필터 종류다(UE ESourceEffectFilterType). OnePole은 LowPass와 HighPass만, Ladder는 BandStop을 뺀
// 셋만 낸다. 나머지 짝은 InvalidArgument다(UE는 low-pass로 낸다 — 07장).
enum class FilterEffectType : uint8 {
    LowPass,
    HighPass,
    BandPass,
    BandStop
};

// 아래 효과의 값 범위다(UE ClampMin/ClampMax). UE에 상한이 없는 값은 유한하면 받고, 처리할 때
// Nyquist 등으로 자른다. 따로 적지 않은 비율(depth·feedback·wet·dry·spread)은 [0, 1]이다.
inline constexpr float MinFilterEffectCutoffHz = 20.0f;
inline constexpr float MinFilterEffectQ = 0.5f;
inline constexpr float MaxFilterEffectQ = 10.0f;
inline constexpr float MinBitCrusherSampleRate = 0.1f;
inline constexpr float MaxBitCrusherSampleRate = 96000.0f;
inline constexpr float MinBitCrusherBits = 1.0f;
inline constexpr float MaxBitCrusherBits = 24.0f;
inline constexpr float MinWaveShaperGainDb = -60.0f;
inline constexpr float MaxWaveShaperGainDb = 20.0f;
inline constexpr float MaxFoldbackInputGainDb = 60.0f;
inline constexpr float MinFoldbackThresholdDb = -90.0f;
inline constexpr float MaxFoldbackThresholdDb = 0.0f;
inline constexpr float MinFoldbackOutputGainDb = -90.0f;
inline constexpr float MaxFoldbackOutputGainDb = 20.0f;
inline constexpr float MinRingModulationHz = 5.0f;
// 오실레이터가 실제로 도는 범위다(UE FRingModulation::SetModulationFrequency).
inline constexpr double MinRingModulationOscillatorHz = 10.0;
inline constexpr double MaxRingModulationOscillatorHz = 10000.0;

// 필터 효과 값이다(UE FSourceEffectFilterSettings 기본값). 차단 주파수는 [80 Hz, 0.9 × Nyquist],
// q는 [1, 10]으로 잘라 쓴다(UE).
struct FilterEffectParams {
    FilterEffectCircuit circuit = FilterEffectCircuit::StateVariable;
    FilterEffectType type = FilterEffectType::LowPass;
    float cutoffHz = 800.0f;
    float q = 2.0f;
};

// chorus 효과 값이다(UE FSourceEffectChorusBaseSettings 기본값). depth 1이면 지연이 5–50 ms를
// 오간다. spread는 왼쪽과 오른쪽 LFO를 ∓10반음까지 벌린다.
struct ChorusEffectParams {
    float depth = 0.2f;
    float frequency = 2.0f;
    float feedback = 0.3f;
    float wetLevel = 0.5f;
    float dryLevel = 0.5f;
    float spread = 0.0f;
};

// phaser 효과 값이다(UE FSourceEffectPhaserSettings 기본값). quadraturePhase면 홀수 채널의 LFO가
// 90도 앞선다.
struct PhaserEffectParams {
    float wetLevel = 0.2f;
    float frequency = 2.0f;
    float feedback = 0.3f;
    ControlLfoShape shape = ControlLfoShape::Sine;
    bool quadraturePhase = false;
};

// bit crusher 효과 값이다(UE FSourceEffectBitCrusherBaseSettings 기본값).
struct BitCrusherEffectParams {
    float sampleRate = 8000.0f;
    float bitDepth = 8.0f;
};

// wave shaper 효과 값이다(UE FSourceEffectWaveShaperSettings 기본값). amount는 1보다 작으면 1이다.
struct WaveShaperEffectParams {
    float amount = 1.0f;
    float outputGainDb = 0.0f;
};

// foldback 왜곡 효과 값이다(UE FSourceEffectFoldbackDistortionSettings 기본값).
struct FoldbackEffectParams {
    float inputGainDb = 0.0f;
    float thresholdDb = -6.0f;
    float outputGainDb = -3.0f;
};

// ring modulation 효과 값이다(UE FSourceEffectRingModulationSettings 기본값). 출력은 dry·x +
// wet·depth·x·오실레이터다.
struct RingModulationEffectParams {
    OscShape shape = OscShape::Sine;
    float frequency = 100.0f;
    float depth = 0.5f;
    float dryLevel = 0.0f;
    float wetLevel = 1.0f;
};

// stereo delay가 되먹이는 길이다(UE EStereoDelaySourceEffect).
enum class StereoDelayMode : uint8 {
    Normal,
    // 입력의 좌우를 바꿔 넣는다.
    Cross,
    // 메아리가 좌우를 오간다.
    PingPong
};

// stereo delay의 필터 종류다(UE EStereoDelayFiltertype).
enum class StereoDelayFilterType : uint8 {
    LowPass,
    HighPass,
    BandPass,
    Notch
};

inline constexpr float MaxStereoDelayMs = 2000.0f;
inline constexpr float MinStereoDelayCutoffHz = 20.0f;
inline constexpr float MaxStereoDelayCutoffHz = 20000.0f;

// stereo delay 효과 값이다(UE FSourceEffectStereoDelaySettings 기본값). delayRatio([−1, 1])는
// 왼쪽을 (1 + ratio)배, 오른쪽을 (1 − ratio)배로 한다. 필터는 되먹임이 지나는 자리에 건다. 되먹임은
// 필터의 공명만큼 낮춘다(메아리가 커지지 않게).
struct StereoDelayEffectParams {
    StereoDelayMode mode = StereoDelayMode::PingPong;
    float delayMs = 500.0f;
    float feedback = 0.1f;
    float delayRatio = 0.2f;
    float wetLevel = 0.4f;
    float dryLevel = 1.0f;
    bool filterEnabled = false;
    StereoDelayFilterType filterType = StereoDelayFilterType::LowPass;
    float filterCutoffHz = 20000.0f;
    float filterQ = 2.0f;
};

// 두 채널이 뜻하는 것이다(UE EStereoChannelMode).
enum class StereoChannelMode : uint8 {
    MidSide,
    LeftRight
};

// mid-side 너비 효과 값이다(UE FSourceEffectMidSideSpreaderSettings 기본값). spread 0은 가운데만,
// 1은 양옆만, 0.5는 그대로다.
struct MidSideSpreaderEffectParams {
    float spread = 0.5f;
    StereoChannelMode input = StereoChannelMode::LeftRight;
    StereoChannelMode output = StereoChannelMode::LeftRight;
    bool equalPower = false;
};

// stereo panner 효과 값이다(UE FSourceEffectPannerSettings 기본값). 둘 다 [−1, 1]이다. spread 1은
// 그대로, −1은 좌우를 바꾼다. pan −1은 왼쪽이다. 가운데에서 3 dB 작다(같은 세기 법칙).
struct PannerEffectParams {
    float spread = 1.0f;
    float pan = 0.0f;
};

// 효과 값 묶음이다(kind의 칸만 쓴다 — 고정 크기 POD, 믹서 seqlock으로 넘긴다).
struct AudioEffectParams {
    AudioEffectKind kind = AudioEffectKind::Eq;
    EqEffectParams eq;
    DynamicsEffectParams dynamics;
    DelayEffectParams delay;
    ReverbEffectParams reverb;
    ConvolutionEffectParams convolution;
    FilterEffectParams filter;
    ChorusEffectParams chorus;
    PhaserEffectParams phaser;
    BitCrusherEffectParams bitCrusher;
    WaveShaperEffectParams waveShaper;
    FoldbackEffectParams foldback;
    RingModulationEffectParams ringModulation;
    StereoDelayEffectParams stereoDelay;
    MidSideSpreaderEffectParams midSideSpreader;
    PannerEffectParams panner;
};

// kind의 UE 기본값으로 채운 값이다.
ROCKS_AUDIO_API AudioEffectParams MakeAudioEffectParams(AudioEffectKind kind) noexcept;

// kind 칸의 값 범위를 본다(비유한·범위 밖·밴드 수 초과·알 수 없는 kind는 InvalidArgument).
ROCKS_AUDIO_API Result<void> ValidateAudioEffectParams(const AudioEffectParams& params) noexcept;

class ROCKS_AUDIO_API AudioEffect {
public:
    virtual ~AudioEffect() = default;

    virtual AudioEffectKind Kind() const noexcept = 0;

    // 새 값을 받는다(AudioRT — 무할당). params.kind가 Kind()와 같고 ValidateAudioEffectParams를
    // 통과한 값이어야 한다(아니면 assert). 생성 때만 정하는 값(delay maximumDelayMs)은 무시한다.
    virtual void SetParameters(const AudioEffectParams& params) noexcept = 0;

    // input을 처리해 output에 쓴다(겹치면 안 된다, frame 수가 같고 MaxBlockFrames 이하). input
    // 채널은 InputChannelOverride(0이면 생성 채널), output 채널은 생성 채널이다. key는 dynamics만
    // 본다(null = 입력이 key).
    virtual void Process(const PlanarConstView& input, const PlanarConstView* key,
                         const PlanarView& output) noexcept = 0;

    // 체인이 이 효과의 입력을 출력에 더하는 비율이다(UE GetDryLevel — 기본 0).
    virtual float DryLevel() const noexcept {
        return 0.0f;
    }

    // 원하는 입력 채널 수다(0 = 생성 채널 그대로 — UE GetDesiredInputChannelCountOverride).
    virtual uint32 InputChannelOverride() const noexcept {
        return 0;
    }

    // 생성 채널(출력 채널)과 한 번에 처리할 수 있는 최대 frame이다(믹서가 칸에 넣을 때 본다 —
    // 3.47.6절).
    virtual uint32 Channels() const noexcept = 0;
    virtual uint32 MaxFrames() const noexcept = 0;

    // 상태(필터·지연·엔벌로프)를 지운다. 믹서는 자동 비활성·fade 0으로 건너뛰었던 효과가 다시 돌
    // 때도 부른다(얼어 있던 상태가 옛 꼬리를 내지 않게 — 3.56.2절).
    virtual void Reset() noexcept = 0;

    // 입력이 끊긴 뒤 출력이 이어질 수 있는 frame 수다(convolution은 IR 길이 + 지연). 믹서는 버스
    // 자동 비활성 판정에 max(autoDisableFrames, 체인 효과 TailFrames)를 쓴다(IR 무음 구간에서
    // 꼬리가 끊기지 않게 — 3.56.2절). 기본 0(autoDisableFrames 그대로)이다. 생성 뒤 바뀌지 않는다.
    virtual uint32 TailFrames() const noexcept {
        return 0;
    }

    // 입력이 끊긴 뒤 소리와 소리 사이에 올 수 있는 가장 긴 조용한 시간(frame)이다. voice 효과의
    // 꼬리가 끝났는지 볼 때 쓴다(3.72.2절). delay면 지금 지연 길이다. AudioRT에서 부르며 값이 바뀔
    // 수 있다.
    virtual uint32 TailHoldFrames() const noexcept {
        return TailFrames();
    }
};

// 효과를 만든다(제어 쪽 — 할당). sampleRate는 IsValidMixSampleRate, channels는 1–MaxOutputChannels,
// maxFrames는 1–MaxBlockFrames다. 오류: 범위 밖·값 검사 실패·Convolution(IR 경로
// CreateConvolutionEffect를 쓴다) InvalidArgument, 할당 실패 OutOfMemory. allocator는 효과보다 오래
// 살아야 한다.
ROCKS_AUDIO_API Result<UniquePtr<AudioEffect>> CreateAudioEffect(const AudioEffectParams& params,
                                                                 uint32 sampleRate, uint32 channels,
                                                                 uint32 maxFrames,
                                                                 Allocator& allocator) noexcept;

} // namespace rocks::audio

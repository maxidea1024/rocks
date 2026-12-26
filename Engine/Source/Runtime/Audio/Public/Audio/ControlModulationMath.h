#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// 모듈레이션의 순수 계산이다(Docs/Design/AudioSystem 3.53절 AU10b — UE 5.8 AudioModulation 대응).
// 제어 매개변수의 정규화 ↔ 단위 변환과 섞기 함수, 믹스 단계 fade, 생성기(LFO·AD 엔벨로프) 한 걸음,
// patch 곡선, 버스 address 패턴을 다룬다. 값은 모두 정규화 영역(대개 [0, 1])이고, 시간은 초(dt —
// 제어 쪽 mix clock 증가분)다. Object·스레드와 무관하다(제어 쪽·오프라인 재현·시험).
//
// 사용 예:
//   ControlParameterValues volume = EngineDestinationParameter(ControlDestination::Volume);
//   float x = volume.defaultNormalized;
//   x = MixControlValues(volume.kind, x, busValue);           // 모듈레이터마다
//   x = MixControlValues(volume.kind, x, ControlUnitToNormalized(volume, baseDb));
//   const float gain = x;                                      // Volume 대상은 정규화 = 선형 gain
namespace rocks::audio {

// 제어 매개변수 종류다(UE USoundModulationParameter 하위 클래스 — 3.53.2절 표).
enum class ControlParameterKind : uint8 {
    // 기본(u = n, 곱).
    Linear,
    // lerp(unitMin, unitMax, n), 곱.
    Scaled,
    // 로그 주파수 [unitMin, unitMax], 곱.
    Frequency,
    // 로그 주파수 20–20000 고정, 곱.
    FilterFrequency,
    // 로그 주파수 20–20000, min.
    LowPass,
    // 로그 주파수 20–20000, max(기본 n 0).
    HighPass,
    // R·n − R/2, A + B − 0.5(기본 n 0.5).
    Bipolar,
    // dB, 곱.
    Volume,
    // lerp(unitMin, unitMax, n), A + B(기본 n 0).
    Additive
};

// 제어 매개변수 값이다(자산 스냅숏·엔진 대상 매개변수가 같은 모양을 쓴다).
struct ControlParameterValues {
    ControlParameterKind kind = ControlParameterKind::Linear;
    float defaultNormalized = 1.0f;
    bool clampToNormalizedRange = true;
    // Scaled·Frequency·Additive의 단위 범위다.
    float unitMin = 0.0f;
    float unitMax = 1.0f;
    // Bipolar의 단위 폭 R이다.
    float unitRange = 2.0f;
    // Volume의 dB 바닥·상한이다.
    float minVolumeDb = -100.0f;
    float volumeLimitDb = 20.0f;

    bool operator==(const ControlParameterValues&) const noexcept = default;
};

// 엔진 대상이다(UE FSoundModulationDefaultSettings 넷).
enum class ControlDestination : uint8 {
    Volume,
    Pitch,
    HighPass,
    LowPass
};

inline constexpr uint32 ControlDestinationCount = 4;

// 주파수 매개변수의 고정 범위다(UE MIN_FILTER_FREQUENCY·MAX_FILTER_FREQUENCY).
inline constexpr float ControlMinFilterFrequency = 20.0f;
inline constexpr float ControlMaxFilterFrequency = 20000.0f;
// Bipolar 단위 폭의 하한이다(UE ClampMin 1e-8).
inline constexpr float ControlMinUnitRange = 1e-8f;

// 종류의 생성자 기본값이다(HighPass·Additive 0, Bipolar 0.5, 나머지 1 — 단위 범위는 종류 기본).
ROCKS_AUDIO_API ControlParameterValues DefaultControlParameter(ControlParameterKind kind) noexcept;

// 엔진 대상 매개변수다(UE 설정에 자산이 없을 때의 대체값 — Volume −60 dB clamp, Pitch Bipolar 24,
// HighPass·LowPass 20–20000).
ROCKS_AUDIO_API ControlParameterValues
EngineDestinationParameter(ControlDestination destination) noexcept;

// 값 범위를 검사한다: 유한, Scaled unitMin ≠ unitMax 아니어도 됨(UE SMALL 보호), Frequency 0 <
// unitMin < unitMax, Additive 둘 다 ≥ 0, unitRange ≥ ControlMinUnitRange, minVolumeDb ≤ 0,
// volumeLimitDb ≥ minVolumeDb. 오류: InvalidArgument.
ROCKS_AUDIO_API Result<void>
ValidateControlParameter(const ControlParameterValues& values) noexcept;

// 정규화 n → 단위 u다(UE GetUnitConversionFunction).
ROCKS_AUDIO_API float ControlNormalizedToUnit(const ControlParameterValues& values,
                                              float normalized) noexcept;

// 단위 u → 정규화 n이다(UE GetNormalizedConversionFunction — 주파수·Volume은 범위로 자른다).
ROCKS_AUDIO_API float ControlUnitToNormalized(const ControlParameterValues& values,
                                              float unit) noexcept;

// 섞기 A ⊕ B다(UE GetMixFunction — 곱·min·max·합·Bipolar 합).
ROCKS_AUDIO_API float MixControlValues(ControlParameterKind kind, float left, float right) noexcept;

// 믹스 단계 fade 종류다(UE FSoundModulationMixValue::EActiveFade).
enum class ControlFade : uint8 {
    Attack,
    Release,
    Override
};

// 믹스 단계 값이다(UE FSoundModulationMixValue — 정규화 영역 선형 보간). 기본은 목표 1, attack·
// release 0.1 s, 현재 값 1이다.
struct ROCKS_AUDIO_API ControlMixValue {
    // 목표와 현재 값을 value로 둔다.
    void Reset(float value, float attackSeconds, float releaseSeconds) noexcept;
    // fade 종류를 바꾼다(같은 종류 재지정은 무시 — Override는 예외). seconds > 0이면 Attack·
    // Release 시간을 덮고, Override는 seconds ≥ 0(≈ 0 포함)이면 그 시간, 아니면 지금 보간
    // 시간(없으면 attack)을 쓴다.
    void SetFade(ControlFade fade, float seconds = -1.0f) noexcept;
    // 튐 있는 현재 값 설정이다(재시작용).
    void SetCurrent(float value) noexcept;
    // 지금 값이다(보간 시간이 0 이하면 목표).
    float Current() const noexcept;
    // dt초 진행한다(목표가 바뀌었으면 rate를 다시 구한다, 넘지 않는다).
    void Update(double seconds) noexcept;

    float target = 1.0f;
    float attackSeconds = 0.1f;
    float releaseSeconds = 0.1f;
    float value = 1.0f;
    float lerpSeconds = -1.0f;
    float lastTarget = -1.0f;
    float rate = 0.0f;
    ControlFade fade = ControlFade::Attack;

private:
    void UpdateRate() noexcept;
};

// LFO 모양이다(UE ESoundModulationLFOShape).
enum class ControlLfoShape : uint8 {
    Sine,
    UpSaw,
    DownSaw,
    Square,
    Triangle,
    Exponential,
    RandomSampleHold
};

// LFO 설정이다(UE USoundModulationGeneratorLFO 기본값).
struct ControlLfoSettings {
    ControlLfoShape shape = ControlLfoShape::Sine;
    float exponentialFactor = 3.5f;
    float width = 0.5f;
    float amplitude = 1.0f;
    float frequency = 1.0f;
    float offset = 0.0f;
    float phase = 0.0f;
    bool looping = true;

    bool operator==(const ControlLfoSettings&) const noexcept = default;
};

// LFO 상한이다(UE ClampMax 20 Hz).
inline constexpr float ControlLfoMaxFrequency = 20.0f;

// LFO 상태다. 첫 값은 1이다(UE 생성기 초기값).
struct ControlLfoState {
    double phase = 0.0;
    double loopCount = 0.0;
    double sinceRandom = 0.0;
    uint64 random = 0;
    float randomValue = 0.0f;
    float value = 1.0f;
    bool playing = true;
    bool randomDrawn = false;
};

// 설정 범위를 검사한다. 오류: InvalidArgument.
ROCKS_AUDIO_API Result<void> ValidateControlLfo(const ControlLfoSettings& settings) noexcept;

// 상태를 처음으로 되돌린다(위상 0, 재생, 난수 씨앗 seed).
ROCKS_AUDIO_API void ResetControlLfo(ControlLfoState& state, uint64 seed) noexcept;

// dt초 진행하고 값을 돌려준다(dt > 0이고 frequency > 0일 때만 진행 — 아니면 지난 값).
ROCKS_AUDIO_API float StepControlLfo(const ControlLfoSettings& settings, ControlLfoState& state,
                                     double seconds) noexcept;

// AD 엔벨로프 설정이다(UE USoundModulationGeneratorADEnvelope 기본값).
struct ControlAdSettings {
    float attackSeconds = 0.0f;
    float decaySeconds = 1.0f;
    float attackCurve = 1.0f;
    float decayCurve = 1.0f;
    bool looping = true;

    bool operator==(const ControlAdSettings&) const noexcept = default;
};

// AD 엔벨로프 상태다. 첫 값은 1이다.
struct ControlAdState {
    double seconds = 0.0;
    float value = 1.0f;
    bool ended = false;
};

// 설정 범위를 검사한다(시간 ≥ 0, 곡선 > 0, looping이면 attack + decay > 0 — UE는 그때 첫 값 1을
// 유지하는 뜻 없는 설정이라 거부한다). 오류: InvalidArgument.
ROCKS_AUDIO_API Result<void> ValidateControlAd(const ControlAdSettings& settings) noexcept;

// dt초 진행하고 값을 돌려준다(진행한 뒤 시각의 값).
ROCKS_AUDIO_API float StepControlAd(const ControlAdSettings& settings, ControlAdState& state,
                                    double seconds) noexcept;

// patch 곡선 종류다(UE EWaveTableCurve — Custom은 호출자가 평가).
enum class ControlCurveKind : uint8 {
    Linear,
    LinearInverse,
    Exp,
    ExpInverse,
    Log,
    Sin,
    SCurve,
    SinFull,
    Custom
};

inline constexpr float ControlCurveDefaultScalar = 2.5f;
inline constexpr float ControlCurveMinScalar = 0.1f;
inline constexpr float ControlCurveMaxScalar = 10.0f;

// 곡선 식을 적용한다(입력·출력 자르지 않음 — Log의 x ≤ 0은 유한하지 않은 값). Custom은 호출자가
// 평탄화 곡선으로 평가하며 여기에 넘기면 계약 위반(assert)이다.
ROCKS_AUDIO_API float ApplyControlCurve(ControlCurveKind kind, float scalar, float x) noexcept;

// 버스 address 패턴이 올바른지다(OSC 1.0 — `[`·`{`는 닫혀야 하고 겹칠 수 없으며, `/`·공백·`#`은
// 쓸 수 없다, 빈 `[]`·`{}` 거부). 빈 패턴은 올바르다(필터 없음).
ROCKS_AUDIO_API bool IsValidControlAddressPattern(StringView pattern) noexcept;

// 버스 address가 패턴과 맞는지다(OSC 1.0 전체 일치 — `?` 한 글자, `*` 아무 길이, `[abc]`·`[a-z]`·
// `[!..]` 한 글자, `{ab,cd}` 대안 중 하나, 대소문자 구분). 빈 패턴은 모두 맞는다(UE와 같다 — 필터
// 없음). UE FAudioAddressPattern::PartsMatch는 한쪽이 끝나면 맞음으로 보아 접두만 맞아도 되고 괄호
// 판정이 패턴 전체 색인을 보는 결함이 있어 따르지 않는다(07장). 올바르지 않은 패턴은 false다.
ROCKS_AUDIO_API bool MatchControlAddress(StringView pattern, StringView address) noexcept;

} // namespace rocks::audio

#pragma once

#include <Audio/WaveTable.h>

// WaveTable 표 만들기다(Docs/Design/AudioSystem 3.57.47절 f10a — UE 5.8 FWaveTableTransform·
// FImporter·GetWaveTableNumSamples 대응). bank 에셋(AudioAssets WaveTableBank)이 entry 설정에서
// 표를 만들 때 쓴다: 곡선 표(BuildWaveTableCurve), 원본 소리 표(BuildWaveTableFile), entry 표본
// 수(WaveTableEntrySamples). 결과는 정규화 float 표본이고, 비트 깊이 변환은 WaveTableData::Assign이
// 맡는다.
//
// 사용 예:
//   float samples[256];
//   float finalValue = 0.0f;
//   (void)BuildWaveTableCurve(WaveTableCurve::Sin, WaveTableDefaultScalar, true, {},
//                             Span<float>(samples), finalValue);
//   (void)table.Assign(WaveTableBitDepth::Pcm16, Span<const float>(samples), finalValue);
namespace rocks::audio {

// entry 곡선이다(UE EWaveTableCurve와 같은 순서). Shared·Custom은 호출자가 평가 함수를 준다
// (Shared는 쿠킹·로드 때 곡선 에셋을 평가한 함수). File은 BuildWaveTableFile로 만든다.
enum class WaveTableCurve : uint8 {
    Linear,
    LinearInverse,
    Exp,
    ExpInverse,
    Log,
    Sin,
    SinFull,
    SCurve,
    Shared,
    Custom,
    File
};

inline constexpr uint32 WaveTableCurveCount = 11;

// Exp·ExpInverse·Log 곡선 계수다(UE FWaveTableTransform::Scalar — 기본 2.5, [0.1, 10]).
inline constexpr float WaveTableDefaultScalar = 2.5f;
inline constexpr float WaveTableMinScalar = 0.1f;
inline constexpr float WaveTableMaxScalar = 10.0f;

// Custom·Shared 곡선 평가 함수다. evaluate는 x ∈ [0, 1]에서 곡선 값을 돌려준다.
struct WaveTableCurveEvaluator {
    float (*evaluate)(const void* context, float x) noexcept = nullptr;
    const void* context = nullptr;
};

// 곡선 표를 만든다. 표본 i(< N = out 길이)는 x = i / N의 곡선 값이고, finalValue는 같은 식의
// x = 1 값이다.
// - 단극: x를 [0, 1]로 자르고 ApplyControlCurve(곡선은 대응표로 바꾼다) 또는 평가 함수 뒤 [0, 1]로
//   자른다.
// - 양극: UE SampleCurveBipolar 식(Linear lerp(−1, 1, x), LinearInverse lerp(1, −1, x),
//   Exp x·10^(s(x−1)) − 0.5, ExpInverse (x−1)·10^(−sx) + 0.5, Log s·log10(x) + 0.5,
//   Sin sin(πx/2) − 0.5, SCurve 0.5·sin(πx − π/2), SinFull sin(2πx)) 또는 평가 함수 뒤 [−1, 1]로
//   자른다.
// - Log의 x = 0(−∞)은 자르기로 하한이 된다. finalValue도 같은 자르기를 거친다(UE는 Pcm16
//   finalValue를 두지 않고 Float는 하드코딩 상수를 쓴다 — 07장).
// 오류(InvalidArgument): out이 비었거나 MaxWaveTableEntrySamples 초과, File, Shared·Custom에 평가
// 함수 없음 또는 평가 값 NaN, scalar가 유한하지 않거나 [WaveTableMinScalar, WaveTableMaxScalar] 밖.
ROCKS_AUDIO_API Result<void> BuildWaveTableCurve(WaveTableCurve curve, float scalar, bool bipolar,
                                                 const WaveTableCurveEvaluator& evaluator,
                                                 Span<float> out, float& finalValue) noexcept;

// 원본 소리에서 표를 만들 때의 설정이다(UE FWaveTableSettings의 처리 몫 — 비율은 모두 [0, 1]).
struct WaveTableFileSettings {
    // 원본 구간을 읽기 시작하는 위상이다.
    float phase = 0.0f;
    // 원본 앞·뒤에서 덜어낼 비율이다.
    float top = 0.0f;
    float tail = 0.0f;
    // 표 앞·끝의 fade 비율이다.
    float fadeIn = 0.0f;
    float fadeOut = 0.0f;
    bool normalize = true;
    bool removeOffset = false;
};

// ⌊ratio·count⌋(float 곱)을 count − 1 이하로 자른 색인이다(UE RatioToIndex — count > 0,
// ratio ≥ 0).
ROCKS_AUDIO_API uint32 WaveTableRatioToIndex(float ratio, uint32 count) noexcept;

// 원본 표본 수에서 Top·Tail을 덜어낸 구간이다(UE GetEditSourceBounds).
struct WaveTableSourceRange {
    uint32 offset = 0;
    uint32 count = 0;
};

ROCKS_AUDIO_API WaveTableSourceRange WaveTableFileSourceRange(uint32 sourceSamples, float top,
                                                              float tail) noexcept;

// 원본 소리(정규화 float 표본)로 표를 만든다(UE FImporter). 원본 구간을 Cubic sampler(phase,
// freq 1)로 out 길이 L에 한 번 읽은 뒤:
// 1. removeOffset이거나 단극이면 평균을 뺀다.
// 2. normalize면 최대 절댓값으로 나눈다(0이면 그대로).
// 3. FadeIn: k < F = RatioToIndex(fadeIn, L)에 k/F를 곱한다.
// 4. FadeOut: s = RatioToIndex(1 − fadeOut, L), j ∈ [s, L)에 1 − (j − s)/(L − s)를 곱한다(UE는
//    표 끝을 한 표본 넘는다 — 07장).
// 5. 단극이면 절댓값 뒤 removeOffset이 아니면 평균을 다시 더한다.
// finalValue는 첫 표본이다(반복 표).
// 오류(InvalidArgument): out이 비었거나 MaxWaveTableEntrySamples 초과, 원본 구간이 빔(원본은 uint32
// 표본 수까지), 설정 비율이 유한하지 않거나 [0, 1] 밖.
ROCKS_AUDIO_API Result<void> BuildWaveTableFile(Span<const float> source,
                                                const WaveTableFileSettings& settings, bool bipolar,
                                                Span<float> out, float& finalValue) noexcept;

// bank 표본 방식이다(UE EWaveTableSamplingMode).
enum class WaveTableSampleMode : uint8 {
    FixedResolution,
    FixedSampleRate
};

// bank 해상도다(UE EWaveTableResolution — 값은 2의 지수, Maximum은 가장 긴 File 원본 구간과 4096 중
// 큰 쪽. UE 숨김 None은 두지 않는다).
enum class WaveTableResolution : uint8 {
    R8 = 3,
    R16,
    R32,
    R64,
    R128,
    R256,
    R512,
    R1024,
    R2048,
    R4096,
    Maximum
};

// 2의 거듭제곱 해상도 최댓값이다(UE Res_Max = 4096).
inline constexpr uint32 WaveTableMaxPowerOfTwoSamples = 4096;
// FixedSampleRate bank 표본률 범위다(UE ClampMin 1·ClampMax 48000).
inline constexpr uint32 WaveTableMinSampleRate = 1;
inline constexpr uint32 WaveTableMaxSampleRate = 48000;

// entry 표본 수 계산의 입력이다.
struct WaveTableSampleCountInput {
    WaveTableSampleMode mode = WaveTableSampleMode::FixedResolution;
    WaveTableResolution resolution = WaveTableResolution::R256;
    uint32 sampleRate = WaveTableMaxSampleRate;
    // bank의 File entry 원본 구간 표본 수 최댓값이다(Maximum 해상도 — File이 없으면 0).
    uint32 maxFileRangeSamples = 0;
    // entry가 File인지와 그 원본 구간 표본 수·원본 표본률이다.
    bool file = false;
    uint32 fileRangeSamples = 0;
    uint32 sourceSampleRate = WaveTableMaxSampleRate;
    // 곡선 entry의 길이(초 — FixedSampleRate)다.
    float duration = 1.0f;
};

// entry 표본 수다(UE GetWaveTableNumSamples): FixedSampleRate는 곡선이면 ⌊sampleRate·duration⌋
// (UE처럼 float 곱), File이면 ⌊fileRangeSamples·sampleRate / sourceSampleRate⌋(정수로 정확히 —
// UE는 float 비율을 곱한다, 07장). FixedResolution은 2^resolution,
// Maximum은 max(4096, maxFileRangeSamples)다.
// 오류(InvalidArgument): 결과가 0이거나 MaxWaveTableEntrySamples 초과, sampleRate가
// [WaveTableMinSampleRate, WaveTableMaxSampleRate] 밖, sourceSampleRate 0, duration이 유한하지
// 않음, resolution이 정의 밖.
ROCKS_AUDIO_API Result<uint32>
WaveTableEntrySamples(const WaveTableSampleCountInput& input) noexcept;

} // namespace rocks::audio

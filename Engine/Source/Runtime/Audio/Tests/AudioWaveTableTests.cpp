#include <Audio/WaveTable.h>
#include <Audio/WaveTableBuild.h>
#include <Audio/WaveTableSampler.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// AU10f10a WaveTable 핵심 시험이다(Docs/Design/AudioSystem 3.57.47절): 표 데이터·Pcm16 변환·byte
// 왕복, 보간 셋(감기·음수 색인·Catmull-Rom — 비트 깊이 같은 결과), sampler freq·phase·phaseMod·
// 음의 freq·amplitude, sync 색인과 다음 블록 연속, one-shot 끝(누적 색인·phase 무관·sync frame·
// Reset), 단일 표본 mode 넷·끝 구간·phase 1·음수 phase, 곡선 양극·단극 값·자르기·Log 0·finalValue,
// File 처리(Top·Tail·normalize·removeOffset·fade·단극·Cubic 다시 읽기), 표본 수 규칙. 기대값은 UE
// 식(고친 결함 제외)으로 손으로 계산했다.
using namespace rocks;
namespace audio_wave_table_tests_file {

using namespace rocks::audio;

namespace {

bool Near(double left, double right, double tolerance = 1e-4) noexcept {
    return platform::PlatformMath::Abs(left - right) < tolerance;
}

// [0, 1, 0, −1] 표(N = 4)다.
constexpr float Diamond[] = {0.0f, 1.0f, 0.0f, -1.0f};

WaveTableView FloatView(const float* data, uint32 count, float finalValue = 0.0f) noexcept {
    WaveTableView view;
    view.data = data;
    view.count = count;
    view.bitDepth = WaveTableBitDepth::Float;
    view.finalValue = finalValue;
    return view;
}

template <usize Count>
bool Matches(const float* actual, const float (&expected)[Count],
             double tolerance = 1e-4) noexcept {
    for (usize i = 0; i < Count; ++i) {
        if (!Near(actual[i], expected[i], tolerance)) {
            return false;
        }
    }

    return true;
}

float EvaluateDouble(const void*, float x) noexcept {
    return 2.0f * x;
}

float EvaluateNan(const void*, float) noexcept {
    return platform::PlatformMath::Sqrt(-1.0f);
}

} // namespace

// 표 데이터: Pcm16 변환(자르기·0 쪽 버림·NaN 0), byte 왕복, 잘못된 byte 수·finalValue.
TEST(AudioWaveTable_DataAndView) {
    CHECK(WaveTableFloatToPcm16(1.0f) == 32767);
    CHECK(WaveTableFloatToPcm16(2.0f) == 32767);
    CHECK(WaveTableFloatToPcm16(-0.5f) == -16383);
    CHECK(WaveTableFloatToPcm16(0.5f) == 16383);
    CHECK(WaveTableFloatToPcm16(platform::PlatformMath::Sqrt(-1.0f)) == 0);

    SystemAllocator allocator;
    WaveTableData table(allocator);
    CHECK(table.View().IsEmpty());
    const float samples[] = {0.0f, 1.0f, -1.0f, 0.5f, 2.0f};
    REQUIRE(table.Assign(WaveTableBitDepth::Pcm16, Span<const float>(samples), 0.25f));
    const WaveTableView view = table.View();
    CHECK(view.count == 5 && view.bitDepth == WaveTableBitDepth::Pcm16 && view.finalValue == 0.25f);
    CHECK(view.Sample(1) == 1.0f && view.Sample(2) == -1.0f && view.Sample(4) == 1.0f);
    CHECK(Near(view.Sample(3), 16383.0 / 32767.0, 1e-7));
    CHECK(table.Bytes().Size() == 10);

    WaveTableData copy(allocator);
    REQUIRE(copy.AssignBytes(WaveTableBitDepth::Pcm16, table.Bytes(), 0.25f));
    CHECK(copy.Count() == 5 && copy.View().Sample(3) == view.Sample(3));

    REQUIRE(table.Assign(WaveTableBitDepth::Float, Span<const float>(samples), 0.0f));
    CHECK(table.Bytes().Size() == 20 && table.View().Sample(4) == 2.0f);

    const uint8 odd[3] = {};
    CHECK(copy.AssignBytes(WaveTableBitDepth::Pcm16, Span<const uint8>(odd), 0.0f).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(copy.Assign(WaveTableBitDepth::Float, Span<const float>(samples),
                      platform::PlatformMath::Sqrt(-1.0f))
              .Error() == ErrorCode::InvalidArgument);
    CHECK(copy.Count() == 5 && copy.BitDepth() == WaveTableBitDepth::Pcm16);
    const float bad[] = {0.0f, platform::PlatformMath::Sqrt(-1.0f)};
    CHECK(copy.Assign(WaveTableBitDepth::Pcm16, Span<const float>(bad), 0.0f).Error() ==
          ErrorCode::InvalidArgument);
    // 표본 수 상한을 넘으면 InvalidArgument다.
    Array<float> large(allocator);
    REQUIRE(large.TryResize(MaxWaveTableEntrySamples + 1));
    CHECK(copy.Assign(WaveTableBitDepth::Float, large.View(), 0.0f).Error() ==
          ErrorCode::InvalidArgument);
}

// 보간: None·Linear·Catmull-Rom, 음수·큰 색인 감기, Pcm16도 같은 Cubic 값, 빈 표·NaN 색인 0.
TEST(AudioWaveTable_Interpolation) {
    const WaveTableView view = FloatView(Diamond, 4);
    CHECK(SampleWaveTable(view, 1.5, WaveTableInterpolation::None) == 1.0f);
    CHECK(Near(SampleWaveTable(view, 1.5, WaveTableInterpolation::Linear), 0.5));
    // 끝은 처음과 잇는다.
    CHECK(Near(SampleWaveTable(view, 3.5, WaveTableInterpolation::Linear), -0.5));
    CHECK(Near(SampleWaveTable(view, -0.5, WaveTableInterpolation::Linear), -0.5));
    CHECK(Near(SampleWaveTable(view, -4.0, WaveTableInterpolation::Linear), 0.0));
    CHECK(Near(SampleWaveTable(view, 5.25, WaveTableInterpolation::Linear), 0.75));
    // Catmull-Rom: p0 1, p1 0, m0 (0 − 0)/2, m1 (−1 − 1)/2 → 0.5 + 0.125 = 0.625.
    CHECK(Near(SampleWaveTable(view, 1.5, WaveTableInterpolation::Cubic), 0.625));
    CHECK(SampleWaveTable(view, 2.0, WaveTableInterpolation::Cubic) == 0.0f);

    const int16 pcm[] = {0, 32767, 0, -32767};
    WaveTableView pcmView;
    pcmView.data = pcm;
    pcmView.count = 4;
    pcmView.bitDepth = WaveTableBitDepth::Pcm16;
    CHECK(Near(SampleWaveTable(pcmView, 1.5, WaveTableInterpolation::Cubic), 0.625));
    CHECK(Near(SampleWaveTable(pcmView, 0.5, WaveTableInterpolation::Cubic),
               SampleWaveTable(view, 0.5, WaveTableInterpolation::Cubic)));

    CHECK(SampleWaveTable(WaveTableView{}, 1.0, WaveTableInterpolation::Linear) == 0.0f);
    CHECK(SampleWaveTable(view, platform::PlatformMath::Sqrt(-1.0),
                          WaveTableInterpolation::Linear) == 0.0f);
}

// sampler: freq 1·0.5(블록 사이 이어짐), phase, phaseMod(음수 감기), amplitude·offset, 음의 freq.
TEST(AudioWaveTable_SamplerFrequencyPhase) {
    const WaveTableView view = FloatView(Diamond, 4);
    float out[4] = {};
    WaveTableSampler sampler;
    CHECK(sampler.Process(view, {}, {}, Span<float>(out)) == -1);
    CHECK(Matches(out, {0.0f, 1.0f, 0.0f, -1.0f}));
    CHECK(sampler.LastIndex() == 0.0);

    sampler.Reset();
    sampler.settings.freq = 0.5f;
    (void)sampler.Process(view, {}, {}, Span<float>(out));
    CHECK(Matches(out, {0.0f, 0.5f, 1.0f, 0.5f}));
    CHECK(sampler.LastIndex() == 2.0);
    (void)sampler.Process(view, {}, {}, Span<float>(out));
    CHECK(Matches(out, {0.0f, -0.5f, -1.0f, -0.5f}));

    sampler.Reset();
    sampler.settings.freq = 1.0f;
    sampler.settings.phase = 0.25f;
    (void)sampler.Process(view, {}, {}, Span<float>(out));
    CHECK(Matches(out, {1.0f, 0.0f, -1.0f, 0.0f}));

    sampler.Reset();
    sampler.settings.freq = 0.0f;
    sampler.settings.phase = 0.0f;
    const float phaseMod[] = {0.0f, 0.25f, 0.5f, -0.25f};
    (void)sampler.Process(view, Span<const float>(phaseMod), {}, Span<float>(out));
    CHECK(Matches(out, {0.0f, 1.0f, 0.0f, -1.0f}));

    sampler.Reset();
    sampler.settings.freq = 1.0f;
    sampler.settings.amplitude = 2.0f;
    sampler.settings.offset = 0.5f;
    (void)sampler.Process(view, {}, {}, Span<float>(out));
    CHECK(Matches(out, {0.5f, 2.5f, 0.5f, -1.5f}));

    sampler.Reset();
    sampler.settings = WaveTableSamplerSettings{};
    sampler.settings.freq = -1.0f;
    (void)sampler.Process(view, {}, {}, Span<float>(out));
    CHECK(Matches(out, {0.0f, -1.0f, 0.0f, 1.0f}));
    CHECK(sampler.LastIndex() == 0.0);

    // 빈 표는 0이다.
    out[0] = 9.0f;
    CHECK(sampler.Process(WaveTableView{}, {}, {}, Span<float>(out)) == -1);
    CHECK(out[0] == 0.0f);

    // Pcm16 표도 같은 값이다.
    const int16 pcm[] = {0, 32767, 0, -32767};
    WaveTableView pcmView;
    pcmView.data = pcm;
    pcmView.count = 4;
    pcmView.bitDepth = WaveTableBitDepth::Pcm16;
    sampler.Reset();
    sampler.settings = WaveTableSamplerSettings{};
    sampler.settings.freq = 0.5f;
    (void)sampler.Process(pcmView, {}, {}, Span<float>(out));
    CHECK(Matches(out, {0.0f, 0.5f, 1.0f, 0.5f}));

    // 블록 길이 1: step = freq·N.
    float one[1] = {};
    sampler.Reset();
    sampler.settings.freq = 0.25f;
    (void)sampler.Process(view, {}, {}, Span<float>(one));
    CHECK(one[0] == 0.0f && sampler.LastIndex() == 1.0);
    (void)sampler.Process(view, {}, {}, Span<float>(one));
    CHECK(one[0] == 1.0f);

    // 유한하지 않은 freq는 무음이고 누적 색인은 0이다.
    sampler.settings.freq = platform::PlatformMath::Sqrt(-1.0f);
    out[0] = 9.0f;
    CHECK(sampler.Process(view, {}, {}, Span<float>(out)) == -1);
    CHECK(Matches(out, {0.0f, 0.0f, 0.0f, 0.0f}) && sampler.LastIndex() == 0.0);
}

// sync: sync frame부터 누적 색인을 0부터 세고, 블록 끝 색인은 step·(길이 − 마지막 sync frame)이라
// 다음 블록이 이어진다(UE는 2·freq·N + sync frame으로 튄다).
TEST(AudioWaveTable_SamplerSync) {
    const WaveTableView view = FloatView(Diamond, 4);
    float out[4] = {};
    WaveTableSampler sampler;
    sampler.settings.freq = 0.5f;
    const float sync[] = {0.0f, 0.0f, 1.0f, 0.0f};
    (void)sampler.Process(view, {}, Span<const float>(sync), Span<float>(out));
    CHECK(Matches(out, {0.0f, 0.5f, 0.0f, 0.5f}));
    CHECK(sampler.LastIndex() == 1.0);
    (void)sampler.Process(view, {}, {}, Span<float>(out));
    CHECK(Matches(out, {1.0f, 0.5f, 0.0f, -0.5f}));

    // 첫 frame sync는 블록 전체를 처음부터 센다.
    const float first[] = {1.0f, 0.0f, 0.0f, 0.0f};
    (void)sampler.Process(view, {}, Span<const float>(first), Span<float>(out));
    CHECK(Matches(out, {0.0f, 0.5f, 1.0f, 0.5f}));
    CHECK(sampler.LastIndex() == 2.0);

    // sync와 phaseMod를 함께: 누적 0, .5, 0(sync), .5에 phaseMod 0.25(색인 1)를 더한다.
    sampler.Reset();
    const float quarter[] = {0.25f, 0.25f, 0.25f, 0.25f};
    (void)sampler.Process(view, Span<const float>(quarter), Span<const float>(sync),
                          Span<float>(out));
    CHECK(Matches(out, {1.0f, 0.5f, 1.0f, 0.5f}));
}

// one-shot: 누적 색인 |a| ≥ N인 첫 표본부터 0, 다음 블록도 0(−1), Reset으로 다시 시작. phase는
// 판정에 들지 않고, sync frame은 끝나지 않으며, 음의 freq도 끝난다.
TEST(AudioWaveTable_SamplerOneShot) {
    const WaveTableView view = FloatView(Diamond, 4);
    float out[4] = {};
    WaveTableSampler sampler;
    sampler.settings.oneShot = true;
    sampler.settings.freq = 0.5f;
    CHECK(sampler.Process(view, {}, {}, Span<float>(out)) == -1);
    CHECK(sampler.Process(view, {}, {}, Span<float>(out)) == -1);
    CHECK(sampler.LastIndex() == 4.0);
    out[0] = 9.0f;
    CHECK(sampler.Process(view, {}, {}, Span<float>(out)) == 0);
    CHECK(sampler.Finished() && Matches(out, {0.0f, 0.0f, 0.0f, 0.0f}));
    CHECK(sampler.Process(view, {}, {}, Span<float>(out)) == -1);
    CHECK(Matches(out, {0.0f, 0.0f, 0.0f, 0.0f}));
    sampler.Reset();
    CHECK(!sampler.Finished());
    CHECK(sampler.Process(view, {}, {}, Span<float>(out)) == -1);
    CHECK(Matches(out, {0.0f, 0.5f, 1.0f, 0.5f}));

    // 블록 가운데 끝: step 1.5 → 누적 0, 1.5, 3, 4.5.
    sampler.Reset();
    sampler.settings.freq = 1.5f;
    out[3] = 9.0f;
    CHECK(sampler.Process(view, {}, {}, Span<float>(out)) == 3);
    CHECK(Matches(out, {0.0f, 0.5f, -1.0f, 0.0f}));

    // phase 0.5여도 표 한 바퀴를 다 낸다(UE는 반에서 끝난다).
    float wide[8] = {};
    sampler.Reset();
    sampler.settings.freq = 1.0f;
    sampler.settings.phase = 0.5f;
    CHECK(sampler.Process(view, {}, {}, Span<float>(wide)) == -1);
    CHECK(Matches(wide, {0.0f, -0.5f, -1.0f, -0.5f, 0.0f, 0.5f, 1.0f, 0.5f}));
    CHECK(sampler.Process(view, {}, {}, Span<float>(wide)) == 0);

    // 진동하는 phaseMod는 끝 판정에 들지 않는다.
    sampler.Reset();
    sampler.settings.phase = 0.0f;
    sampler.settings.freq = 0.25f;
    const float wobble[] = {0.0f, 0.9f, 0.0f, 0.9f};
    CHECK(sampler.Process(view, Span<const float>(wobble), {}, Span<float>(out)) == -1);

    // sync frame은 누적을 0으로 되돌려 끝나지 않는다.
    sampler.Reset();
    sampler.settings.freq = 1.5f;
    const float sync[] = {0.0f, 0.0f, 0.0f, 1.0f};
    CHECK(sampler.Process(view, {}, Span<const float>(sync), Span<float>(out)) == -1);
    CHECK(sampler.LastIndex() == 1.5);

    sampler.Reset();
    sampler.settings.freq = -1.5f;
    CHECK(sampler.Process(view, {}, {}, Span<float>(out)) == 3);

    // 끝난 one-shot은 sync로 다시 시작하지 않는다.
    const float restart[] = {1.0f, 0.0f, 0.0f, 0.0f};
    CHECK(sampler.Process(view, {}, Span<const float>(restart), Span<float>(out)) == -1);
    CHECK(sampler.Finished() && Matches(out, {0.0f, 0.0f, 0.0f, 0.0f}));

    // oneShot을 끄면 끝 표지를 지우고 낸다.
    sampler.settings.oneShot = false;
    sampler.settings.freq = 1.0f;
    (void)sampler.Process(view, {}, Span<const float>(restart), Span<float>(out));
    CHECK(!sampler.Finished() && Matches(out, {0.0f, 1.0f, 0.0f, -1.0f}));

    // 유한하지 않은 freq의 one-shot은 첫 표본에서 끝난다(끝 통지).
    sampler.Reset();
    sampler.settings.oneShot = true;
    sampler.settings.freq = static_cast<float>(platform::PlatformMath::Exp(1000.0));
    CHECK(sampler.Process(view, {}, {}, Span<float>(out)) == 0);
    CHECK(sampler.Finished());
}

// 단일 표본: 색인 frac(phase)·N, 끝 구간은 [마지막, mode 값] 보간, phase 1은 mode 값, Loop는 감음,
// 음수 phase 감기, amplitude·offset.
TEST(AudioWaveTable_ProcessSingle) {
    const WaveTableView view = FloatView(Diamond, 4, 0.25f);
    WaveTableSampler sampler;
    sampler.settings.phase = 0.25f;
    CHECK(sampler.ProcessSingle(view, WaveTableSingleSampleMode::Zero) == 1.0f);

    sampler.settings.phase = 0.875f;
    CHECK(Near(sampler.ProcessSingle(view, WaveTableSingleSampleMode::Zero), -0.5));
    CHECK(Near(sampler.ProcessSingle(view, WaveTableSingleSampleMode::Unit), 0.0));
    CHECK(Near(sampler.ProcessSingle(view, WaveTableSingleSampleMode::Hold), -0.375));
    CHECK(Near(sampler.ProcessSingle(view, WaveTableSingleSampleMode::Loop), -0.5));
    sampler.settings.interpolation = WaveTableInterpolation::None;
    CHECK(sampler.ProcessSingle(view, WaveTableSingleSampleMode::Unit) == -1.0f);
    // Cubic: 두 표본 표의 접선은 0이라 −1 + (3t² − 2t³)·(mode + 1)이다.
    sampler.settings.interpolation = WaveTableInterpolation::Cubic;
    CHECK(Near(sampler.ProcessSingle(view, WaveTableSingleSampleMode::Zero), -0.5));
    sampler.settings.phase = 0.9375f;
    CHECK(Near(sampler.ProcessSingle(view, WaveTableSingleSampleMode::Unit), 0.6875));
    sampler.settings.phase = 0.875f;
    sampler.settings.interpolation = WaveTableInterpolation::Linear;

    sampler.settings.phase = 1.0f;
    CHECK(sampler.ProcessSingle(view, WaveTableSingleSampleMode::Zero) == 0.0f);
    CHECK(sampler.ProcessSingle(view, WaveTableSingleSampleMode::Unit) == 1.0f);
    CHECK(sampler.ProcessSingle(view, WaveTableSingleSampleMode::Hold) == 0.25f);
    CHECK(sampler.ProcessSingle(view, WaveTableSingleSampleMode::Loop) == 0.0f);

    sampler.settings.phase = 0.0f;
    CHECK(sampler.ProcessSingle(view, WaveTableSingleSampleMode::Unit) == 0.0f);
    sampler.settings.phase = -0.25f;
    CHECK(sampler.ProcessSingle(view, WaveTableSingleSampleMode::Unit) == -1.0f);

    sampler.settings.phase = 1.0f;
    sampler.settings.amplitude = 2.0f;
    sampler.settings.offset = 1.0f;
    CHECK(sampler.ProcessSingle(view, WaveTableSingleSampleMode::Unit) == 3.0f);
    CHECK(sampler.ProcessSingle(WaveTableView{}, WaveTableSingleSampleMode::Unit) == 0.0f);
}

// 양극 곡선: UE 식, [−1, 1] 자르기, Log 0 하한, finalValue = x 1 값(UE 상수와 다름).
TEST(AudioWaveTable_CurvesBipolar) {
    float out[4] = {};
    float finalValue = 0.0f;
    const WaveTableCurveEvaluator none;
    auto build = [&](WaveTableCurve curve) {
        return BuildWaveTableCurve(curve, WaveTableDefaultScalar, true, none, Span<float>(out),
                                   finalValue)
            .IsOk();
    };

    REQUIRE(build(WaveTableCurve::Linear));
    CHECK(Matches(out, {-1.0f, -0.5f, 0.0f, 0.5f}) && finalValue == 1.0f);
    REQUIRE(build(WaveTableCurve::LinearInverse));
    CHECK(Matches(out, {1.0f, 0.5f, 0.0f, -0.5f}) && finalValue == -1.0f);
    REQUIRE(build(WaveTableCurve::Sin));
    CHECK(Matches(out, {-0.5f, -0.117317f, 0.207107f, 0.423880f}) && Near(finalValue, 0.5));
    REQUIRE(build(WaveTableCurve::SCurve));
    CHECK(Matches(out, {-0.5f, -0.353553f, 0.0f, 0.353553f}) && Near(finalValue, 0.5));
    REQUIRE(build(WaveTableCurve::SinFull));
    CHECK(Matches(out, {0.0f, 1.0f, 0.0f, -1.0f}) && Near(finalValue, 0.0));
    REQUIRE(build(WaveTableCurve::Exp));
    CHECK(Near(out[0], -0.5) && Near(out[2], -0.4718829) && Near(finalValue, 0.5));
    REQUIRE(build(WaveTableCurve::ExpInverse));
    CHECK(Near(out[0], -0.5) && Near(out[2], 0.4718829) && Near(finalValue, 0.5));
    REQUIRE(build(WaveTableCurve::Log));
    CHECK(out[0] == -1.0f && out[1] == -1.0f && Near(out[2], -0.252575) && Near(finalValue, 0.5));

    // Custom은 평가 함수 뒤 자른다.
    WaveTableCurveEvaluator twice;
    twice.evaluate = EvaluateDouble;
    REQUIRE(BuildWaveTableCurve(WaveTableCurve::Custom, WaveTableDefaultScalar, true, twice,
                                Span<float>(out), finalValue));
    CHECK(Matches(out, {0.0f, 0.5f, 1.0f, 1.0f}) && finalValue == 1.0f);
    REQUIRE(BuildWaveTableCurve(WaveTableCurve::Shared, WaveTableDefaultScalar, true, twice,
                                Span<float>(out), finalValue));
    WaveTableCurveEvaluator broken;
    broken.evaluate = EvaluateNan;
    CHECK(BuildWaveTableCurve(WaveTableCurve::Custom, WaveTableDefaultScalar, true, broken,
                              Span<float>(out), finalValue)
              .Error() == ErrorCode::InvalidArgument);
}

// 단극 곡선: ApplyControlCurve(대응표) 뒤 [0, 1] 자르기, Log 0 하한, finalValue, 오류.
TEST(AudioWaveTable_CurvesUnipolar) {
    float out[4] = {};
    float finalValue = 0.0f;
    const WaveTableCurveEvaluator none;
    auto build = [&](WaveTableCurve curve) {
        return BuildWaveTableCurve(curve, WaveTableDefaultScalar, false, none, Span<float>(out),
                                   finalValue)
            .IsOk();
    };

    REQUIRE(build(WaveTableCurve::Linear));
    CHECK(Matches(out, {0.0f, 0.25f, 0.5f, 0.75f}) && finalValue == 1.0f);
    REQUIRE(build(WaveTableCurve::LinearInverse));
    CHECK(Matches(out, {1.0f, 0.75f, 0.5f, 0.25f}) && finalValue == 0.0f);
    REQUIRE(build(WaveTableCurve::Log));
    CHECK(out[0] == 0.0f && Near(out[2], 0.247425) && finalValue == 1.0f);
    // SinFull·SCurve는 ControlCurveKind 순서가 반대다 — 대응표로 바꾼다.
    REQUIRE(build(WaveTableCurve::SinFull));
    CHECK(Matches(out, {0.5f, 1.0f, 0.5f, 0.0f}) && Near(finalValue, 0.5));
    REQUIRE(build(WaveTableCurve::SCurve));
    CHECK(Matches(out, {0.0f, 0.146447f, 0.5f, 0.853553f}) && Near(finalValue, 1.0));
    REQUIRE(build(WaveTableCurve::ExpInverse));
    CHECK(out[0] == 0.0f && Near(finalValue, 1.0));

    WaveTableCurveEvaluator twice;
    twice.evaluate = EvaluateDouble;
    REQUIRE(BuildWaveTableCurve(WaveTableCurve::Custom, WaveTableDefaultScalar, false, twice,
                                Span<float>(out), finalValue));
    CHECK(Matches(out, {0.0f, 0.5f, 1.0f, 1.0f}) && finalValue == 1.0f);

    CHECK(!build(WaveTableCurve::File));
    CHECK(!build(WaveTableCurve::Custom));
    CHECK(!build(WaveTableCurve::Shared));
    CHECK(BuildWaveTableCurve(WaveTableCurve::Exp, 0.05f, false, none, Span<float>(out), finalValue)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(BuildWaveTableCurve(WaveTableCurve::Exp, WaveTableDefaultScalar, false, none,
                              Span<float>(), finalValue)
              .Error() == ErrorCode::InvalidArgument);
}

// File: 구간(Top·Tail)·removeOffset·normalize·fade(끝 넘지 않음)·단극, Cubic 다시 읽기, 오류.
TEST(AudioWaveTable_BuildFile) {
    CHECK(WaveTableRatioToIndex(1.0f, 8) == 7);
    CHECK(WaveTableRatioToIndex(0.25f, 8) == 2);
    CHECK(WaveTableRatioToIndex(0.0f, 8) == 0);
    // UE처럼 float 곱: (1 − 0.3f)·10 = 7(double 곱이면 6).
    CHECK(WaveTableRatioToIndex(1.0f - 0.3f, 10) == 7);
    // 2^24를 넘는 count: float(count − 1)이 올림돼도 상한은 정수 count − 1이다.
    constexpr uint32 Large = (1u << 26) + 6;
    CHECK(WaveTableRatioToIndex(1.0f, Large) == Large - 1);
    CHECK(WaveTableRatioToIndex(1.0f, (1u << 25) + 4) == (1u << 25) + 3);
    CHECK(WaveTableRatioToIndex(1.0f, NumericLimits<uint32>::Max()) ==
          NumericLimits<uint32>::Max() - 1);
    const WaveTableSourceRange largeRange = WaveTableFileSourceRange(Large, 1.0f, 0.0f);
    CHECK(largeRange.offset == Large - 1 && largeRange.count == 1);
    const WaveTableSourceRange range = WaveTableFileSourceRange(8, 0.25f, 0.25f);
    CHECK(range.offset == 2 && range.count == 4);
    CHECK(WaveTableFileSourceRange(8, 0.5f, 0.5f).count == 0);

    const float source[] = {0.0f, 0.5f, 1.0f, 0.5f, 0.0f, -0.5f, -1.0f, -0.5f};
    float full[8] = {};
    float finalValue = 1.0f;
    WaveTableFileSettings settings;
    settings.normalize = false;
    REQUIRE(BuildWaveTableFile(Span<const float>(source), settings, true, Span<float>(full),
                               finalValue));
    CHECK(Matches(full, source) && finalValue == 0.0f);

    float out[4] = {};
    settings.top = 0.25f;
    settings.tail = 0.25f;
    REQUIRE(BuildWaveTableFile(Span<const float>(source), settings, true, Span<float>(out),
                               finalValue));
    CHECK(Matches(out, {1.0f, 0.5f, 0.0f, -0.5f}) && finalValue == 1.0f);

    settings.removeOffset = true;
    settings.normalize = true;
    REQUIRE(BuildWaveTableFile(Span<const float>(source), settings, true, Span<float>(out),
                               finalValue));
    CHECK(Matches(out, {1.0f, 1.0f / 3.0f, -1.0f / 3.0f, -1.0f}));

    settings.fadeIn = 0.5f;
    settings.fadeOut = 0.5f;
    REQUIRE(BuildWaveTableFile(Span<const float>(source), settings, true, Span<float>(out),
                               finalValue));
    CHECK(Matches(out, {0.0f, 1.0f / 6.0f, -1.0f / 3.0f, -0.5f}) && finalValue == 0.0f);

    // 단극: 평균을 빼고 절댓값 뒤 다시 더한다.
    WaveTableFileSettings unipolar;
    unipolar.top = 0.25f;
    unipolar.tail = 0.25f;
    unipolar.normalize = false;
    REQUIRE(BuildWaveTableFile(Span<const float>(source), unipolar, false, Span<float>(out),
                               finalValue));
    CHECK(Matches(out, {1.0f, 0.5f, 0.5f, 1.0f}));

    // Cubic으로 늘려 읽는다: 색인 0.5는 p0 0, p1 1, m0 1, m1 0 → 0.625.
    REQUIRE(BuildWaveTableFile(Span<const float>(Diamond), WaveTableFileSettings{}, true,
                               Span<float>(full), finalValue));
    CHECK(Near(full[1], 0.625) && full[2] == 1.0f && full[0] == 0.0f);

    WaveTableFileSettings empty;
    empty.top = 0.5f;
    empty.tail = 0.5f;
    CHECK(BuildWaveTableFile(Span<const float>(source), empty, true, Span<float>(out), finalValue)
              .Error() == ErrorCode::InvalidArgument);
    WaveTableFileSettings ratio;
    ratio.fadeIn = 1.5f;
    CHECK(BuildWaveTableFile(Span<const float>(source), ratio, true, Span<float>(out), finalValue)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(BuildWaveTableFile(Span<const float>(source), WaveTableFileSettings{}, true,
                             Span<float>(), finalValue)
              .Error() == ErrorCode::InvalidArgument);
}

// 표본 수: 해상도·Maximum·FixedSampleRate 곡선·File, 0·상한·범위 밖 InvalidArgument.
TEST(AudioWaveTable_EntrySamples) {
    WaveTableSampleCountInput input;
    CHECK(WaveTableEntrySamples(input).Value() == 256);
    input.resolution = WaveTableResolution::R8;
    CHECK(WaveTableEntrySamples(input).Value() == 8);
    input.resolution = WaveTableResolution::R4096;
    CHECK(WaveTableEntrySamples(input).Value() == 4096);
    input.resolution = WaveTableResolution::Maximum;
    CHECK(WaveTableEntrySamples(input).Value() == 4096);
    input.maxFileRangeSamples = 10000;
    CHECK(WaveTableEntrySamples(input).Value() == 10000);
    input.maxFileRangeSamples = MaxWaveTableEntrySamples + 1;
    CHECK(WaveTableEntrySamples(input).Error() == ErrorCode::InvalidArgument);
    input.resolution = static_cast<WaveTableResolution>(2);
    CHECK(WaveTableEntrySamples(input).Error() == ErrorCode::InvalidArgument);

    WaveTableSampleCountInput rate;
    rate.mode = WaveTableSampleMode::FixedSampleRate;
    CHECK(WaveTableEntrySamples(rate).Value() == 48000);
    rate.sampleRate = 1000;
    rate.duration = 0.5f;
    CHECK(WaveTableEntrySamples(rate).Value() == 500);
    // UE (int32)(48000 · 0.7f) = 33600(double 곱이면 33599).
    rate.sampleRate = 48000;
    rate.duration = 0.7f;
    CHECK(WaveTableEntrySamples(rate).Value() == 33600);
    rate.sampleRate = 1000;
    rate.duration = 0.0001f;
    CHECK(WaveTableEntrySamples(rate).Error() == ErrorCode::InvalidArgument);
    rate.duration = 1e9f;
    CHECK(WaveTableEntrySamples(rate).Error() == ErrorCode::InvalidArgument);
    rate.duration = 1.0f;
    rate.sampleRate = 0;
    CHECK(WaveTableEntrySamples(rate).Error() == ErrorCode::InvalidArgument);
    rate.sampleRate = WaveTableMaxSampleRate + 1;
    CHECK(WaveTableEntrySamples(rate).Error() == ErrorCode::InvalidArgument);

    rate.sampleRate = 24000;
    rate.file = true;
    rate.fileRangeSamples = 1000;
    rate.sourceSampleRate = 48000;
    CHECK(WaveTableEntrySamples(rate).Value() == 500);
    rate.sourceSampleRate = 0;
    CHECK(WaveTableEntrySamples(rate).Error() == ErrorCode::InvalidArgument);
    rate.sampleRate = 1;
    rate.fileRangeSamples = 1;
    rate.sourceSampleRate = 48000;
    CHECK(WaveTableEntrySamples(rate).Error() == ErrorCode::InvalidArgument);
}

} // namespace audio_wave_table_tests_file

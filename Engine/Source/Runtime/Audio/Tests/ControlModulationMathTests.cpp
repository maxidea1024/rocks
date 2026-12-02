#include <Audio/ControlModulationMath.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// AU10b1 모듈레이션 순수 계산 시험이다(Docs/Design/AudioSystem 3.53절): 매개변수 아홉의 기본값·
// n ↔ u 변환과 경계(주파수 끝·NaN, Volume clamp 두 방식, Bipolar·Additive), 섞기 함수, 엔진 대상
// 매개변수, 검사, 믹스 단계 fade(Attack·Release·Override·보간 0·같은 종류 무시·rate 재계산), LFO
// 모양 일곱·위상 offset·one-shot 유지·Nyquist·frequency 0·dt 0·결정적 난수, AD attack·decay·곡선·
// loop·끝 0, 곡선 아홉, address 패턴. 기대값은 UE 식으로 손으로 계산했다.
using namespace rocks;
namespace control_modulation_math_tests_file {

using namespace rocks::audio;

namespace {

bool Near(double left, double right, double tolerance = 1e-4) noexcept {
    return platform::PlatformMath::Abs(left - right) < tolerance;
}

} // namespace

// 종류별 기본값(UE 생성자)과 엔진 대상 매개변수.
TEST(ControlModulation_ParameterDefaults) {
    CHECK(DefaultControlParameter(ControlParameterKind::Linear).defaultNormalized == 1.0f);
    CHECK(DefaultControlParameter(ControlParameterKind::HighPass).defaultNormalized == 0.0f);
    CHECK(DefaultControlParameter(ControlParameterKind::Additive).defaultNormalized == 0.0f);
    CHECK(DefaultControlParameter(ControlParameterKind::Bipolar).defaultNormalized == 0.5f);
    const ControlParameterValues frequency =
        DefaultControlParameter(ControlParameterKind::Frequency);
    CHECK(frequency.unitMin == 20.0f && frequency.unitMax == 20000.0f);
    const ControlParameterValues volume = EngineDestinationParameter(ControlDestination::Volume);
    CHECK(volume.kind == ControlParameterKind::Volume && volume.minVolumeDb == -60.0f &&
          volume.clampToNormalizedRange);
    const ControlParameterValues pitch = EngineDestinationParameter(ControlDestination::Pitch);
    CHECK(pitch.kind == ControlParameterKind::Bipolar && pitch.unitRange == 24.0f);
    CHECK(EngineDestinationParameter(ControlDestination::HighPass).kind ==
          ControlParameterKind::HighPass);
    CHECK(EngineDestinationParameter(ControlDestination::LowPass).kind ==
          ControlParameterKind::LowPass);
}

// n ↔ u 변환: 선형·Scaled·Additive lerp, 주파수 로그(끝점·NaN), Bipolar, Volume dB.
TEST(ControlModulation_ParameterConversions) {
    ControlParameterValues scaled = DefaultControlParameter(ControlParameterKind::Scaled);
    scaled.unitMin = 10.0f;
    scaled.unitMax = 30.0f;
    CHECK(Near(ControlNormalizedToUnit(scaled, 0.25f), 15.0f));
    CHECK(Near(ControlUnitToNormalized(scaled, 15.0f), 0.25f));
    // 범위가 0이면 분모를 SMALL로 보호한다(UE).
    scaled.unitMax = scaled.unitMin;
    CHECK(platform::PlatformMath::IsFinite(ControlUnitToNormalized(scaled, 11.0f)));

    const ControlParameterValues lowPass = DefaultControlParameter(ControlParameterKind::LowPass);
    CHECK(ControlNormalizedToUnit(lowPass, 0.0f) == 20.0f);
    CHECK(ControlNormalizedToUnit(lowPass, -1.0f) == 20.0f);
    CHECK(ControlNormalizedToUnit(lowPass, 1.0f) == 20000.0f);
    CHECK(ControlNormalizedToUnit(lowPass, platform::PlatformMath::Sqrt(-1.0f)) == 20.0f);
    // 가운데는 기하 평균 sqrt(20·20000) ≈ 632.46 Hz다.
    CHECK(Near(ControlNormalizedToUnit(lowPass, 0.5f), 632.4555f, 0.05));
    CHECK(Near(ControlUnitToNormalized(lowPass, 632.4555f), 0.5f));
    CHECK(ControlUnitToNormalized(lowPass, 5.0f) == 0.0f);
    CHECK(ControlUnitToNormalized(lowPass, 30000.0f) == 1.0f);

    ControlParameterValues frequency = DefaultControlParameter(ControlParameterKind::Frequency);
    frequency.unitMin = 100.0f;
    frequency.unitMax = 1000.0f;
    CHECK(Near(ControlNormalizedToUnit(frequency, 0.5f), 316.2278f, 0.01));

    const ControlParameterValues bipolar = EngineDestinationParameter(ControlDestination::Pitch);
    CHECK(Near(ControlNormalizedToUnit(bipolar, 0.5f), 0.0f));
    CHECK(Near(ControlNormalizedToUnit(bipolar, 1.0f), 12.0f));
    CHECK(Near(ControlUnitToNormalized(bipolar, -6.0f), 0.25f));

    ControlParameterValues additive = DefaultControlParameter(ControlParameterKind::Additive);
    additive.unitMax = 4.0f;
    CHECK(Near(ControlNormalizedToUnit(additive, 0.5f), 2.0f));

    // Volume: n > 0이면 20·log10 n, 0이면 바닥, clamp면 [바닥, 0], 아니면 [바닥, limit].
    ControlParameterValues volume = DefaultControlParameter(ControlParameterKind::Volume);
    CHECK(Near(ControlNormalizedToUnit(volume, 0.5f), -6.0206f));
    CHECK(ControlNormalizedToUnit(volume, 0.0f) == -100.0f);
    CHECK(ControlNormalizedToUnit(volume, 4.0f) == 0.0f);
    CHECK(ControlUnitToNormalized(volume, -100.0f) == 0.0f);
    CHECK(ControlUnitToNormalized(volume, -120.0f) == 0.0f);
    CHECK(Near(ControlUnitToNormalized(volume, -6.0206f), 0.5f));
    CHECK(ControlUnitToNormalized(volume, 6.0f) == 1.0f);
    volume.clampToNormalizedRange = false;
    CHECK(Near(ControlNormalizedToUnit(volume, 4.0f), 12.0412f));
    CHECK(Near(ControlNormalizedToUnit(volume, 100.0f), 20.0f));
    CHECK(Near(ControlUnitToNormalized(volume, 12.0412f), 4.0f));
    CHECK(Near(ControlUnitToNormalized(volume, 40.0f), 10.0f));
}

// 섞기: 곱·min·max·Bipolar 합·Additive 합. 검사는 범위 밖을 거부한다.
TEST(ControlModulation_MixAndValidate) {
    CHECK(MixControlValues(ControlParameterKind::Volume, 0.5f, 0.5f) == 0.25f);
    CHECK(MixControlValues(ControlParameterKind::Linear, 0.5f, 2.0f) == 1.0f);
    CHECK(MixControlValues(ControlParameterKind::LowPass, 0.3f, 0.7f) == 0.3f);
    CHECK(MixControlValues(ControlParameterKind::HighPass, 0.3f, 0.7f) == 0.7f);
    CHECK(Near(MixControlValues(ControlParameterKind::Bipolar, 0.75f, 0.75f), 1.0f));
    CHECK(Near(MixControlValues(ControlParameterKind::Additive, 0.25f, 0.5f), 0.75f));

    CHECK(ValidateControlParameter(DefaultControlParameter(ControlParameterKind::Volume)));
    ControlParameterValues bad = DefaultControlParameter(ControlParameterKind::Frequency);
    bad.unitMin = 0.0f;
    CHECK(ValidateControlParameter(bad).Error() == ErrorCode::InvalidArgument);
    bad = DefaultControlParameter(ControlParameterKind::Frequency);
    bad.unitMax = 10.0f;
    CHECK(ValidateControlParameter(bad).Error() == ErrorCode::InvalidArgument);
    bad = DefaultControlParameter(ControlParameterKind::Bipolar);
    bad.unitRange = 0.0f;
    CHECK(ValidateControlParameter(bad).Error() == ErrorCode::InvalidArgument);
    bad = DefaultControlParameter(ControlParameterKind::Volume);
    bad.minVolumeDb = 1.0f;
    CHECK(ValidateControlParameter(bad).Error() == ErrorCode::InvalidArgument);
    bad = DefaultControlParameter(ControlParameterKind::Volume);
    bad.volumeLimitDb = -120.0f;
    CHECK(ValidateControlParameter(bad).Error() == ErrorCode::InvalidArgument);
    bad = DefaultControlParameter(ControlParameterKind::Additive);
    bad.unitMin = -1.0f;
    CHECK(ValidateControlParameter(bad).Error() == ErrorCode::InvalidArgument);
    bad = DefaultControlParameter(ControlParameterKind::Linear);
    bad.defaultNormalized = platform::PlatformMath::Sqrt(-1.0f);
    CHECK(ValidateControlParameter(bad).Error() == ErrorCode::InvalidArgument);
}

// 믹스 단계 fade: 첫 갱신은 attack 시간, 선형으로 넘지 않음, Release, Override(0 = 즉시, 음수 =
// 지금 보간 유지), 같은 종류 재지정 무시, 목표가 바뀌면 rate 재계산.
TEST(ControlModulation_MixValueFades) {
    ControlMixValue stage;
    stage.Reset(1.0f, 0.5f, 1.0f);
    stage.target = 0.0f;
    stage.Update(0.25);
    CHECK(Near(stage.Current(), 0.5f));
    stage.Update(0.5);
    CHECK(stage.Current() == 0.0f);

    stage.target = 1.0f;
    stage.SetFade(ControlFade::Release);
    stage.Update(0.5);
    CHECK(Near(stage.Current(), 0.5f));
    // 같은 종류 재지정은 무시한다(시간을 바꾸지 않는다).
    stage.SetFade(ControlFade::Release, 0.01f);
    CHECK(stage.releaseSeconds == 1.0f);
    // Override 0은 즉시다.
    stage.SetFade(ControlFade::Override, 0.0f);
    CHECK(stage.Current() == 1.0f);
    // Override 음수는 지금 보간 시간(0)을 유지한다 — 새 목표도 즉시다.
    stage.target = 0.2f;
    stage.SetFade(ControlFade::Override, -1.0f);
    CHECK(stage.Current() == 0.2f);
    // Override는 다시 Override를 받는다.
    stage.target = 0.6f;
    stage.SetFade(ControlFade::Override, 0.4f);
    stage.Update(0.2);
    CHECK(Near(stage.Current(), 0.4f));
    // 목표가 바뀌면 남은 거리로 rate를 다시 구한다(0.4 → 0.0을 0.4 s에).
    stage.target = 0.0f;
    stage.Update(0.2);
    CHECK(Near(stage.Current(), 0.2f));
}

// LFO 모양 일곱과 위상·amplitude·offset.
TEST(ControlModulation_LfoShapes) {
    struct Expect {
        ControlLfoShape shape;
        float first;
        float second;
    };

    // 0.25 Hz, dt 1 s: p = 0, 0.25.
    const Expect expects[] = {
        {ControlLfoShape::Sine, 0.5f, 1.0f},     {ControlLfoShape::UpSaw, 0.0f, 0.25f},
        {ControlLfoShape::DownSaw, 1.0f, 0.75f}, {ControlLfoShape::Square, 1.0f, 1.0f},
        {ControlLfoShape::Triangle, 0.0f, 0.5f}, {ControlLfoShape::Exponential, 0.0f, 0.0625f},
    };
    for (const Expect& expect : expects) {
        ControlLfoSettings settings;
        settings.shape = expect.shape;
        settings.frequency = 0.25f;
        settings.exponentialFactor = 2.0f;
        ControlLfoState state;
        ResetControlLfo(state, 1);
        CHECK(state.value == 1.0f);
        CHECK(Near(StepControlLfo(settings, state, 1.0), expect.first));
        CHECK(Near(StepControlLfo(settings, state, 1.0), expect.second));
    }

    // 위상 offset 0.5, amplitude 0.5, offset 0.25: UpSaw p = 0.5 → 0.5·0.5 + 0.25.
    ControlLfoSettings settings;
    settings.shape = ControlLfoShape::UpSaw;
    settings.frequency = 0.25f;
    settings.phase = 1.5f;
    settings.amplitude = 0.5f;
    settings.offset = 0.25f;
    ControlLfoState state;
    ResetControlLfo(state, 1);
    CHECK(Near(StepControlLfo(settings, state, 1.0), 0.5f));
    // Square 폭은 [0.02, 0.98]로 자른다: 폭 0이면 p = 0만 1이다.
    settings = ControlLfoSettings{};
    settings.shape = ControlLfoShape::Square;
    settings.width = 0.0f;
    settings.frequency = 0.25f;
    ResetControlLfo(state, 1);
    CHECK(StepControlLfo(settings, state, 1.0) == 1.0f);
    CHECK(StepControlLfo(settings, state, 1.0) == 0.0f);
}

// one-shot은 한 주기 뒤 마지막 값을 유지한다, frequency 0·dt 0은 진행하지 않는다, Nyquist로 자른다.
TEST(ControlModulation_LfoTiming) {
    ControlLfoSettings settings;
    settings.shape = ControlLfoShape::UpSaw;
    settings.frequency = 0.5f;
    settings.looping = false;
    ControlLfoState state;
    ResetControlLfo(state, 1);
    CHECK(StepControlLfo(settings, state, 1.0) == 0.0f);
    CHECK(Near(StepControlLfo(settings, state, 1.0), 0.5f));
    CHECK(!state.playing);
    CHECK(Near(StepControlLfo(settings, state, 1.0), 0.5f));

    settings = ControlLfoSettings{};
    settings.frequency = 0.0f;
    ResetControlLfo(state, 1);
    CHECK(StepControlLfo(settings, state, 1.0) == 1.0f);
    settings.frequency = 1.0f;
    CHECK(StepControlLfo(settings, state, 0.0) == 1.0f);
    CHECK(state.phase == 0.0);

    // dt 0.1 s면 Nyquist 5 Hz: 20 Hz는 5 Hz로 잘려 걸음마다 위상 0.5씩.
    settings.shape = ControlLfoShape::UpSaw;
    settings.frequency = 20.0f;
    ResetControlLfo(state, 1);
    CHECK(StepControlLfo(settings, state, 0.1) == 0.0f);
    CHECK(Near(StepControlLfo(settings, state, 0.1), 0.5f));
    CHECK(Near(StepControlLfo(settings, state, 0.1), 0.0f));

    ControlLfoSettings bad;
    bad.frequency = 21.0f;
    CHECK(ValidateControlLfo(bad).Error() == ErrorCode::InvalidArgument);
    bad = ControlLfoSettings{};
    bad.amplitude = 1.5f;
    CHECK(ValidateControlLfo(bad).Error() == ErrorCode::InvalidArgument);
    CHECK(ValidateControlLfo(ControlLfoSettings{}));
}

// RandomSampleHold: 첫 걸음에 뽑고 1/frequency초마다 다시 뽑는다, 같은 씨앗이면 같은 수열이다.
TEST(ControlModulation_LfoRandomDeterministic) {
    ControlLfoSettings settings;
    settings.shape = ControlLfoShape::RandomSampleHold;
    settings.frequency = 2.0f;
    ControlLfoState left;
    ControlLfoState right;
    ResetControlLfo(left, 42);
    ResetControlLfo(right, 42);
    const float first = StepControlLfo(settings, left, 0.25);
    CHECK(first >= 0.0f && first < 1.0f);
    CHECK(StepControlLfo(settings, left, 0.25) == first);
    const float second = StepControlLfo(settings, left, 0.25);
    CHECK(second != first);
    CHECK(StepControlLfo(settings, right, 0.25) == first);
    (void)StepControlLfo(settings, right, 0.25);
    CHECK(StepControlLfo(settings, right, 0.25) == second);
    ControlLfoState other;
    ResetControlLfo(other, 43);
    CHECK(StepControlLfo(settings, other, 0.25) != first);
}

// AD: 값을 낸 뒤 시각을 민다, attack 곡선 적용, decay 곡선, loop 감기, 끝 0.
TEST(ControlModulation_AdEnvelope) {
    ControlAdSettings settings;
    settings.attackSeconds = 1.0f;
    settings.decaySeconds = 2.0f;
    settings.attackCurve = 2.0f;
    settings.looping = false;
    ControlAdState state;
    CHECK(state.value == 1.0f);
    CHECK(StepControlAd(settings, state, 0.5) == 0.0f);
    CHECK(Near(StepControlAd(settings, state, 0.5), 0.25f));
    CHECK(Near(StepControlAd(settings, state, 1.0), 1.0f));
    CHECK(Near(StepControlAd(settings, state, 1.0), 0.5f));
    CHECK(Near(StepControlAd(settings, state, 1.0), 0.0f));
    CHECK(state.ended);
    CHECK(StepControlAd(settings, state, 1.0) == 0.0f);

    settings.looping = true;
    settings.decayCurve = 0.5f;
    ControlAdState looped;
    (void)StepControlAd(settings, looped, 2.0);
    // t = 2: decay 1 − (1/2)^0.5.
    CHECK(Near(StepControlAd(settings, looped, 1.5), 1.0 - 0.7071068));
    // t = 3.5 → 0.5(감김): attack (0.5)^2.
    CHECK(Near(StepControlAd(settings, looped, 0.0), 0.25f));
    CHECK(!looped.ended);

    ControlAdSettings bad;
    bad.attackCurve = 0.0f;
    CHECK(ValidateControlAd(bad).Error() == ErrorCode::InvalidArgument);
    bad = ControlAdSettings{};
    bad.decaySeconds = -1.0f;
    CHECK(ValidateControlAd(bad).Error() == ErrorCode::InvalidArgument);
}

// 곡선 아홉(UE FWaveTableTransform 식, b = 2.5).
TEST(ControlModulation_Curves) {
    constexpr float B = ControlCurveDefaultScalar;
    CHECK(ApplyControlCurve(ControlCurveKind::Linear, B, 0.3f) == 0.3f);
    CHECK(Near(ApplyControlCurve(ControlCurveKind::LinearInverse, B, 0.3f), 0.7f));
    // x·10^(b(x−1)): 0.5 → 0.5·10^(−1.25).
    CHECK(Near(ApplyControlCurve(ControlCurveKind::Exp, B, 0.5f), 0.5 * 0.0562341));
    CHECK(Near(ApplyControlCurve(ControlCurveKind::Exp, B, 1.0f), 1.0f));
    // (x−1)·10^(−bx) + 1: 0.5 → 1 − 0.5·10^(−1.25).
    CHECK(Near(ApplyControlCurve(ControlCurveKind::ExpInverse, B, 0.5f), 1.0 - 0.5 * 0.0562341));
    // b·log10(x) + 1: 0.1 → −1.5.
    CHECK(Near(ApplyControlCurve(ControlCurveKind::Log, B, 0.1f), -1.5f));
    CHECK(!platform::PlatformMath::IsFinite(ApplyControlCurve(ControlCurveKind::Log, B, 0.0f)));
    CHECK(Near(ApplyControlCurve(ControlCurveKind::Sin, B, 1.0f), 1.0f));
    CHECK(Near(ApplyControlCurve(ControlCurveKind::SCurve, B, 0.5f), 0.5f));
    CHECK(Near(ApplyControlCurve(ControlCurveKind::SCurve, B, 0.0f), 0.0f));
    CHECK(Near(ApplyControlCurve(ControlCurveKind::SinFull, B, 0.25f), 1.0f));
}

// address 패턴(OSC 1.0 전체 일치).
TEST(ControlModulation_AddressPattern) {
    CHECK(MatchControlAddress("", "Music"));
    CHECK(MatchControlAddress("Music", "Music"));
    CHECK(!MatchControlAddress("Mus", "Music"));
    CHECK(!MatchControlAddress("Music", "Mus"));
    CHECK(MatchControlAddress("Mus*", "Music"));
    CHECK(MatchControlAddress("*ic", "Music"));
    CHECK(MatchControlAddress("M*s*c", "Music"));
    CHECK(MatchControlAddress("*", ""));
    CHECK(MatchControlAddress("M?sic", "Music"));
    CHECK(!MatchControlAddress("M?sic", "Msic"));
    CHECK(MatchControlAddress("Music[0-9]", "Music7"));
    CHECK(MatchControlAddress("Music[9-0]", "Music7"));
    CHECK(!MatchControlAddress("Music[!0-9]", "Music7"));
    CHECK(MatchControlAddress("Music[!0-9]", "MusicA"));
    CHECK(MatchControlAddress("[abc]x", "bx"));
    CHECK(MatchControlAddress("{Music,Sfx}Bus", "SfxBus"));
    CHECK(MatchControlAddress("{Mu,Music}", "Music"));
    CHECK(!MatchControlAddress("{Music,Sfx}Bus", "VoiceBus"));
    CHECK(!MatchControlAddress("music", "Music"));

    CHECK(IsValidControlAddressPattern(""));
    CHECK(IsValidControlAddressPattern("{a,b}[c-d]*?"));
    CHECK(!IsValidControlAddressPattern("[ab"));
    CHECK(!IsValidControlAddressPattern("{a,b"));
    CHECK(!IsValidControlAddressPattern("[]"));
    CHECK(!IsValidControlAddressPattern("{[a]}"));
    CHECK(!IsValidControlAddressPattern("a/b"));
    CHECK(!IsValidControlAddressPattern("a,b"));
    CHECK(!MatchControlAddress("[ab", "a"));
}

// 리뷰 반영 빈틈: RandomSampleHold 긴 시간 주기, Override 음수 근처, one-shot 정지 값(offset 포함),
// 큰 dt, AD 0 길이·여러 번 감기, 잘못된 패턴·빈 선택지·부정 범위.
TEST(ControlModulation_ReviewEdges) {
    // 2 Hz를 dt 0.2 s(Nyquist 2.5 Hz 안)로 100 s 돌리면 뽑기는 200번 안팎이다(남은 시간을 이어
    // 간다).
    ControlLfoSettings random;
    random.shape = ControlLfoShape::RandomSampleHold;
    random.frequency = 2.0f;
    ControlLfoState state;
    ResetControlLfo(state, 7);
    uint32 draws = 0;
    float last = -1.0f;
    for (uint32 step = 0; step < 500; ++step) {
        const float value = StepControlLfo(random, state, 0.2);
        draws += value != last ? 1u : 0u;
        last = value;
    }

    CHECK(draws >= 195 && draws <= 201);

    // Override −1e-6은 0으로 보지 않는다(UE IsNearlyZero 1e-8) — 지금 보간 시간을 유지한다.
    ControlMixValue stage;
    stage.Reset(0.0f, 1.0f, 1.0f);
    stage.target = 1.0f;
    stage.SetFade(ControlFade::Override, -1e-6f);
    stage.Update(0.5);
    CHECK(Near(stage.Current(), 0.5f));

    // one-shot 정지 뒤 값은 마지막 값(offset 포함) 그대로다.
    ControlLfoSettings once;
    once.shape = ControlLfoShape::UpSaw;
    once.frequency = 1.0f;
    once.offset = 0.25f;
    once.looping = false;
    ResetControlLfo(state, 1);
    (void)StepControlLfo(once, state, 0.5);
    CHECK(Near(StepControlLfo(once, state, 0.5), 0.75f));
    CHECK(Near(StepControlLfo(once, state, 0.5), 0.75f));

    // 큰 dt는 Nyquist로 잘린 뒤 위상 0.5씩이다(여러 주기를 건너뛰지 않는다).
    ControlLfoSettings saw;
    saw.shape = ControlLfoShape::UpSaw;
    saw.frequency = 20.0f;
    ResetControlLfo(state, 1);
    (void)StepControlLfo(saw, state, 2.0);
    CHECK(Near(StepControlLfo(saw, state, 2.0), 0.5f));

    // AD attack 0: 첫 값부터 decay 1, 큰 dt로 여러 번 감는다(t = 7 → 7 mod 2 = 1).
    ControlAdSettings ad;
    ad.attackSeconds = 0.0f;
    ad.decaySeconds = 2.0f;
    ControlAdState adState;
    CHECK(StepControlAd(ad, adState, 7.0) == 1.0f);
    CHECK(Near(StepControlAd(ad, adState, 0.0), 0.5f));
    ad.decaySeconds = 0.0f;
    CHECK(ValidateControlAd(ad).Error() == ErrorCode::InvalidArgument);
    ad.looping = false;
    CHECK(ValidateControlAd(ad));
    ControlAdState zero;
    CHECK(StepControlAd(ad, zero, 0.1) == 0.0f && zero.ended);

    CHECK(!MatchControlAddress("{}", ""));
    CHECK(!MatchControlAddress("[*]", "*"));
    CHECK(!IsValidControlAddressPattern("{a*,b}"));
    CHECK(MatchControlAddress("{a,}b", "b"));
    CHECK(MatchControlAddress("{a,}b", "ab"));
    CHECK(!MatchControlAddress("[!a-c]x", "bx"));
    CHECK(MatchControlAddress("[!a-c]x", "dx"));
    CHECK(MatchControlAddress("*{Bus,Mix}", "MusicBusMix"));
    CHECK(MatchControlAddress("*u*{c,x}", "Music"));
    CHECK(!MatchControlAddress("*u*{s,x}", "Music"));
}

} // namespace control_modulation_math_tests_file

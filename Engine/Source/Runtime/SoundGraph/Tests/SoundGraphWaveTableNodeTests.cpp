#include "SoundNodeHarness.h"

#include <Audio/WaveTableSampler.h>
#include <AudioAssets/SoundSourceRef.h>
#include <AudioAssets/WaveTableBankData.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <SoundGraph/SoundGraphServices.h>
#include <TestSupport/Test.h>

// AU10f10e WaveTable 노드 시험이다(Docs/Design/AudioSystem 3.57.47절 — UE 5.8 의미, 결함 고침):
// Evaluate(보간 셋·Input 자르기·Hold 끝 구간·phase 1·Interpolation 자르기·유한하지 않은 입력·빈
// 표), Bank Evaluate(섞기·감기·음수 Index·음수 Input frac 감기·단극 자르기·캐시·bank 바뀜·빈
// bank), Get(복사 없음·섞은 표·finalValue·감기·FixedSampleRate·entry 하나·캐시·빈 bank·스냅숏
// 버퍼·버퍼 초과 계수·Reset), Envelope(경사 값·Mode 넷·끝 frame·Loop·정수배 Duration·Stop·Pause·
// 빈 표·Duration 하한·Duration 줄임), Oscillator(블록당 주기·이어짐·Sync·Phase Modulator·Play·
// Stop·위상 유지·빈 표), Player(one-shot 끝·재시작·Pitch Shift·FixedSampleRate 비·Loop·Stop frame·
// 같은 블록 Stop 뒤 Play·Index 감기·bank 없음).
namespace sound_graph_wave_table_node_tests_file {

using namespace sound_node_harness;

namespace {

constexpr float Tolerance = 1.0e-5f;
// Evaluate 핀이다.
constexpr uint32 EvaluateTable = 0;
constexpr uint32 EvaluateInput = 1;
constexpr uint32 EvaluateInterpolation = 2;
// Bank Evaluate 핀이다.
constexpr uint32 BankEvaluateBank = 0;
constexpr uint32 BankEvaluateInput = 1;
constexpr uint32 BankEvaluateIndex = 2;
constexpr uint32 BankEvaluateInterpolation = 3;
// Get 핀이다.
constexpr uint32 GetBank = 0;
constexpr uint32 GetIndex = 1;
// Envelope 핀이다.
constexpr uint32 EnvelopeTable = 0;
constexpr uint32 EnvelopePlay = 1;
constexpr uint32 EnvelopeStop = 2;
constexpr uint32 EnvelopePause = 3;
constexpr uint32 EnvelopeDuration = 4;
constexpr uint32 EnvelopeMode = 5;
constexpr uint32 EnvelopeFinished = 0;
constexpr uint32 EnvelopeOut = 1;
// 블록 시간(초)이다.
constexpr double BlockSeconds =
    static_cast<double>(SoundGraphBlockFrames) / static_cast<double>(audio::DefaultMixSampleRate);
// 블록 3.7개 길이 Duration — 끝 블록에서 0.3 블록(76.8 frame) 넘쳐 OnFinished frame은 256 − 77이다.
constexpr double EnvelopeBlocks = 3.7;
constexpr uint32 EnvelopeFinishFrame = SoundGraphBlockFrames - 77;
constexpr uint32 LastBlockFrame = SoundGraphBlockFrames - 1;
// 기본 버퍼(4096)보다 큰 FixedResolution 표본 수다.
constexpr uint32 LargeSamples = audio::WaveTableMaxPowerOfTwoSamples * 2;

constexpr int32 InterpolationOf(audio::WaveTableInterpolation interpolation) noexcept {
    return static_cast<int32>(interpolation);
}

bool Near(float actual, float expected) noexcept {
    return math::Abs(actual - expected) <= Tolerance;
}

// 표 하나를 bank 끝에 더한다.
bool AddEntry(WaveTableBankData& bank, audio::WaveTableBitDepth bitDepth, Span<const float> samples,
              float finalValue) noexcept {
    audio::WaveTableData table(bank.tables.GetAllocator());
    return table.Assign(bitDepth, samples, finalValue).IsOk() &&
           bank.tables.TryPushBack(Move(table));
}

SharedPtr<WaveTableBankData> MakeBank(Allocator& allocator, audio::WaveTableSampleMode mode,
                                      bool bipolar) noexcept {
    auto made = SharedPtr<WaveTableBankData>::TryMake(allocator, allocator);
    if (!made) {
        return {};
    }

    made.Value()->sampleMode = mode;
    made.Value()->bipolar = bipolar;
    return Move(made.Value());
}

// 표본이 모두 value인 4표본 Float 표를 더한다.
bool AddConstant(WaveTableBankData& bank, float value) noexcept {
    const float samples[] = {value, value, value, value};
    return AddEntry(bank, audio::WaveTableBitDepth::Float, Span<const float>(samples), value);
}

// count개 표본이 모두 value인 Float 표를 더한다.
bool AddFilled(Allocator& allocator, WaveTableBankData& bank, uint32 count, float value) noexcept {
    Array<float> samples(allocator);
    if (!samples.TryResize(count)) {
        return false;
    }

    for (float& sample : samples) {
        sample = value;
    }

    return AddEntry(bank, audio::WaveTableBitDepth::Float, samples.View(), value);
}

float BlendedSample(const SoundWaveTableView& view, uint32 index) noexcept {
    return view.View().Sample(index);
}

} // namespace

// Evaluate: phase = clamp(Input, 0, 1)의 단일 표본 Hold다. 보간 셋, 끝 구간은 [마지막 표본,
// finalValue] 두 표본 보간, phase 1은 finalValue다.
TEST(SoundGraph_WaveTableEvaluate) {
    SystemAllocator allocator;
    audio::WaveTableData table(allocator);
    const float samples[] = {0.0f, 1.0f, 0.0f, -1.0f};
    REQUIRE(table.Assign(audio::WaveTableBitDepth::Float, Span<const float>(samples), 0.5f));
    NodeHarness node("Sound.WaveTableEvaluate", SoundNodeSettings{});
    CHECK(node.Layout().inputs[EvaluateInterpolation].defaultValue.intValue ==
          InterpolationOf(audio::WaveTableInterpolation::Linear));
    node.SetWaveTable(EvaluateTable, SoundWaveTableView::From(table.View()));
    const auto evaluate = [&](float input) noexcept {
        node.SetFloat(EvaluateInput, input);
        node.Run();
        return node.FloatOut(0);
    };

    CHECK(Near(evaluate(0.0f), 0.0f));
    CHECK(Near(evaluate(0.25f), 1.0f));
    CHECK(Near(evaluate(0.125f), 0.5f));
    // 끝 구간(색인 3.6): −1·0.4 + 0.5·0.6.
    CHECK(Near(evaluate(0.9f), -0.1f));
    CHECK(Near(evaluate(1.0f), 0.5f));
    CHECK(Near(evaluate(2.0f), 0.5f));
    CHECK(Near(evaluate(-1.0f), 0.0f));
    // NaN은 0, ±inf는 자르기(UE Clamp)다.
    const float infinity = NumericLimits<float>::Max() * 2.0f;
    CHECK(Near(evaluate(infinity - infinity), 0.0f));
    CHECK(Near(evaluate(infinity), 0.5f));
    CHECK(Near(evaluate(-infinity), 0.0f));

    node.SetInt(EvaluateInterpolation, InterpolationOf(audio::WaveTableInterpolation::None));
    CHECK(Near(evaluate(0.125f), 0.0f));
    // 범위 밖 Interpolation은 자른다(음수 None, 큰 값 Cubic).
    node.SetInt(EvaluateInterpolation, -3);
    CHECK(Near(evaluate(0.125f), 0.0f));
    node.SetInt(EvaluateInterpolation, 7);
    const float cubic =
        audio::SampleWaveTable(table.View(), 0.5, audio::WaveTableInterpolation::Cubic);
    CHECK(Near(evaluate(0.125f), cubic));
    CHECK(!Near(cubic, 0.5f));

    node.SetWaveTable(EvaluateTable, SoundWaveTableView{});
    CHECK(evaluate(0.25f) == 0.0f);
}

// Bank Evaluate: |Index|를 entry 수로 감아 floor·다음 entry를 소수부로 섞는다. 양극 bank의 음수
// Input은 frac로 감기고 단극은 0으로 자른다.
TEST(SoundGraph_WaveTableBankEvaluate) {
    SystemAllocator allocator;
    auto bank = MakeBank(allocator, audio::WaveTableSampleMode::FixedResolution, true);
    REQUIRE(bank);
    REQUIRE(AddConstant(*bank, 0.2f));
    REQUIRE(AddConstant(*bank, 0.6f));
    REQUIRE(AddConstant(*bank, -0.4f));
    NodeHarness node("Sound.WaveTableBankEvaluate", SoundNodeSettings{});
    node.SetWaveTableBank(BankEvaluateBank, bank.Get());
    const auto evaluate = [&](float index) noexcept {
        node.SetFloat(BankEvaluateIndex, index);
        node.Run();
        return node.FloatOut(0);
    };

    CHECK(Near(evaluate(0.0f), 0.2f));
    CHECK(Near(evaluate(0.5f), 0.4f));
    // 끝 entry와 첫 entry를 섞는다.
    CHECK(Near(evaluate(2.5f), -0.1f));
    // |−1.25| = 1.25.
    CHECK(Near(evaluate(-1.25f), 0.35f));
    CHECK(Near(evaluate(-1.25f), 0.35f));
    CHECK(Near(evaluate(3.5f), 0.4f));
    // 유한하지 않은 Index는 0이다.
    const float infinity = NumericLimits<float>::Max() * 2.0f;
    CHECK(Near(evaluate(infinity), 0.2f));
    CHECK(Near(evaluate(-infinity), 0.2f));
    CHECK(Near(evaluate(infinity - infinity), 0.2f));

    // 음수 Input: 양극은 frac로 감기고(−0.75 → 0.25), 단극은 0으로 자른다.
    auto ramp = MakeBank(allocator, audio::WaveTableSampleMode::FixedResolution, true);
    REQUIRE(ramp);
    const float rising[] = {0.0f, 0.25f, 0.5f, 0.75f};
    REQUIRE(AddEntry(*ramp, audio::WaveTableBitDepth::Float, Span<const float>(rising), 1.0f));
    node.SetWaveTableBank(BankEvaluateBank, ramp.Get());
    node.SetFloat(BankEvaluateInput, -0.75f);
    CHECK(Near(evaluate(0.0f), 0.25f));
    // Input +inf는 1(finalValue), NaN은 0이다.
    node.SetFloat(BankEvaluateInput, infinity);
    CHECK(Near(evaluate(0.0f), 1.0f));
    node.SetFloat(BankEvaluateInput, infinity - infinity);
    CHECK(Near(evaluate(0.0f), 0.0f));
    ramp->bipolar = false;
    node.SetFloat(BankEvaluateInput, -0.5f);
    CHECK(Near(evaluate(0.0f), 0.0f));
}

// Bank Evaluate 캐시: 같은 bank·Index·Input·Interpolation이면 다시 계산하지 않고, bank가 바뀌면
// 새로 계산한다(UE는 앞 bank 값을 낸다 — 고침). bank가 없거나 비면 0이다.
TEST(SoundGraph_WaveTableBankEvaluateCache) {
    SystemAllocator allocator;
    auto first = MakeBank(allocator, audio::WaveTableSampleMode::FixedResolution, true);
    auto second = MakeBank(allocator, audio::WaveTableSampleMode::FixedResolution, true);
    auto empty = MakeBank(allocator, audio::WaveTableSampleMode::FixedResolution, true);
    REQUIRE(first && second && empty);
    REQUIRE(AddConstant(*first, 0.2f));
    REQUIRE(AddConstant(*second, 0.9f));
    NodeHarness node("Sound.WaveTableBankEvaluate", SoundNodeSettings{});
    node.SetWaveTableBank(BankEvaluateBank, first.Get());
    node.SetFloat(BankEvaluateIndex, -0.0f);
    node.Run();
    CHECK(Near(node.FloatOut(0), 0.2f));

    // 같은 입력이면 캐시 값이다(표를 바꿔도 — 캐시가 있다는 확인).
    const float changed[] = {0.7f, 0.7f, 0.7f, 0.7f};
    REQUIRE(
        first->tables[0].Assign(audio::WaveTableBitDepth::Float, Span<const float>(changed), 0.7f));
    node.Run();
    CHECK(Near(node.FloatOut(0), 0.2f));
    node.SetFloat(BankEvaluateInput, 0.5f);
    node.Run();
    CHECK(Near(node.FloatOut(0), 0.7f));
    node.SetInt(BankEvaluateInterpolation, InterpolationOf(audio::WaveTableInterpolation::Cubic));
    node.Run();
    CHECK(Near(node.FloatOut(0), 0.7f));

    node.SetWaveTableBank(BankEvaluateBank, second.Get());
    node.Run();
    CHECK(Near(node.FloatOut(0), 0.9f));

    node.SetWaveTableBank(BankEvaluateBank, empty.Get());
    node.Run();
    CHECK(node.FloatOut(0) == 0.0f);
    node.SetWaveTableBank(BankEvaluateBank, nullptr);
    node.Run();
    CHECK(node.FloatOut(0) == 0.0f);
    node.SetWaveTableBank(BankEvaluateBank, second.Get());
    node.Run();
    CHECK(Near(node.FloatOut(0), 0.9f));
}

// Get: 소수부 0·entry 하나·FixedSampleRate는 entry를 그대로 가리키고, FixedResolution 소수부는
// floor·다음 entry를 섞은 Float 표(finalValue도 섞음)다. |Index|를 entry 수로 감는다.
TEST(SoundGraph_WaveTableGet) {
    SystemAllocator allocator;
    auto bank = MakeBank(allocator, audio::WaveTableSampleMode::FixedResolution, true);
    REQUIRE(bank);
    const float shape[] = {0.0f, 0.5f, 1.0f, 0.5f};
    const float ones[] = {1.0f, 1.0f, 1.0f, 1.0f};
    REQUIRE(AddEntry(*bank, audio::WaveTableBitDepth::Float, Span<const float>(shape), 0.25f));
    REQUIRE(AddEntry(*bank, audio::WaveTableBitDepth::Pcm16, Span<const float>(ones), 1.0f));
    REQUIRE(AddConstant(*bank, -1.0f));
    NodeHarness node("Sound.WaveTableGet", SoundNodeSettings{}, 0, 0, true);
    node.SetWaveTableBank(GetBank, bank.Get());
    const auto get = [&](float index) noexcept {
        node.SetFloat(GetIndex, index);
        node.Run();
        return node.WaveTableOut(0);
    };

    SoundWaveTableView out = get(0.0f);
    CHECK(out.data == bank->Table(0).data);
    CHECK(out.View().count == 4);
    out = get(1.0f);
    CHECK(out.data == bank->Table(1).data);
    CHECK(out.View().bitDepth == audio::WaveTableBitDepth::Pcm16);

    out = get(0.25f);
    CHECK(out.data != bank->Table(0).data);
    CHECK(out.data != bank->Table(1).data);
    CHECK(out.View().bitDepth == audio::WaveTableBitDepth::Float);
    CHECK(out.View().count == 4);
    CHECK(Near(BlendedSample(out, 0), 0.25f));
    CHECK(Near(BlendedSample(out, 1), 0.625f));
    CHECK(Near(BlendedSample(out, 2), 1.0f));
    CHECK(Near(out.finalValue, 0.4375f));

    // 끝 entry와 첫 entry를 섞는다.
    out = get(2.5f);
    CHECK(Near(BlendedSample(out, 0), -0.5f));
    CHECK(Near(BlendedSample(out, 2), 0.0f));
    CHECK(Near(out.finalValue, -0.375f));
    // |−4.75| mod 3 = 1.75.
    out = get(-4.75f);
    CHECK(Near(BlendedSample(out, 3), -0.5f));
    CHECK(Near(out.finalValue, -0.5f));
    const SoundWaveTableView again = get(-4.75f);
    CHECK(again.data == out.data);
    CHECK(Near(BlendedSample(again, 3), -0.5f));

    // FixedSampleRate·entry 하나는 floor entry를 그대로 가리킨다(길이가 달라도).
    auto rate = MakeBank(allocator, audio::WaveTableSampleMode::FixedSampleRate, true);
    auto single = MakeBank(allocator, audio::WaveTableSampleMode::FixedResolution, true);
    REQUIRE(rate && single);
    REQUIRE(AddConstant(*rate, 0.3f));
    REQUIRE(AddEntry(*rate, audio::WaveTableBitDepth::Float, Span<const float>(ones, 2), 1.0f));
    REQUIRE(AddConstant(*single, 0.8f));
    node.SetWaveTableBank(GetBank, rate.Get());
    out = get(0.5f);
    CHECK(out.data == rate->Table(0).data);
    out = get(1.5f);
    CHECK(out.data == rate->Table(1).data);
    CHECK(out.View().count == 2);
    node.SetWaveTableBank(GetBank, single.Get());
    out = get(0.7f);
    CHECK(out.data == single->Table(0).data);

    // bank가 없거나 비면 빈 표다.
    auto empty = MakeBank(allocator, audio::WaveTableSampleMode::FixedResolution, true);
    REQUIRE(empty);
    node.SetWaveTableBank(GetBank, empty.Get());
    CHECK(get(0.0f).View().count == 0);
    node.SetWaveTableBank(GetBank, nullptr);
    out = get(0.0f);
    CHECK(out.View().count == 0);
    CHECK(out.data == nullptr);
}

// Get 버퍼: 크기는 max(4096, 스냅숏 FixedResolution bank 표본 수)다. 스냅숏에 없는 큰 bank는 섞지
// 않고 floor entry를 가리키며 waveTableUnblended를 센다(바뀐 색인마다 한 번).
TEST(SoundGraph_WaveTableGetBuffer) {
    SystemAllocator allocator;
    auto large = MakeBank(allocator, audio::WaveTableSampleMode::FixedResolution, true);
    REQUIRE(large);
    REQUIRE(AddFilled(allocator, *large, LargeSamples, 0.0f));
    REQUIRE(AddFilled(allocator, *large, LargeSamples, 1.0f));
    SoundGeneratorWaveTableBanks banks;
    banks.banks[banks.count++] = WaveTableBankRef(large);
    NodeHarness sized("Sound.WaveTableGet", SoundNodeSettings{}, 0, 0, true, &banks);
    sized.SetWaveTableBank(GetBank, large.Get());
    sized.SetFloat(GetIndex, 0.5f);
    sized.Run();
    SoundWaveTableView out = sized.WaveTableOut(0);
    CHECK(out.View().count == LargeSamples);
    CHECK(Near(BlendedSample(out, LargeSamples - 1), 0.5f));

    SoundGraphServices services;
    NodeHarness unsized("Sound.WaveTableGet", SoundNodeSettings{}, 0, 0, true);
    unsized.SetServices(&services);
    unsized.SetWaveTableBank(GetBank, large.Get());
    unsized.SetFloat(GetIndex, 0.5f);
    unsized.Run();
    out = unsized.WaveTableOut(0);
    CHECK(out.data == large->Table(0).data);
    CHECK(services.waveTableUnblended == 1);
    unsized.Run();
    CHECK(services.waveTableUnblended == 1);
    unsized.SetFloat(GetIndex, 0.75f);
    unsized.Run();
    CHECK(services.waveTableUnblended == 2);

    // 기본 버퍼(4096) 안의 bank는 스냅숏 없이도 섞는다.
    auto fits = MakeBank(allocator, audio::WaveTableSampleMode::FixedResolution, true);
    REQUIRE(fits);
    REQUIRE(AddFilled(allocator, *fits, audio::WaveTableMaxPowerOfTwoSamples, 0.0f));
    REQUIRE(AddFilled(allocator, *fits, audio::WaveTableMaxPowerOfTwoSamples, 1.0f));
    unsized.SetWaveTableBank(GetBank, fits.Get());
    unsized.SetFloat(GetIndex, 0.25f);
    unsized.Run();
    out = unsized.WaveTableOut(0);
    CHECK(out.View().count == audio::WaveTableMaxPowerOfTwoSamples);
    CHECK(Near(BlendedSample(out, audio::WaveTableMaxPowerOfTwoSamples - 1), 0.25f));
    CHECK(services.waveTableUnblended == 2);

    // 서비스가 없어도(미리 듣기) 큰 bank는 floor entry다.
    NodeHarness quiet("Sound.WaveTableGet", SoundNodeSettings{}, 0, 0, true);
    quiet.SetWaveTableBank(GetBank, large.Get());
    quiet.SetFloat(GetIndex, 1.5f);
    quiet.Run();
    CHECK(quiet.WaveTableOut(0).data == large->Table(1).data);
}

// Get Reset: init을 다시 부르면 같은 자원 버퍼를 쓰고 캐시가 지워져 다음 블록에 다시 섞는다.
TEST(SoundGraph_WaveTableGetReset) {
    SystemAllocator allocator;
    auto bank = MakeBank(allocator, audio::WaveTableSampleMode::FixedResolution, true);
    REQUIRE(bank);
    REQUIRE(AddConstant(*bank, 0.0f));
    REQUIRE(AddConstant(*bank, 1.0f));
    NodeHarness node("Sound.WaveTableGet", SoundNodeSettings{}, 0, 0, true);
    node.SetWaveTableBank(GetBank, bank.Get());
    node.SetFloat(GetIndex, 0.5f);
    node.Run();
    const SoundWaveTableView first = node.WaveTableOut(0);
    CHECK(Near(BlendedSample(first, 0), 0.5f));
    // 표 내용을 바꿔도 같은 bank·색인이면 캐시다.
    const float twos[] = {0.5f, 0.5f, 0.5f, 0.5f};
    REQUIRE(bank->tables[0].Assign(audio::WaveTableBitDepth::Float, Span<const float>(twos), 0.5f));
    node.Run();
    CHECK(Near(BlendedSample(node.WaveTableOut(0), 0), 0.5f));
    node.Reinit();
    node.Run();
    const SoundWaveTableView again = node.WaveTableOut(0);
    CHECK(again.data == first.data);
    CHECK(Near(BlendedSample(again, 0), 0.75f));
}

namespace {

// Envelope 노드다(경사 표 [0, 0.25, 0.5, 0.75] finalValue 1, Duration = 블록 3.7개).
struct EnvelopeFixture {
    SystemAllocator allocator;
    audio::WaveTableData table{allocator};
    NodeHarness node{"Sound.WaveTableEnvelope", SoundNodeSettings{}};

    explicit EnvelopeFixture(audio::WaveTableSingleSampleMode mode) noexcept {
        const float rising[] = {0.0f, 0.25f, 0.5f, 0.75f};
        (void)table.Assign(audio::WaveTableBitDepth::Float, Span<const float>(rising), 1.0f);
        node.SetWaveTable(EnvelopeTable, SoundWaveTableView::From(table.View()));
        node.SetTime(EnvelopeDuration, BlockSeconds * EnvelopeBlocks);
        node.SetInt(EnvelopeMode, static_cast<int32>(mode));
    }

    float Run() noexcept {
        node.Run();
        return node.FloatOut(EnvelopeOut);
    }

    const TriggerBuffer& Finished() noexcept {
        return node.TriggerOut(EnvelopeFinished);
    }
};

// 끝 구간(색인 > 3) 값: [0.75, end] 두 표본을 소수부 fraction에서 선형으로 읽는다.
float TailValue(float phase, float end) noexcept {
    const float index = phase * 4.0f;
    const float fraction = index - 3.0f;
    return 0.75f * (1.0f - fraction) + end * fraction;
}

} // namespace

// Envelope: Play 블록부터 경과/Duration 위치 값이고, 넘친 블록에 넘친 지점 frame으로 OnFinished,
// 뒤는 Mode 정지 값(Zero 0·Unit 1·Hold finalValue)이다. 시작 전도 정지 값이다.
TEST(SoundGraph_WaveTableEnvelope) {
    struct Case {
        audio::WaveTableSingleSampleMode mode;
        float stop;
    };

    const Case cases[] = {{audio::WaveTableSingleSampleMode::Zero, 0.0f},
                          {audio::WaveTableSingleSampleMode::Unit, 1.0f},
                          {audio::WaveTableSingleSampleMode::Hold, 1.0f}};
    for (const Case& test : cases) {
        EnvelopeFixture envelope(test.mode);
        CHECK(Near(envelope.Run(), test.stop));
        envelope.node.TriggerIn(EnvelopePlay).Add(10);
        CHECK(Near(envelope.Run(), 0.0f));
        CHECK(Near(envelope.Run(), static_cast<float>(1.0 / EnvelopeBlocks)));
        CHECK(Near(envelope.Run(), static_cast<float>(2.0 / EnvelopeBlocks)));
        CHECK(!envelope.Finished().IsTriggered());
        const auto phase = static_cast<float>(3.0 / EnvelopeBlocks);
        CHECK(Near(envelope.Run(), TailValue(phase, test.stop)));
        CHECK(SameFrames(envelope.Finished(), {EnvelopeFinishFrame}));
        CHECK(Near(envelope.Run(), test.stop));
        CHECK(!envelope.Finished().IsTriggered());
    }
}

// Loop: 끝 구간은 처음 표본과 잇고, 넘치면 감아 계속한다(넘친 지점 frame에 OnFinished). Duration이
// 블록 시간의 정수배이면 그 주기마다 끝난다(UE >는 한 블록 늦다 — 고침). Mode는 [0, 3]로 자른다.
TEST(SoundGraph_WaveTableEnvelopeLoop) {
    EnvelopeFixture envelope(audio::WaveTableSingleSampleMode::Loop);
    CHECK(Near(envelope.Run(), 0.0f));
    envelope.node.TriggerIn(EnvelopePlay).Add(0);
    (void)envelope.Run();
    (void)envelope.Run();
    (void)envelope.Run();
    const auto phase = static_cast<float>(3.0 / EnvelopeBlocks);
    CHECK(Near(envelope.Run(), TailValue(phase, 0.0f)));
    CHECK(SameFrames(envelope.Finished(), {EnvelopeFinishFrame}));
    // 감은 경과 0.3 블록.
    CHECK(Near(envelope.Run(), static_cast<float>(0.3 / EnvelopeBlocks)));
    CHECK(!envelope.Finished().IsTriggered());

    envelope.node.SetTime(EnvelopeDuration, BlockSeconds * 2.0);
    envelope.node.SetInt(EnvelopeMode, 9);
    envelope.node.TriggerIn(EnvelopePlay).Add(0);
    CHECK(Near(envelope.Run(), 0.0f));
    CHECK(!envelope.Finished().IsTriggered());
    CHECK(Near(envelope.Run(), 0.5f));
    CHECK(SameFrames(envelope.Finished(), {LastBlockFrame}));
    CHECK(Near(envelope.Run(), 0.0f));
    CHECK(!envelope.Finished().IsTriggered());
    CHECK(Near(envelope.Run(), 0.5f));
    CHECK(SameFrames(envelope.Finished(), {LastBlockFrame}));

    // 음수 Mode는 Zero다.
    envelope.node.SetInt(EnvelopeMode, -1);
    envelope.node.TriggerIn(EnvelopeStop).Add(4);
    CHECK(Near(envelope.Run(), 0.0f));
    CHECK(SameFrames(envelope.Finished(), {4}));
}

// 재생 중 Duration을 줄여 경과가 크게 넘치면 넘침이 블록보다 커 frame 0에 OnFinished 하나다. Loop는
// 한 번에 감고(4 블록 mod 1.5 = 1) 다음 블록은 0.5 블록 넘쳐 frame 128에 다시 감는다.
TEST(SoundGraph_WaveTableEnvelopeShortened) {
    for (const bool loop : {false, true}) {
        EnvelopeFixture envelope(loop ? audio::WaveTableSingleSampleMode::Loop
                                      : audio::WaveTableSingleSampleMode::Zero);
        envelope.node.TriggerIn(EnvelopePlay).Add(0);
        (void)envelope.Run();
        (void)envelope.Run();
        (void)envelope.Run();
        envelope.node.SetTime(EnvelopeDuration, BlockSeconds * 1.5);
        (void)envelope.Run();
        CHECK(SameFrames(envelope.Finished(), {0}));
        // Loop: 경과 4 블록을 1.5로 감은 1 블록(위치 2/3), 아니면 정지 값이다.
        CHECK(Near(envelope.Run(), loop ? 2.0f / 3.0f : 0.0f));
        if (loop) {
            CHECK(SameFrames(envelope.Finished(), {SoundGraphBlockFrames / 2}));
        } else {
            CHECK(!envelope.Finished().IsTriggered());
        }
    }
}

// Stop: 같은 frame이면 Stop이 이기고(서 있으면 OnFinished 없음), 산 envelope은 Stop frame에
// 끝난다. 같은 블록에서 Stop 뒤 Play면 재생이다. Duration은 블록 시간보다 짧지 않다.
TEST(SoundGraph_WaveTableEnvelopeStop) {
    EnvelopeFixture envelope(audio::WaveTableSingleSampleMode::Unit);
    envelope.node.TriggerIn(EnvelopePlay).Add(5);
    envelope.node.TriggerIn(EnvelopeStop).Add(5);
    CHECK(Near(envelope.Run(), 1.0f));
    CHECK(!envelope.Finished().IsTriggered());

    envelope.node.TriggerIn(EnvelopeStop).Add(3);
    envelope.node.TriggerIn(EnvelopePlay).Add(9);
    CHECK(Near(envelope.Run(), 0.0f));
    envelope.node.TriggerIn(EnvelopeStop).Add(7);
    CHECK(Near(envelope.Run(), 1.0f));
    CHECK(SameFrames(envelope.Finished(), {7}));
    envelope.node.TriggerIn(EnvelopeStop).Add(2);
    CHECK(Near(envelope.Run(), 1.0f));
    CHECK(!envelope.Finished().IsTriggered());

    // Duration 0은 블록 시간이다: 한 블록 뒤 끝(넘침 0 — 마지막 frame).
    envelope.node.SetTime(EnvelopeDuration, 0.0);
    envelope.node.TriggerIn(EnvelopePlay).Add(0);
    CHECK(Near(envelope.Run(), 0.0f));
    CHECK(SameFrames(envelope.Finished(), {LastBlockFrame}));
    CHECK(Near(envelope.Run(), 1.0f));
    // NaN·음수 Duration도 블록 시간이다.
    const double largest = NumericLimits<double>::Max();
    const double infinity = largest * 2.0;
    for (const double duration : {infinity - infinity, -1.0}) {
        envelope.node.SetTime(EnvelopeDuration, duration);
        envelope.node.TriggerIn(EnvelopePlay).Add(0);
        CHECK(Near(envelope.Run(), 0.0f));
        CHECK(SameFrames(envelope.Finished(), {LastBlockFrame}));
    }

    // 빈 표에서 Play(frame 37)는 frame 0에 끝난다(UE와 같다).
    envelope.node.SetTime(EnvelopeDuration, BlockSeconds * EnvelopeBlocks);
    envelope.node.SetWaveTable(EnvelopeTable, SoundWaveTableView{});
    envelope.node.TriggerIn(EnvelopePlay).Add(37);
    CHECK(Near(envelope.Run(), 1.0f));
    CHECK(SameFrames(envelope.Finished(), {0}));
    envelope.node.SetWaveTable(EnvelopeTable, SoundWaveTableView::From(envelope.table.View()));

    // 빈 표: 산 envelope은 frame 0에 끝난다.
    envelope.node.SetTime(EnvelopeDuration, BlockSeconds * EnvelopeBlocks);
    envelope.node.TriggerIn(EnvelopePlay).Add(0);
    (void)envelope.Run();
    envelope.node.SetWaveTable(EnvelopeTable, SoundWaveTableView{});
    CHECK(Near(envelope.Run(), 1.0f));
    CHECK(SameFrames(envelope.Finished(), {0}));
    CHECK(Near(envelope.Run(), 1.0f));
    CHECK(!envelope.Finished().IsTriggered());
}

// Pause: 산 envelope에서 뒤집고 멈춘 동안 내내 마지막 값이다(UE는 둘째 블록부터 정지 값 — 고침).
// 멈춘 채 Stop은 그 블록부터 정지 값(UE와 같음), 같은 블록 Play 뒤 Pause는 시작 값(UE는 정지
// 값)이고, Play 앞 Pause는 무시한다.
TEST(SoundGraph_WaveTableEnvelopePause) {
    EnvelopeFixture envelope(audio::WaveTableSingleSampleMode::Zero);
    envelope.node.TriggerIn(EnvelopePause).Add(1);
    CHECK(Near(envelope.Run(), 0.0f));
    envelope.node.TriggerIn(EnvelopePlay).Add(0);
    (void)envelope.Run();
    const float second = envelope.Run();
    CHECK(Near(second, static_cast<float>(1.0 / EnvelopeBlocks)));
    envelope.node.TriggerIn(EnvelopePause).Add(30);
    CHECK(Near(envelope.Run(), second));
    CHECK(Near(envelope.Run(), second));
    envelope.node.TriggerIn(EnvelopePause).Add(30);
    CHECK(Near(envelope.Run(), static_cast<float>(2.0 / EnvelopeBlocks)));
    envelope.node.TriggerIn(EnvelopePause).Add(30);
    (void)envelope.Run();
    envelope.node.TriggerIn(EnvelopeStop).Add(12);
    CHECK(Near(envelope.Run(), 0.0f));
    CHECK(SameFrames(envelope.Finished(), {12}));
    // 서 있으면 Pause는 무시한다.
    envelope.node.TriggerIn(EnvelopePause).Add(3);
    CHECK(Near(envelope.Run(), 0.0f));

    const float shifted[] = {0.5f, 0.5f, 1.0f, 1.0f};
    audio::WaveTableData start(envelope.allocator);
    REQUIRE(start.Assign(audio::WaveTableBitDepth::Float, Span<const float>(shifted), 1.0f));
    envelope.node.SetWaveTable(EnvelopeTable, SoundWaveTableView::From(start.View()));
    envelope.node.TriggerIn(EnvelopePlay).Add(2);
    envelope.node.TriggerIn(EnvelopePause).Add(8);
    CHECK(Near(envelope.Run(), 0.5f));
    CHECK(Near(envelope.Run(), 0.5f));
    // Play 앞 Pause는 무시한다.
    envelope.node.TriggerIn(EnvelopePause).Add(1);
    envelope.node.TriggerIn(EnvelopePlay).Add(4);
    CHECK(Near(envelope.Run(), 0.5f));
    // 색인 4/3.7 = 1.08: 0.5와 1.0 사이.
    CHECK(Near(envelope.Run(), 0.5f + static_cast<float>(4.0 / EnvelopeBlocks - 1.0) * 0.5f));
}

namespace {

// Oscillator·Player 핀이다.
constexpr uint32 OscillatorPlay = 0;
constexpr uint32 OscillatorStop = 1;
constexpr uint32 OscillatorTable = 2;
constexpr uint32 OscillatorSync = 3;
constexpr uint32 OscillatorFrequency = 4;
constexpr uint32 OscillatorPhase = 5;
constexpr uint32 PlayerPlay = 0;
constexpr uint32 PlayerStop = 1;
constexpr uint32 PlayerSync = 2;
constexpr uint32 PlayerBank = 3;
constexpr uint32 PlayerIndex = 4;
constexpr uint32 PlayerPitch = 5;
constexpr uint32 PlayerLoop = 6;
constexpr uint32 PlayerPhase = 7;
constexpr uint32 PlayerOut = 0;
constexpr uint32 PlayerFinished = 1;
// 블록마다 반 주기인 주파수다(48 kHz·256 frame에서 93.75 Hz — 4표본 표의 색인 1/128씩).
constexpr float HalfCyclePerBlock = static_cast<float>(audio::DefaultMixSampleRate) /
                                    static_cast<float>(SoundGraphBlockFrames) / 2.0f;
// one-shot이 둘째 블록 frame 44에 끝나는 표본 수다(색인 1씩 — 256 + 44).
constexpr uint32 LongEntrySamples = SoundGraphBlockFrames + 44;
constexpr uint32 LongEntryEnd = 44;
// Pitch Shift 자르기 한계(반음)다.
constexpr float MaxPitchShift = 72.0f;

const float RampSamples[] = {0.0f, 0.25f, 0.5f, 0.75f};

bool Silent(const float* out, uint32 from, uint32 to) noexcept {
    for (uint32 frame = from; frame < to; ++frame) {
        if (out[frame] != 0.0f) {
            return false;
        }
    }

    return true;
}

} // namespace

// Oscillator: 처음은 멈춤, Play(블록 단위)부터 freq·블록 frame/표본률 주기로 표를 돌고 다음 블록에
// 이어진다. Sync frame은 처음부터, Phase Modulator는 표 길이 비율로 민다.
TEST(SoundGraph_WaveTableOscillator) {
    SystemAllocator allocator;
    audio::WaveTableData table(allocator);
    REQUIRE(table.Assign(audio::WaveTableBitDepth::Float, Span<const float>(RampSamples), 0.0f));
    NodeHarness node("Sound.WaveTableOscillator", SoundNodeSettings{});
    CHECK(node.Layout().inputs[OscillatorFrequency].defaultValue.floatValue == 440.0f);
    node.SetWaveTable(OscillatorTable, SoundWaveTableView::From(table.View()));
    node.SetFloat(OscillatorFrequency, HalfCyclePerBlock);
    node.Run();
    CHECK(Silent(node.AudioOut(0), 0, SoundGraphBlockFrames));

    node.TriggerIn(OscillatorPlay).Add(10);
    node.Run();
    // 색인 frame/128: frame 64는 0.5 → 0.125.
    CHECK(Near(node.AudioOut(0)[0], 0.0f));
    CHECK(Near(node.AudioOut(0)[64], 0.125f));
    node.Run();
    CHECK(Near(node.AudioOut(0)[0], 0.5f));

    // Sync frame 100에서 처음부터 읽는다.
    node.TriggerIn(OscillatorSync).Add(100);
    node.Run();
    CHECK(Near(node.AudioOut(0)[100], 0.0f));
    CHECK(Near(node.AudioOut(0)[164], 0.125f));

    // Stop(같은 frame Play면 Stop)은 무음이고 위상은 그대로다.
    node.TriggerIn(OscillatorPlay).Add(20);
    node.TriggerIn(OscillatorStop).Add(20);
    node.Run();
    CHECK(Silent(node.AudioOut(0), 0, SoundGraphBlockFrames));
    node.Run();
    CHECK(Silent(node.AudioOut(0), 0, SoundGraphBlockFrames));
    // 앞 블록 끝 색인 = (256 − 100)/128.
    node.TriggerIn(OscillatorPlay).Add(0);
    node.Run();
    CHECK(Near(node.AudioOut(0)[0], 0.25f * 156.0f / 128.0f));

    // Phase Modulator 0.25는 색인 1을 민다.
    NodeHarness modulated("Sound.WaveTableOscillator", SoundNodeSettings{});
    modulated.SetWaveTable(OscillatorTable, SoundWaveTableView::From(table.View()));
    modulated.SetFloat(OscillatorFrequency, HalfCyclePerBlock);
    for (uint32 frame = 0; frame < SoundGraphBlockFrames; ++frame) {
        modulated.AudioIn(OscillatorPhase)[frame] = 0.25f;
    }

    modulated.TriggerIn(OscillatorPlay).Add(0);
    modulated.Run();
    CHECK(Near(modulated.AudioOut(0)[0], 0.25f));

    // 빈 표는 무음이다.
    modulated.SetWaveTable(OscillatorTable, SoundWaveTableView{});
    modulated.Run();
    CHECK(Silent(modulated.AudioOut(0), 0, SoundGraphBlockFrames));
}

// Player: entry를 2^(pitch/12)·(bank 표본률/장치 표본률) 비로 한 번 읽고(one-shot) 끝 frame부터
// 무음· On Finished다. Play는 처음부터 다시(UE는 끝난 one-shot을 다시 못 낸다 — 고침), Loop는
// 감는다.
TEST(SoundGraph_WaveTablePlayer) {
    SystemAllocator allocator;
    auto bank = MakeBank(allocator, audio::WaveTableSampleMode::FixedResolution, true);
    REQUIRE(bank);
    REQUIRE(AddEntry(*bank, audio::WaveTableBitDepth::Float, Span<const float>(RampSamples), 0.0f));
    NodeHarness node("Sound.WaveTablePlayer", SoundNodeSettings{});
    node.SetWaveTableBank(PlayerBank, bank.Get());
    node.TriggerIn(PlayerPlay).Add(30);
    node.Run();
    const float* out = node.AudioOut(PlayerOut);
    CHECK(Near(out[1], 0.25f));
    CHECK(Near(out[3], 0.75f));
    CHECK(Silent(out, 4, SoundGraphBlockFrames));
    CHECK(SameFrames(node.TriggerOut(PlayerFinished), {4}));
    node.Run();
    CHECK(Silent(node.AudioOut(PlayerOut), 0, SoundGraphBlockFrames));
    CHECK(!node.TriggerOut(PlayerFinished).IsTriggered());

    // 끝난 뒤 Play는 처음부터 다시 낸다.
    node.TriggerIn(PlayerPlay).Add(0);
    node.Run();
    CHECK(Near(node.AudioOut(PlayerOut)[1], 0.25f));
    CHECK(SameFrames(node.TriggerOut(PlayerFinished), {4}));

    // Pitch Shift ±12는 두 배·절반 속도다.
    node.SetFloat(PlayerPitch, 12.0f);
    node.TriggerIn(PlayerPlay).Add(0);
    node.Run();
    CHECK(Near(node.AudioOut(PlayerOut)[1], 0.5f));
    CHECK(SameFrames(node.TriggerOut(PlayerFinished), {2}));
    node.SetFloat(PlayerPitch, -12.0f);
    node.TriggerIn(PlayerPlay).Add(0);
    node.Run();
    CHECK(Near(node.AudioOut(PlayerOut)[1], 0.125f));
    CHECK(SameFrames(node.TriggerOut(PlayerFinished), {8}));

    // FixedSampleRate bank(24 kHz)는 장치 표본률 비 1/2이다.
    auto rated = MakeBank(allocator, audio::WaveTableSampleMode::FixedSampleRate, true);
    REQUIRE(rated);
    rated->sampleRate = audio::DefaultMixSampleRate / 2;
    REQUIRE(
        AddEntry(*rated, audio::WaveTableBitDepth::Float, Span<const float>(RampSamples), 0.0f));
    node.SetFloat(PlayerPitch, 0.0f);
    node.SetWaveTableBank(PlayerBank, rated.Get());
    node.TriggerIn(PlayerPlay).Add(0);
    node.Run();
    CHECK(Near(node.AudioOut(PlayerOut)[1], 0.125f));

    // Loop는 끝나지 않고 감는다.
    node.SetWaveTableBank(PlayerBank, bank.Get());
    node.SetBool(PlayerLoop, true);
    node.TriggerIn(PlayerPlay).Add(0);
    node.Run();
    CHECK(Near(node.AudioOut(PlayerOut)[5], 0.25f));
    CHECK(!node.TriggerOut(PlayerFinished).IsTriggered());
}

// Player Stop: 재생 중 Stop frame부터 무음·그 frame에 On Finished(frame 0도 지운다 — UE는 아니다),
// 같은 블록 Stop 뒤 Play는 재생(지우지 않음), 서 있으면 On Finished 없음. one-shot이 Stop 전에
// 끝나면 그 frame이다. Index는 절댓값을 entry 수로 감고, bank가 없으면 무음이다.
TEST(SoundGraph_WaveTablePlayerStop) {
    SystemAllocator allocator;
    auto bank = MakeBank(allocator, audio::WaveTableSampleMode::FixedResolution, true);
    REQUIRE(bank);
    REQUIRE(AddEntry(*bank, audio::WaveTableBitDepth::Float, Span<const float>(RampSamples), 0.0f));
    REQUIRE(AddFilled(allocator, *bank, LongEntrySamples, 0.5f));
    NodeHarness node("Sound.WaveTablePlayer", SoundNodeSettings{});
    node.SetWaveTableBank(PlayerBank, bank.Get());
    node.SetBool(PlayerLoop, true);
    node.TriggerIn(PlayerStop).Add(9);
    node.Run();
    CHECK(!node.TriggerOut(PlayerFinished).IsTriggered());

    node.TriggerIn(PlayerPlay).Add(0);
    node.Run();
    node.TriggerIn(PlayerStop).Add(0);
    node.Run();
    CHECK(Silent(node.AudioOut(PlayerOut), 0, SoundGraphBlockFrames));
    CHECK(SameFrames(node.TriggerOut(PlayerFinished), {0}));

    node.TriggerIn(PlayerPlay).Add(0);
    node.Run();
    node.TriggerIn(PlayerStop).Add(3);
    node.TriggerIn(PlayerPlay).Add(9);
    node.Run();
    CHECK(Near(node.AudioOut(PlayerOut)[5], 0.25f));
    CHECK(!node.TriggerOut(PlayerFinished).IsTriggered());
    node.TriggerIn(PlayerStop).Add(100);
    node.Run();
    CHECK(Near(node.AudioOut(PlayerOut)[97], 0.25f));
    CHECK(Silent(node.AudioOut(PlayerOut), 100, SoundGraphBlockFrames));
    CHECK(SameFrames(node.TriggerOut(PlayerFinished), {100}));

    // Index −3 → |−3| mod 2 = 1(긴 entry): one-shot이 둘째 블록 frame 44에 끝나고 Stop(100)보다
    // 앞이다.
    node.SetBool(PlayerLoop, false);
    node.SetInt(PlayerIndex, -3);
    node.TriggerIn(PlayerPlay).Add(0);
    node.Run();
    CHECK(Near(node.AudioOut(PlayerOut)[200], 0.5f));
    node.TriggerIn(PlayerStop).Add(100);
    node.Run();
    CHECK(Near(node.AudioOut(PlayerOut)[LongEntryEnd - 1], 0.5f));
    CHECK(Silent(node.AudioOut(PlayerOut), LongEntryEnd, SoundGraphBlockFrames));
    CHECK(SameFrames(node.TriggerOut(PlayerFinished), {LongEntryEnd}));

    // bank가 없으면 무음이고 Stop은 그 frame에 On Finished다.
    node.TriggerIn(PlayerPlay).Add(0);
    node.SetWaveTableBank(PlayerBank, nullptr);
    node.Run();
    CHECK(Silent(node.AudioOut(PlayerOut), 0, SoundGraphBlockFrames));
    node.TriggerIn(PlayerStop).Add(50);
    node.Run();
    CHECK(SameFrames(node.TriggerOut(PlayerFinished), {50}));
}

// Oscillator 입력 경계: ±inf Freq는 ±20000 Hz와 같고, 음수 Freq는 거꾸로 읽고(색인 −0.5 → 3.5),
// NaN Freq 블록은 무음·위상 유지(UE는 +20000 Hz — 고침)다. Reset(다시 init)은 멈춤·위상 0이다.
TEST(SoundGraph_WaveTableOscillatorInputs) {
    SystemAllocator allocator;
    audio::WaveTableData table(allocator);
    REQUIRE(table.Assign(audio::WaveTableBitDepth::Float, Span<const float>(RampSamples), 0.0f));
    const float largest = NumericLimits<float>::Max();
    const float infinity = largest * 2.0f;
    for (const float sign : {1.0f, -1.0f}) {
        NodeHarness clamped("Sound.WaveTableOscillator", SoundNodeSettings{});
        NodeHarness limit("Sound.WaveTableOscillator", SoundNodeSettings{});
        clamped.SetWaveTable(OscillatorTable, SoundWaveTableView::From(table.View()));
        limit.SetWaveTable(OscillatorTable, SoundWaveTableView::From(table.View()));
        clamped.SetFloat(OscillatorFrequency, sign * infinity);
        limit.SetFloat(OscillatorFrequency, sign * 20000.0f);
        clamped.TriggerIn(OscillatorPlay).Add(0);
        limit.TriggerIn(OscillatorPlay).Add(0);
        clamped.Run();
        limit.Run();
        bool same = true;
        for (uint32 frame = 0; frame < SoundGraphBlockFrames; ++frame) {
            same = same && clamped.AudioOut(0)[frame] == limit.AudioOut(0)[frame];
        }

        CHECK(same);
    }

    NodeHarness node("Sound.WaveTableOscillator", SoundNodeSettings{});
    node.SetWaveTable(OscillatorTable, SoundWaveTableView::From(table.View()));
    node.SetFloat(OscillatorFrequency, -HalfCyclePerBlock);
    node.TriggerIn(OscillatorPlay).Add(0);
    node.Run();
    CHECK(Near(node.AudioOut(0)[64], 0.375f));

    // 반 주기 한 블록 → NaN 블록(무음) → 다음 블록은 색인 2부터다.
    node.Reinit();
    node.SetFloat(OscillatorFrequency, HalfCyclePerBlock);
    node.TriggerIn(OscillatorPlay).Add(0);
    node.Run();
    const float nan = infinity - infinity;
    node.SetFloat(OscillatorFrequency, nan);
    node.Run();
    CHECK(Silent(node.AudioOut(0), 0, SoundGraphBlockFrames));
    node.SetFloat(OscillatorFrequency, HalfCyclePerBlock);
    node.Run();
    CHECK(Near(node.AudioOut(0)[0], 0.5f));

    // Reset은 멈춤·위상 0이다.
    node.Reinit();
    node.Run();
    CHECK(Silent(node.AudioOut(0), 0, SoundGraphBlockFrames));
    node.TriggerIn(OscillatorPlay).Add(0);
    node.Run();
    CHECK(Near(node.AudioOut(0)[0], 0.0f));
    CHECK(Near(node.AudioOut(0)[64], 0.125f));
}

// Player 입력 경계: Sync frame에서 처음부터 읽고(끝난 one-shot은 Sync로 다시 시작하지 않는다),
// Phase Modulator, Play·Stop 같은 frame(Stop — 서 있으면 On Finished 없음), 멈추는 블록에서 끝
// frame ≥ s면 s, Pitch NaN = 0·±inf·±100 = ±72, Index INT32_MIN, 빈 entry one-shot은 frame 0 끝.
TEST(SoundGraph_WaveTablePlayerInputs) {
    SystemAllocator allocator;
    auto bank = MakeBank(allocator, audio::WaveTableSampleMode::FixedResolution, true);
    REQUIRE(bank);
    REQUIRE(AddEntry(*bank, audio::WaveTableBitDepth::Float, Span<const float>(RampSamples), 0.0f));
    REQUIRE(AddFilled(allocator, *bank, LongEntrySamples, 0.5f));
    NodeHarness node("Sound.WaveTablePlayer", SoundNodeSettings{});
    node.SetWaveTableBank(PlayerBank, bank.Get());

    // Loop 중 Sync frame 2는 처음부터다.
    node.SetBool(PlayerLoop, true);
    node.TriggerIn(PlayerPlay).Add(0);
    node.TriggerIn(PlayerSync).Add(2);
    node.Run();
    CHECK(Near(node.AudioOut(PlayerOut)[1], 0.25f));
    CHECK(Near(node.AudioOut(PlayerOut)[2], 0.0f));
    CHECK(Near(node.AudioOut(PlayerOut)[3], 0.25f));

    // one-shot은 frame 4에 끝나고 frame 100 Sync로 다시 시작하지 않는다.
    node.SetBool(PlayerLoop, false);
    node.TriggerIn(PlayerPlay).Add(0);
    node.TriggerIn(PlayerSync).Add(100);
    node.Run();
    CHECK(Silent(node.AudioOut(PlayerOut), 4, SoundGraphBlockFrames));
    CHECK(SameFrames(node.TriggerOut(PlayerFinished), {4}));

    // Phase Modulator 0.25는 색인 1을 민다.
    for (uint32 frame = 0; frame < SoundGraphBlockFrames; ++frame) {
        node.AudioIn(PlayerPhase)[frame] = 0.25f;
    }

    node.TriggerIn(PlayerPlay).Add(0);
    node.Run();
    CHECK(Near(node.AudioOut(PlayerOut)[0], 0.25f));
    for (uint32 frame = 0; frame < SoundGraphBlockFrames; ++frame) {
        node.AudioIn(PlayerPhase)[frame] = 0.0f;
    }

    // 같은 frame Play·Stop은 Stop이다(서 있었으니 On Finished 없음).
    node.TriggerIn(PlayerPlay).Add(7);
    node.TriggerIn(PlayerStop).Add(7);
    node.Run();
    CHECK(Silent(node.AudioOut(PlayerOut), 0, SoundGraphBlockFrames));
    CHECK(!node.TriggerOut(PlayerFinished).IsTriggered());

    // 긴 entry(둘째 블록 frame 44 끝)를 둘째 블록 frame 20에 멈추면 On Finished는 20이다.
    node.SetInt(PlayerIndex, 1);
    node.TriggerIn(PlayerPlay).Add(0);
    node.Run();
    node.TriggerIn(PlayerStop).Add(20);
    node.Run();
    CHECK(Silent(node.AudioOut(PlayerOut), 20, SoundGraphBlockFrames));
    CHECK(SameFrames(node.TriggerOut(PlayerFinished), {20}));

    // Index INT32_MIN → |−2^31| mod 2 = 0(경사)이다.
    node.SetInt(PlayerIndex, NumericLimits<int32>::Min());
    node.TriggerIn(PlayerPlay).Add(0);
    node.Run();
    CHECK(Near(node.AudioOut(PlayerOut)[1], 0.25f));
    node.SetInt(PlayerIndex, 0);

    // Pitch NaN은 0, ±inf·±100은 ±72와 같다.
    const float largest = NumericLimits<float>::Max();
    const float infinity = largest * 2.0f;
    node.SetFloat(PlayerPitch, infinity - infinity);
    node.TriggerIn(PlayerPlay).Add(0);
    node.Run();
    CHECK(Near(node.AudioOut(PlayerOut)[1], 0.25f));
    CHECK(SameFrames(node.TriggerOut(PlayerFinished), {4}));
    for (const float sign : {1.0f, -1.0f}) {
        node.SetFloat(PlayerPitch, sign * MaxPitchShift);
        node.TriggerIn(PlayerPlay).Add(0);
        node.Run();
        const float expected = node.AudioOut(PlayerOut)[1];
        const uint32 frames = node.TriggerOut(PlayerFinished).IsTriggered() ? 1u : 0u;
        for (const float beyond : {infinity, 100.0f}) {
            node.SetFloat(PlayerPitch, sign * beyond);
            node.TriggerIn(PlayerPlay).Add(0);
            node.Run();
            CHECK(node.AudioOut(PlayerOut)[1] == expected);
            CHECK((node.TriggerOut(PlayerFinished).IsTriggered() ? 1u : 0u) == frames);
        }
    }

    // 빈 entry: one-shot은 무음·frame 0 끝, Loop는 무음으로 계속이다.
    auto empty = MakeBank(allocator, audio::WaveTableSampleMode::FixedResolution, true);
    REQUIRE(empty);
    REQUIRE(AddEntry(*empty, audio::WaveTableBitDepth::Float, Span<const float>(), 0.0f));
    node.SetFloat(PlayerPitch, 0.0f);
    node.SetWaveTableBank(PlayerBank, empty.Get());
    node.TriggerIn(PlayerPlay).Add(30);
    node.Run();
    CHECK(Silent(node.AudioOut(PlayerOut), 0, SoundGraphBlockFrames));
    CHECK(SameFrames(node.TriggerOut(PlayerFinished), {0}));
    node.SetBool(PlayerLoop, true);
    node.TriggerIn(PlayerPlay).Add(0);
    node.Run();
    CHECK(!node.TriggerOut(PlayerFinished).IsTriggered());
    node.TriggerIn(PlayerStop).Add(9);
    node.Run();
    CHECK(SameFrames(node.TriggerOut(PlayerFinished), {9}));
}

} // namespace sound_graph_wave_table_node_tests_file

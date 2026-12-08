#include "SoundNodeHarness.h"

#include <Audio/WaveTableSampler.h>
#include <AudioAssets/SoundSourceRef.h>
#include <AudioAssets/WaveTableBankData.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <SoundGraph/SoundGraphServices.h>
#include <TestSupport/Test.h>

// AU10f10e1 WaveTable 노드 시험이다(Docs/Design/AudioSystem 3.57.47절 — UE 5.8 의미, 결함 고침):
// Evaluate(보간 셋·Input 자르기·Hold 끝 구간·phase 1·Interpolation 자르기·유한하지 않은 입력·빈
// 표), Bank Evaluate(섞기·감기·음수 Index·음수 Input frac 감기·단극 자르기·캐시·bank 바뀜·빈
// bank), Get(복사 없음·섞은 표·finalValue·감기·FixedSampleRate·entry 하나·캐시·빈 bank·스냅숏
// 버퍼·버퍼 초과 계수).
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
    const float infinity = NumericLimits<float>::Max() * 2.0f;
    CHECK(Near(evaluate(infinity - infinity), 0.0f));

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
    CHECK(Near(evaluate(NumericLimits<float>::Max() * 2.0f), 0.2f));

    // 음수 Input: 양극은 frac로 감기고(−0.75 → 0.25), 단극은 0으로 자른다.
    auto ramp = MakeBank(allocator, audio::WaveTableSampleMode::FixedResolution, true);
    REQUIRE(ramp);
    const float rising[] = {0.0f, 0.25f, 0.5f, 0.75f};
    REQUIRE(AddEntry(*ramp, audio::WaveTableBitDepth::Float, Span<const float>(rising), 1.0f));
    node.SetWaveTableBank(BankEvaluateBank, ramp.Get());
    node.SetFloat(BankEvaluateInput, -0.75f);
    CHECK(Near(evaluate(0.0f), 0.25f));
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
}

} // namespace sound_graph_wave_table_node_tests_file

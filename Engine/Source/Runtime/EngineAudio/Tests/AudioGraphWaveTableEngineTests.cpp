#include "AudioEngineTestSupport.h"

#include <Audio/WaveTable.h>
#include <AudioAssets/WaveTableBank.h>
#include <AudioAssets/WaveTableBankData.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <SoundGraph/SoundGraphGeneratorFactory.h>
#include <SoundGraph/SoundGraphProgram.h>
#include <TestSupport/Test.h>

// AU10f10f WaveTable 엔진 통합 시험이다(Docs/Design/AudioSystem 3.57.47절 f10f): 재생 스냅숏의
// bank 표 → Player·Get + Oscillator 출력, bank 칸이 있는 그래프의 ReplaceGraph(새 인스턴스가 교체
// 스냅숏 bank를 봄)·칸 수가 다른 교체(graphReplaceFailures·옛 그래프 유지), 파라미터 bank가 Get
// 버퍼보다 커서 섞지 못한 블록 계수 graphWaveTableUnblended·재생당 경고 한 번. mono 원본의 Direct
// 패닝은 양쪽 0.5다.
using namespace rocks;
namespace audio_graph_wave_table_engine_tests_file {

using namespace rocks::engine_audio_test;
using namespace rocks::soundgraph;

namespace {

constexpr float WaveTableLevelTolerance = 1.0e-4f;
constexpr float WaveTableDirectGain = 0.5f;
constexpr float FirstBankLevel = 0.25f;
constexpr float SecondBankLevel = 0.5f;
// 큰 bank의 entry 사이 값 차이다(entry 0.25·0.75 — floor 0.25와 섞은 값 0.5가 갈린다).
constexpr float OversizeEntryStep = 0.5f;
// 표 하나의 표본 수다(일정한 값이라 보간·감기와 상관없이 같은 값이 나온다).
constexpr uint32 BankEntrySamples = 64;
// Get 기본 버퍼(4096)보다 큰 FixedResolution entry다.
constexpr uint32 OversizeEntrySamples = 8192;
// 그래프 출력이 자리 잡을 때까지 도는 frame 수다.
constexpr uint32 WaveTableSettleFrames = 8;
// 교체 교차 페이드 길이(초)다.
constexpr float WaveTableReplaceFade = 0.1f;
// Player·Oscillator·Get 핀이다(WaveTableNodes.cpp 순서).
constexpr uint32 PlayerPlayPin = 0;
constexpr uint32 PlayerBankPin = 3;
constexpr uint32 PlayerLoopPin = 6;
constexpr uint32 OscillatorPlayPin = 0;
constexpr uint32 OscillatorTablePin = 2;
constexpr uint32 GetBankPin = 0;
constexpr uint32 GetIndexPin = 1;
// Get이 두 entry 사이를 읽는 색인이다(섞기가 필요한 fraction).
constexpr float BlendIndex = 0.5f;
// 섞지 못함 경고의 메시지 틀이다(AudioSoundGraph.cpp DrainGraphLogs).
constexpr const char* UnblendedWarningTemplate =
    "[{Playback}] Get WaveTable From Bank used the floor entry: the bank is "
    "larger than the node buffer (add the bank to the graph's bank table, "
    "later cases are counted in graphWaveTableUnblended)";

// AudioSoundGraph 카테고리의 섞지 못함 경고 수를 센다.
class UnblendedWarningCapture final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category == "AudioSoundGraph" &&
            event.messageTemplate == UnblendedWarningTemplate) {
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;
};

enum class WaveTableGraph : uint8 {
    // OnPlay → Player(bank 칸 0, Loop) → 출력.
    Player,
    // OnPlay → Oscillator(Get(bank 칸 0, 색인 0)) → 출력.
    GetOscillator,
    // OnPlay → Oscillator(Get(그래프 입력 "Bank", 색인 0.5)) → 출력(bank 칸 없음).
    ParameterGet
};

bool WaveTableNear(float actual, float expected) noexcept {
    return math::Abs(actual - expected) <= WaveTableLevelTolerance;
}

float WaveTablePeak(AudioEngine& fixture) noexcept {
    Array<float> chunk(fixture.allocator);
    if (!chunk.TryResize(static_cast<usize>(PumpFrames) * 2)) {
        return -1.0f;
    }

    return CapturePeak(fixture, chunk).left;
}

SoundValue BankSlotValue(uint32 slot) noexcept {
    SoundValue value = SoundValue::Of(SoundPinType::WaveTableBank);
    value.intValue = static_cast<int32>(slot);
    return value;
}

// entry e의 표본이 모두 level + e·step인 entry를 entries개 담은 FixedResolution 양극 bank 데이터다.
WaveTableBankRef ConstantBankData(Allocator& allocator, float level, uint32 entries, uint32 samples,
                                  float step = 0.0f) noexcept {
    auto made = SharedPtr<WaveTableBankData>::TryMake(allocator, allocator);
    if (!made) {
        return {};
    }

    made.Value()->sampleMode = audio::WaveTableSampleMode::FixedResolution;
    made.Value()->bipolar = true;
    Array<float> values(allocator);
    if (!values.TryResize(samples)) {
        return {};
    }

    for (uint32 entry = 0; entry < entries; ++entry) {
        const float entryLevel = level + static_cast<float>(entry) * step;
        for (float& value : values) {
            value = entryLevel;
        }

        audio::WaveTableData table(allocator);
        if (!table.Assign(audio::WaveTableBitDepth::Float, values.View(), entryLevel) ||
            !made.Value()->tables.TryPushBack(Move(table))) {
            return {};
        }
    }

    return WaveTableBankRef(Move(made.Value()));
}

// bank 데이터 하나를 담은 재생 스냅숏 표다.
SharedPtr<const SoundGeneratorWaveTableBanks> SnapshotOf(Allocator& allocator,
                                                         WaveTableBankRef bank) noexcept {
    auto made = SharedPtr<SoundGeneratorWaveTableBanks>::TryMake(allocator);
    if (!made || !bank) {
        return {};
    }

    made.Value()->banks[made.Value()->count++] = Move(bank);
    return SharedPtr<const SoundGeneratorWaveTableBanks>(Move(made.Value()));
}

// kind 그래프(bank 칸 slots개)와 재생 스냅숏 banks의 재생 원본이다.
SoundSourceRef WaveTableGraphSound(Allocator& allocator, WaveTableGraph kind, uint32 slots,
                                   SharedPtr<const SoundGeneratorWaveTableBanks> banks) noexcept {
    SoundGraphBuilder builder(allocator);
    bool ok = true;
    for (uint32 slot = 0; slot < slots; ++slot) {
        ok = ok && builder.AddWaveTableBankSlot().IsOk();
    }

    uint32 source = 0;
    if (kind == WaveTableGraph::Player) {
        auto player = builder.AddNode("Sound.WaveTablePlayer", {});
        ok = ok && player &&
             builder.ConnectInput(SoundGraphOnPlayInput, player.Value(), PlayerPlayPin).IsOk() &&
             builder.SetDefault(player.Value(), PlayerBankPin, BankSlotValue(0)).IsOk() &&
             builder.SetDefault(player.Value(), PlayerLoopPin, SoundValue::Bool(true)).IsOk();
        source = player ? player.Value() : 0;
    } else {
        auto get = builder.AddNode("Sound.WaveTableGet", {});
        auto oscillator = builder.AddNode("Sound.WaveTableOscillator", {});
        ok = ok && get && oscillator &&
             builder.ConnectInput(SoundGraphOnPlayInput, oscillator.Value(), OscillatorPlayPin)
                 .IsOk() &&
             builder.Connect(get.Value(), 0, oscillator.Value(), OscillatorTablePin).IsOk();
        if (ok && kind == WaveTableGraph::GetOscillator) {
            ok = builder.SetDefault(get.Value(), GetBankPin, BankSlotValue(0)).IsOk();
        } else if (ok) {
            auto bank = builder.AddInput("Bank", SoundPinType::WaveTableBank,
                                         SoundValue::Of(SoundPinType::WaveTableBank));
            ok = bank && builder.ConnectInput(bank.Value(), get.Value(), GetBankPin).IsOk() &&
                 builder.SetDefault(get.Value(), GetIndexPin, SoundValue::Float(BlendIndex)).IsOk();
        }

        source = oscillator ? oscillator.Value() : 0;
    }

    ok = ok && builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
         builder.ConnectOutput(0, source, 0).IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        return SoundSourceRef{};
    }

    auto factory = SharedPtr<SoundGraphGeneratorFactory>::TryMake(allocator, allocator,
                                                                  Move(built.Value()), TestRate);
    if (!factory) {
        return SoundSourceRef{};
    }

    SoundPlayable playable;
    playable.generator = SharedPtr<SoundGeneratorFactory>(Move(factory.Value()));
    playable.generatorWaveTableBanks = Move(banks);
    auto sound = SoundSourceRef::TryCreate(allocator, playable);
    return sound ? sound.Value() : SoundSourceRef{};
}

} // namespace

// 재생 스냅숏 bank: Player(Loop)와 Get → Oscillator가 스냅숏 bank 칸 0의 표(일정한 값)를 낸다.
TEST(EngineAudio_GraphWaveTableSnapshot) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    for (const WaveTableGraph kind : {WaveTableGraph::Player, WaveTableGraph::GetOscillator}) {
        const SoundSourceRef sound = WaveTableGraphSound(
            fixture.allocator, kind, 1,
            SnapshotOf(fixture.allocator,
                       ConstantBankData(fixture.allocator, FirstBankLevel, 1, BankEntrySamples)));
        REQUIRE(sound.IsValid());
        const PlaybackHandle handle = fixture.audio->Play2D(sound).Value();
        REQUIRE(fixture.Frames(WaveTableSettleFrames));
        CHECK(WaveTableNear(WaveTablePeak(fixture), FirstBankLevel * WaveTableDirectGain));
        REQUIRE(fixture.audio->Stop(handle, 0));
        REQUIRE(fixture.RunUntilIdle());
    }

    CHECK(fixture.audio->ControlStats().graphWaveTableUnblended == 0);
}

// ReplaceGraph: 새 인스턴스는 교체 원본 스냅숏의 bank를 본다(0.25 → 0.5). 칸 수가 다른 교체(칸 2·
// 스냅숏 bank 1)는 인스턴스를 만들지 못해 graphReplaceFailures를 세고 옛 그래프를 유지한다.
TEST(EngineAudio_GraphWaveTableReplace) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const SoundSourceRef first = WaveTableGraphSound(
        fixture.allocator, WaveTableGraph::Player, 1,
        SnapshotOf(fixture.allocator,
                   ConstantBankData(fixture.allocator, FirstBankLevel, 1, BankEntrySamples)));
    const SoundSourceRef second = WaveTableGraphSound(
        fixture.allocator, WaveTableGraph::Player, 1,
        SnapshotOf(fixture.allocator,
                   ConstantBankData(fixture.allocator, SecondBankLevel, 1, BankEntrySamples)));
    const SoundSourceRef mismatched = WaveTableGraphSound(
        fixture.allocator, WaveTableGraph::Player, 2,
        SnapshotOf(fixture.allocator,
                   ConstantBankData(fixture.allocator, FirstBankLevel, 1, BankEntrySamples)));
    REQUIRE(first.IsValid() && second.IsValid() && mismatched.IsValid());
    const PlaybackHandle handle = fixture.audio->Play2D(first).Value();
    REQUIRE(fixture.Frames(WaveTableSettleFrames));
    CHECK(WaveTableNear(WaveTablePeak(fixture), FirstBankLevel * WaveTableDirectGain));

    REQUIRE(fixture.audio->ReplaceGraph(handle, second, WaveTableReplaceFade));
    REQUIRE(fixture.Frames(WaveTableSettleFrames * 4));
    CHECK(fixture.audio->ControlStats().graphReplacements == 1);
    CHECK(WaveTableNear(WaveTablePeak(fixture), SecondBankLevel * WaveTableDirectGain));

    REQUIRE(fixture.audio->ReplaceGraph(handle, mismatched, WaveTableReplaceFade));
    REQUIRE(fixture.Frames(WaveTableSettleFrames * 4));
    CHECK(fixture.audio->ControlStats().graphReplaceFailures == 1);
    CHECK(fixture.audio->ControlStats().graphInstances == 1);
    CHECK(WaveTableNear(WaveTablePeak(fixture), SecondBankLevel * WaveTableDirectGain));
    REQUIRE(fixture.audio->Stop(handle, 0));
    REQUIRE(fixture.RunUntilIdle());
    CHECK(fixture.audio->ControlStats().graphInstances == 0);
}

// 파라미터 bank(스냅숏 밖)의 entry가 Get 버퍼(4096)보다 크면 섞지 못하고 floor entry를 쓰며
// graphWaveTableUnblended를 센다. 출력은 floor entry 값(0.25 — 섞으면 0.5)이다. Get은 같은
// bank·색인을 캐시하므로 재생 중 다른 큰 bank로 바꿔 한 재생에서 두 번 세게 한다. 경고는 재생당 한
// 번이고 새 재생에서 다시 한 번이다.
TEST(EngineAudio_GraphWaveTableUnblended) {
    // sink는 LogSystem보다 먼저 선언한다(뒤에 파괴된다).
    UnblendedWarningCapture capture;
    SystemAllocator logAllocator;
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, config);
    REQUIRE(logs.Start());
    REQUIRE(logs.AddSink(capture));
    LogInstallScope installed(logs);

    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const SoundSourceRef sound =
        WaveTableGraphSound(fixture.allocator, WaveTableGraph::ParameterGet, 0, {});
    REQUIRE(sound.IsValid());
    WaveTableBank large(fixture.allocator);
    large.SetData(ConstantBankData(fixture.allocator, FirstBankLevel, 2, OversizeEntrySamples,
                                   OversizeEntryStep));
    WaveTableBank other(fixture.allocator);
    other.SetData(ConstantBankData(fixture.allocator, FirstBankLevel, 2, OversizeEntrySamples,
                                   OversizeEntryStep));
    for (uint32 playback = 1; playback <= 2; ++playback) {
        const PlaybackHandle handle = fixture.audio->Play2D(sound).Value();
        REQUIRE(fixture.audio->SetWaveTableBankParameter(handle, "Bank", &large));
        REQUIRE(fixture.Frames(WaveTableSettleFrames));
        CHECK(WaveTableNear(WaveTablePeak(fixture), FirstBankLevel * WaveTableDirectGain));
        REQUIRE(fixture.audio->SetWaveTableBankParameter(handle, "Bank", &other));
        REQUIRE(fixture.Frames(WaveTableSettleFrames));
        CHECK(WaveTableNear(WaveTablePeak(fixture), FirstBankLevel * WaveTableDirectGain));
        CHECK(fixture.audio->ControlStats().graphWaveTableUnblended == 2 * playback);
        (void)logs.Pump();
        CHECK(capture.count == playback);
        REQUIRE(fixture.audio->Stop(handle, 0));
        REQUIRE(fixture.RunUntilIdle());
    }
}

} // namespace audio_graph_wave_table_engine_tests_file

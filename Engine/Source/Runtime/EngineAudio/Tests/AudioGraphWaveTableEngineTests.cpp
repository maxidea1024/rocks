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
#include <SoundGraph/SoundGraphProbes.h>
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
    // OnPlay → Player → Gain(그래프 입력 "Level") → 출력. "Level"이 첫 입력이고 "Spare"가 다음이다.
    LevelFirst,
    // LevelFirst와 같고 두 입력의 순서만 바뀐다.
    LevelSecond,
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

// 값 출력 name을 더한다. 값은 input이 있으면 그 입력이고 없으면 0이다.
bool AddFloatOutput(SoundGraphBuilder& builder, StringView name, Result<uint32>* input) noexcept {
    auto add = builder.AddNode("Sound.Add.Float", {});
    auto output = builder.AddValueOutput(name, SoundPinType::Float);
    return add && output &&
           (input == nullptr || builder.ConnectInput(input->Value(), add.Value(), 0).IsOk()) &&
           builder.ConnectValueOutput(output.Value(), add.Value(), 0).IsOk();
}

// kind 그래프(bank 칸 slots개)와 재생 스냅숏 banks의 재생 소스다. watched면 Level 그래프에 값 출력
// "Shown"(Level의 값)을 둔다. LevelSecond는 그 앞에 "Extra"가 있어 번호가 다르다.
SoundSourceRef WaveTableGraphSound(Allocator& allocator, WaveTableGraph kind, uint32 slots,
                                   SharedPtr<const SoundGeneratorWaveTableBanks> banks,
                                   bool watched = false) noexcept {
    SoundGraphBuilder builder(allocator);
    bool ok = true;
    for (uint32 slot = 0; slot < slots; ++slot) {
        ok = ok && builder.AddWaveTableBankSlot().IsOk();
    }

    uint32 source = 0;
    if (kind == WaveTableGraph::Player || kind == WaveTableGraph::LevelFirst ||
        kind == WaveTableGraph::LevelSecond) {
        auto player = builder.AddNode("Sound.WaveTablePlayer", {});
        ok = ok && player &&
             builder.ConnectInput(SoundGraphOnPlayInput, player.Value(), PlayerPlayPin).IsOk() &&
             builder.SetDefault(player.Value(), PlayerBankPin, BankSlotValue(0)).IsOk() &&
             builder.SetDefault(player.Value(), PlayerLoopPin, SoundValue::Bool(true)).IsOk();
        source = player ? player.Value() : 0;
        if (ok && kind != WaveTableGraph::Player) {
            const bool first = kind == WaveTableGraph::LevelFirst;
            auto gain = builder.AddNode("Sound.Gain", {});
            auto one = builder.AddInput(first ? "Level" : "Spare", SoundPinType::Float,
                                        SoundValue::Float(1.0f));
            auto two = builder.AddInput(first ? "Spare" : "Level", SoundPinType::Float,
                                        SoundValue::Float(1.0f));
            ok = gain && one && two && builder.Connect(source, 0, gain.Value(), 0).IsOk() &&
                 builder.ConnectInput(first ? one.Value() : two.Value(), gain.Value(), 1).IsOk();
            source = gain ? gain.Value() : 0;
            if (ok && watched) {
                ok = (first || AddFloatOutput(builder, "Extra", nullptr)) &&
                     AddFloatOutput(builder, "Shown", first ? &one : &two);
            }
        }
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
    // 실패도 교체의 끝이다(3.60b.3절).
    CHECK(!fixture.audio->IsReplacingGraph(handle));
    CHECK(WaveTableNear(WaveTablePeak(fixture), SecondBankLevel * WaveTableDirectGain));
    REQUIRE(fixture.audio->Stop(handle, 0));
    REQUIRE(fixture.RunUntilIdle());
    CHECK(fixture.audio->ControlStats().graphInstances == 0);
}

// 교체가 실패하면 앞 그래프의 입력에 그대로 닿는다: 결과를 알기 전에 보낸 파라미터는 거절한
// 그래프의 번호지만 이름으로 다시 찾고, 그 값은 다음 교체에도 이어진다(3.60b.3절).
TEST(EngineAudio_SoundGraphReplaceFailedParameters) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const auto make = [&](WaveTableGraph kind, uint32 slots) noexcept {
        return WaveTableGraphSound(
            fixture.allocator, kind, slots,
            SnapshotOf(fixture.allocator,
                       ConstantBankData(fixture.allocator, SecondBankLevel, 1, BankEntrySamples)));
    };
    const SoundSourceRef first = make(WaveTableGraph::LevelFirst, 1);
    // bank 칸 수가 스냅숏과 달라 인스턴스를 만들지 못한다.
    const SoundSourceRef rejected = make(WaveTableGraph::LevelSecond, 2);
    const SoundSourceRef second = make(WaveTableGraph::LevelSecond, 1);
    REQUIRE(first.IsValid() && rejected.IsValid() && second.IsValid());
    AudioEngineSubsystem& audio = *fixture.audio;
    const PlaybackHandle handle = audio.Play2D(first).Value();
    REQUIRE(fixture.Frames(WaveTableSettleFrames));
    constexpr float Full = SecondBankLevel * WaveTableDirectGain;
    CHECK(WaveTableNear(WaveTablePeak(fixture), Full));
    CHECK(!audio.HasGraphReplaceFailed(handle));

    REQUIRE(audio.ReplaceGraph(handle, rejected, WaveTableReplaceFade));
    REQUIRE(audio.IsReplacingGraph(handle) && !audio.HasGraphReplaceFailed(handle));
    REQUIRE(audio.SetFloatParameter(handle, "Spare", 0.0f));
    REQUIRE(audio.SetFloatParameter(handle, "Level", 0.5f));
    REQUIRE(fixture.Frames(WaveTableSettleFrames * 4));
    CHECK(!audio.IsReplacingGraph(handle) && audio.HasGraphReplaceFailed(handle));
    CHECK(audio.ControlStats().graphReplaceFailures == 1);
    CHECK(audio.ControlStats().graphParameterUnknown == 0);
    CHECK(WaveTableNear(WaveTablePeak(fixture), Full * 0.5f));
    // 결과를 안 뒤에는 도는 그래프의 번호로 보낸다.
    REQUIRE(audio.SetFloatParameter(handle, "Level", 0.25f));
    REQUIRE(fixture.Frames(WaveTableSettleFrames));
    CHECK(WaveTableNear(WaveTablePeak(fixture), Full * 0.25f));

    REQUIRE(audio.ReplaceGraph(handle, second, WaveTableReplaceFade));
    CHECK(!audio.HasGraphReplaceFailed(handle));
    REQUIRE(fixture.Frames(WaveTableSettleFrames * 4));
    CHECK(audio.ControlStats().graphReplacements == 1);
    CHECK(!audio.HasGraphReplaceFailed(handle));
    CHECK(WaveTableNear(WaveTablePeak(fixture), Full * 0.25f));
    REQUIRE(audio.Stop(handle, 0));
    REQUIRE(fixture.RunUntilIdle());
    CHECK(!audio.HasGraphReplaceFailed(handle));
}

// 실패를 알기 전에 새 프로그램의 번호로 건 출력 감시는 도는 그래프의 같은 이름을 본다. 도는
// 그래프에 없는 이름이면 끝난다(3.60b.3절).
TEST(EngineAudio_SoundGraphReplaceFailedWatches) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const auto make = [&](WaveTableGraph kind, uint32 slots) noexcept {
        return WaveTableGraphSound(
            fixture.allocator, kind, slots,
            SnapshotOf(fixture.allocator,
                       ConstantBankData(fixture.allocator, SecondBankLevel, 1, BankEntrySamples)),
            true);
    };
    const SoundSourceRef first = make(WaveTableGraph::LevelFirst, 1);
    const SoundSourceRef rejected = make(WaveTableGraph::LevelSecond, 2);
    REQUIRE(first.IsValid() && rejected.IsValid());
    AudioEngineSubsystem& audio = *fixture.audio;
    const PlaybackHandle handle = audio.Play2D(first).Value();
    REQUIRE(audio.SetFloatParameter(handle, "Level", 0.5f));
    REQUIRE(fixture.Frames(WaveTableSettleFrames));

    REQUIRE(audio.ReplaceGraph(handle, rejected, WaveTableReplaceFade));
    auto shown = audio.WatchGraphOutput(handle, "Shown");
    auto extra = audio.WatchGraphOutput(handle, "Extra");
    REQUIRE(shown && extra);
    REQUIRE(fixture.Frames(WaveTableSettleFrames * 4));
    REQUIRE(audio.HasGraphReplaceFailed(handle));
    const auto read = [&](GraphOutputWatch watch) noexcept {
        auto reading = audio.GraphOutputWatchValue(watch);
        return reading ? reading.Value() : GraphOutputReading{};
    };
    CHECK(read(shown.Value()).active && read(shown.Value()).hasValue);
    CHECK(read(shown.Value()).value.floatValue == 0.5f);
    CHECK(!read(extra.Value()).active && !read(extra.Value()).hasValue);
    // 결과를 안 뒤에는 도는 그래프의 이름만 있다.
    CHECK(audio.WatchGraphOutput(handle, "Extra").Error() == ErrorCode::NotFound);
    REQUIRE(audio.SetFloatParameter(handle, "Level", 0.25f));
    REQUIRE(fixture.Frames(WaveTableSettleFrames));
    CHECK(read(shown.Value()).value.floatValue == 0.25f);
    REQUIRE(audio.Stop(handle, 0));
    REQUIRE(fixture.RunUntilIdle());
}

// 중간 출력 감시: 걸고 읽기, 다른 프로그램 거부, 교체가 앞 묶음을 놓음, 실패한 교체 뒤, 끄기, 끝난
// 재생(3.60b.4절).
TEST(EngineAudio_SoundGraphProbes) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const auto make = [&](WaveTableGraph kind, uint32 slots) noexcept {
        return WaveTableGraphSound(
            fixture.allocator, kind, slots,
            SnapshotOf(fixture.allocator,
                       ConstantBankData(fixture.allocator, SecondBankLevel, 1, BankEntrySamples)));
    };
    const SoundSourceRef sounds[] = {make(WaveTableGraph::LevelFirst, 1),
                                     make(WaveTableGraph::LevelSecond, 1),
                                     make(WaveTableGraph::LevelSecond, 2)};
    REQUIRE(sounds[0].IsValid() && sounds[1].IsValid() && sounds[2].IsValid());
    const auto watch = [&](const SoundSourceRef& sound) noexcept {
        const SharedPtr<const SoundGraphProgram> program =
            sound.Get()->generator.Get()->AsSoundGraph()->Program();
        const SoundGraphProbe probes[] = {
            {SoundGraphProbeKind::GraphInput, 0, program->FindInput("Level")},
            {SoundGraphProbeKind::NodeOutput, 0, 0}};
        auto made = SoundGraphProbeSet::TryCreate(fixture.allocator, program, probes);
        return made ? made.Value() : SharedPtr<SoundGraphProbeSet>();
    };
    const SharedPtr<SoundGraphProbeSet> sets[] = {watch(sounds[0]), watch(sounds[1]),
                                                  watch(sounds[2])};
    REQUIRE(sets[0] && sets[1] && sets[2]);
    AudioEngineSubsystem& audio = *fixture.audio;
    const PlaybackHandle handle = audio.Play2D(sounds[0]).Value();
    // 첫 프레임 전에 걸어도 voice를 받을 때 이어진다.
    REQUIRE(audio.SetGraphProbes(handle, sets[0]));
    auto wrong = audio.SetGraphProbes(handle, sets[1]);
    CHECK(!wrong && wrong.Error() == ErrorCode::InvalidArgument);
    REQUIRE(fixture.Frames(WaveTableSettleFrames));
    CHECK(sets[0]->Read(0).number == 1.0);
    CHECK(WaveTableNear(static_cast<float>(sets[0]->Read(1).number), SecondBankLevel));
    REQUIRE(audio.SetFloatParameter(handle, "Level", 0.5f));
    REQUIRE(fixture.Frames(WaveTableSettleFrames));
    CHECK(sets[0]->Read(0).number == 0.5);

    REQUIRE(audio.ReplaceGraph(handle, sounds[1], WaveTableReplaceFade));
    REQUIRE(audio.SetGraphProbes(handle, sets[1]));
    REQUIRE(fixture.Frames(WaveTableSettleFrames * 4));
    CHECK(sets[1]->Read(0).number == 0.5 && sets[1]->Read(1).number > 0.0);
    (void)sets[0]->Read(1);
    REQUIRE(fixture.Frames(WaveTableSettleFrames));
    CHECK(sets[0]->Read(1).number == 0.0);

    // 실패한 교체의 묶음은 걸리지 않고, 걸려 있던 묶음이 남는다.
    REQUIRE(audio.ReplaceGraph(handle, sounds[2], WaveTableReplaceFade));
    REQUIRE(audio.SetGraphProbes(handle, sets[2]));
    REQUIRE(fixture.Frames(WaveTableSettleFrames * 4));
    CHECK(audio.HasGraphReplaceFailed(handle) && !sets[2]->Read(0).hasValue);
    (void)sets[1]->Read(1);
    REQUIRE(fixture.Frames(WaveTableSettleFrames));
    CHECK(sets[1]->Read(1).number > 0.0);
    REQUIRE(audio.SetGraphProbes(handle, sets[1]));
    (void)sets[1]->Read(1);
    REQUIRE(fixture.Frames(WaveTableSettleFrames));
    CHECK(sets[1]->Read(1).number > 0.0);

    REQUIRE(audio.SetGraphProbes(handle, SharedPtr<SoundGraphProbeSet>()));
    REQUIRE(fixture.Frames(WaveTableSettleFrames));
    (void)sets[1]->Read(1);
    REQUIRE(fixture.Frames(WaveTableSettleFrames));
    CHECK(sets[1]->Read(1).number == 0.0);
    REQUIRE(audio.Stop(handle, 0));
    REQUIRE(fixture.RunUntilIdle());
    CHECK(audio.SetGraphProbes(handle, sets[1]));
    CHECK(!audio.SetGraphProbes(PlaybackHandle{}, sets[1]));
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

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Analyzers/SoundAnalyzers.h"
#include "../Private/Inspector/AudioInspectorNames.h"
#include "../Private/Inspector/AudioInspectorOutput.h"
#include "../Private/Inspector/AudioInspectorValueTable.h"
#include "AudioInspectorTestSupport.h"

#include <Audio/AudioRenderTiming.h>
#include <Audio/ControlModulationMath.h>
#include <AudioAssets/AudioObjectKey.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <EngineAudio/AudioControlStats.h>
#include <EngineAudio/AudioInspection.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Lists/ListView.h>

// Audio Inspector의 값 테이블과 Buses, Modulation, Device, Output 탭 시험이다(Docs/Design/
// AudioSystem 3.61.5절).
namespace audio_inspector_tabs_tests_file {

using namespace rocks;
using namespace rocks::audio_inspector_test;
using editor::AudioInspectorBusColumn;
using editor::AudioInspectorDeviceRow;
using editor::AudioInspectorMixColumn;
using editor::AudioInspectorModulatorColumn;
using editor::AudioInspectorValueRow;
using editor::AudioInspectorValueTable;

namespace {

constexpr usize NameColumn = 0;
constexpr usize LevelColumn = 1;
// 값이 바닥까지 내려오기를 기다리는 프레임 수의 상한이다.
constexpr uint32 FallFrameLimit = 1200;
// 출력 듣기의 링(1초)이 넘치는 프레임 수다.
constexpr uint32 OverflowFrames = 2 * engine_audio_test::TestRate / engine_audio_test::PumpFrames;
// 한 주기의 절반이다(48 kHz에서 1 kHz).
constexpr uint32 SquareHalfPeriod = 24;
constexpr editor::AudioInspectorValueColumn TestColumns[] = {
    {.id = "Name", .text = Invariant("Name"), .toolTip = Invariant("Name")},
    {.id = "Level", .text = Invariant("Level"), .toolTip = Invariant("Level")},
};

Text IntegerText(usize, int64 value) noexcept {
    return Text::Integer(value);
}

template <class T>
constexpr usize At(T column) noexcept {
    return static_cast<usize>(column);
}

uint64 KeyOf(AudioInspectorDeviceRow row) noexcept {
    return static_cast<uint64>(row);
}

// 키의 줄에서 column의 글자다(화면에 없으면 빈 글자).
template <class T>
StringView Cell(const AudioInspectorValueTable& table, uint64 key, T column) noexcept {
    const editor::AudioInspectorTableRow* row = table.FindShownRow(key);
    return row != nullptr ? row->CellText(At(column)) : StringView();
}

// 이름이 text인 줄의 키다(없으면 0).
uint64 FindNamed(const AudioInspectorValueTable& table, StringView text) noexcept {
    for (usize index = 0; index < table.VisibleCount(); ++index) {
        if (table.VisibleRow(index).At(NameColumn).Searchable() == text) {
            return table.VisibleRow(index).Key();
        }
    }

    return 0;
}

// Loudness로 잴 수 있는 사각파다. 상수 소리는 K-weighting이 지운다.
SoundSourceRef SquareTone(Allocator& allocator) noexcept {
    auto pcm =
        SoundPcm::TryAllocate(allocator, 1, SquareHalfPeriod * 200, engine_audio_test::TestRate);
    if (!pcm) {
        return {};
    }

    Span<float> samples = pcm.Value()->MutableChannel(0);
    for (usize frame = 0; frame < samples.Size(); ++frame) {
        samples[frame] = frame / SquareHalfPeriod % 2 == 0 ? ToneLevel : -ToneLevel;
    }

    SoundPlayable playable;
    playable.pcm = SharedPtr<const SoundPcm>(Move(pcm.Value()));
    playable.asset = FixedId(HumId);
    playable.looping = true;
    auto made = SoundSourceRef::TryCreate(allocator, playable);
    return made ? made.Value() : SoundSourceRef{};
}

class TestNames final : public editor::AudioInspectorNames {
public:
    void AssetName(AssetId asset, String& out) noexcept override {
        (void)out.TryAssign(asset == FixedId(HumId) ? "Hum" : "Buzz");
    }

    void OwnerNames(ObjectHandle, String&, String&) noexcept override {
    }
};

struct TableScene : InspectorScene {
    TableScene(const char* projectTag, const char* engineTag) noexcept
        : InspectorScene(projectTag, engineTag) {
        auto made = SharedPtr<AudioInspectorValueTable>::TryMake(
            allocator, allocator,
            editor::AudioInspectorViewArgs{.session = session,
                                           .preferences = preferences,
                                           .shaper = SharedPtr<ui::TextShaper>(shaper)});
        if (!built || !made) {
            return;
        }

        table = made.Value();
        tableReady =
            table
                ->Initialize({.columns = TestColumns,
                              .format = Delegate<Text(usize, int64)>::CreateStatic(&IntegerText),
                              .emptyText = Invariant("Empty"),
                              .searchHint = Invariant("Search")})
                .IsOk() &&
            root->RemoveChild(*panel) && root->TryAddSlot(table, 0).IsOk() && Paint();
    }

    ~TableScene() noexcept {
        if (table) {
            (void)root->RemoveChild(*table);
        }
    }

    // 이름 셋과 이름표 하나를 채운다. 첫 줄의 값은 level이다.
    void Fill(int64 level) noexcept {
        table->Begin();
        Add(1, "beta", level);
        Add(2, "Alpha", 30);
        Add(3, "gamma", 20);
        AudioInspectorValueRow* row = table->Add(4);
        REQUIRE(row != nullptr);
        row->SetLabel(NameColumn, Invariant("Delta"));
        table->End();
        REQUIRE(Paint());
    }

    void Add(uint64 key, StringView name, int64 level) noexcept {
        AudioInspectorValueRow* row = table->Add(key, FixedId(HumId + key));
        REQUIRE(row != nullptr);
        row->SetText(NameColumn, name);
        row->SetValue(LevelColumn, level);
    }

    bool Order(uint64 first, uint64 second, uint64 third, uint64 fourth) const noexcept {
        return table->VisibleCount() == 4 && table->VisibleRow(0).Key() == first &&
               table->VisibleRow(1).Key() == second && table->VisibleRow(2).Key() == third &&
               table->VisibleRow(3).Key() == fourth;
    }

    SharedPtr<AudioInspectorValueTable> table;
    bool tableReady = false;
};

} // namespace

// 글자는 대소문자를 가리지 않고, 값은 크기로 정렬한다. 빈 칸은 가장 작다. 정렬을 풀라는 요청은
// 오름차순이다.
TEST(EditorAudio_AudioInspectorValueTableSorts) {
    TableScene scene("inspector-values", "inspector-values-engine");
    REQUIRE(scene.tableReady);
    AudioInspectorValueTable& table = *scene.table;
    CHECK(table.IsHintShown());
    scene.Fill(10);
    CHECK(!table.IsHintShown() && scene.Order(2, 1, 4, 3));
    CHECK(Cell(table, 1, LevelColumn) == "10" && Cell(table, 4, NameColumn) == "Delta");
    CHECK(Cell(table, 4, LevelColumn).IsEmpty());

    table.SortBy(LevelColumn, ui::ColumnSortMode::Descending);
    CHECK(scene.Order(2, 3, 1, 4));
    table.SortBy(LevelColumn, ui::ColumnSortMode::None);
    CHECK(scene.Order(4, 1, 3, 2));

    // 고른 줄은 값이 바뀌어 자리를 옮겨도 남는다. 사라진 줄은 빠진다.
    REQUIRE(table.List()->SetItemSelection(1, true));
    scene.Fill(40);
    CHECK(scene.Order(4, 3, 2, 1) && table.List()->IsSelected(1));
    CHECK(Cell(table, 1, LevelColumn) == "40");

    table.SetLive(false);
    CHECK(table.FindShownRow(1)->IsFaded());
    table.SetLive(true);
    CHECK(!table.FindShownRow(1)->IsFaded());
    table.Clear();
    REQUIRE(scene.Paint());
    CHECK(table.IsHintShown() && table.FindShownRow(1) == nullptr);
}

// 찾기는 글자와 이름표를 보고, 열을 고를 수 있다. 같은 값의 칸은 다시 쓰지 않는다.
TEST(EditorAudio_AudioInspectorValueTableSearches) {
    TableScene scene("inspector-search", "inspector-search-engine");
    REQUIRE(scene.tableReady);
    AudioInspectorValueTable& table = *scene.table;
    scene.Fill(10);
    table.ApplySearch("alp");
    REQUIRE(table.VisibleCount() == 1);
    CHECK(table.VisibleRow(0).Key() == 2);
    table.ApplySearch("Name=delta");
    REQUIRE(table.VisibleCount() == 1);
    CHECK(table.VisibleRow(0).Key() == 4);
    // 값은 글자가 아니다.
    table.ApplySearch("30");
    CHECK(table.VisibleCount() == 0 && table.RowCount() == 4 && table.IsHintShown());
    // 새로 채워도 찾기는 그대로다.
    scene.Fill(20);
    CHECK(table.VisibleCount() == 0);
    table.ApplySearch("");
    CHECK(table.VisibleCount() == 4 && !table.IsHintShown());

    CHECK(table
              .Initialize({.columns = TestColumns,
                           .format = Delegate<Text(usize, int64)>::CreateStatic(&IntegerText),
                           .emptyText = Invariant("Empty")})
              .Error() == ErrorCode::AlreadyExists);
}

// Buses 탭이 보이는 동안만 버스를 잰다. 엔진이 끝나면 마지막 값을 흐리게 남기고, 다른 엔진을 보면
// 비운다.
TEST(EditorAudio_AudioInspectorBusesFollowTheTab) {
    InspectorScene scene("inspector-buses", "inspector-buses-engine");
    REQUIRE(scene.built && scene.tryout.Start(scene.preview.extensions));
    REQUIRE(scene.PlayInTryout(HumId).IsValid());
    scene.Step();
    AudioInspectorValueTable& table = *scene.panel->Buses().Table();
    CHECK(!scene.tryout.Audio()->IsBusMetering() && table.RowCount() == 0);

    ui::DockManager& docks = *scene.panel->Docks();
    REQUIRE(docks.ActivateTab(editor::AudioInspectorBusesTab));
    scene.Step();
    CHECK(scene.tryout.Audio()->IsBusMetering());
    const uint64 master = FindNamed(table, "Master");
    REQUIRE(master != 0);
    CHECK(Cell(table, master, AudioInspectorBusColumn::Type) == "Mix Bus");
    const StringView peak = Cell(table, master, AudioInspectorBusColumn::Peak);
    CHECK(!peak.IsEmpty() && peak != "-inf dB");
    CHECK(Cell(table, master, AudioInspectorBusColumn::Readers).IsEmpty());

    REQUIRE(docks.ActivateTab(editor::AudioInspectorPlaybacksTab));
    scene.Step(1);
    CHECK(!scene.tryout.Audio()->IsBusMetering());
    REQUIRE(docks.ActivateTab(editor::AudioInspectorBusesTab));
    scene.Step();
    CHECK(scene.tryout.Audio()->IsBusMetering());
    scene.Step(1, false);
    CHECK(!scene.tryout.Audio()->IsBusMetering());
    scene.Step();

    REQUIRE(scene.tryout.Stop(scene.preview.extensions));
    scene.Step();
    REQUIRE(table.FindShownRow(master) != nullptr);
    CHECK(table.FindShownRow(master)->IsFaded());
    REQUIRE(scene.tryout.Start(scene.preview.extensions));
    REQUIRE(docks.ActivateTab(editor::AudioInspectorPlaybacksTab));
    scene.Step();
    CHECK(table.RowCount() == 0);
}

// 신호 버스와 이름 없는 버스의 칸이다.
TEST(EditorAudio_AudioInspectorBusRows) {
    InspectorScene scene("inspector-bus-rows", "inspector-bus-rows-engine");
    REQUIRE(scene.built);
    REQUIRE(scene.panel->Docks()->ActivateTab(editor::AudioInspectorBusesTab));
    TestNames names;
    const AudioBusMeterSample mixBuses[] = {
        {.key = 0, .peak = 1.0f, .rms = 0.5f, .effects = 2},
        {.key = ReverbReturnBusKey},
        {.key = 5, .peak = 0.5f, .rms = 0.25f, .asset = FixedId(HumId)},
        {.key = 6},
    };
    const AudioSignalBusMeterSample signalBuses[] = {
        {.key = 7, .asset = FixedId(BuzzId), .channels = 2, .readers = 3},
    };
    scene.panel->Buses().Show(mixBuses, signalBuses, names);
    REQUIRE(scene.Paint());
    const AudioInspectorValueTable& table = *scene.panel->Buses().Table();
    CHECK(table.VisibleCount() == 5);
    const uint64 master = FindNamed(table, "Master");
    CHECK(Cell(table, master, AudioInspectorBusColumn::Peak) == "0 dB");
    CHECK(Cell(table, master, AudioInspectorBusColumn::Rms) == "-6 dB");
    CHECK(Cell(table, master, AudioInspectorBusColumn::Effects) == "2");
    CHECK(FindNamed(table, "Reverb Return") == ReverbReturnBusKey);
    CHECK(FindNamed(table, "Hum") == 5 && FindNamed(table, "Runtime Bus") == 6);
    CHECK(Cell(table, 6, AudioInspectorBusColumn::Peak) == "-inf dB");
    CHECK(Cell(table, 7, AudioInspectorBusColumn::Name) == "Buzz");
    CHECK(Cell(table, 7, AudioInspectorBusColumn::Type) == "Signal Bus");
    CHECK(Cell(table, 7, AudioInspectorBusColumn::Channels) == "2");
    CHECK(Cell(table, 7, AudioInspectorBusColumn::Readers) == "3");
    CHECK(Cell(table, 7, AudioInspectorBusColumn::Effects).IsEmpty());
}

// Output은 최종 출력을 듣는다. 탭을 닫거나 패널이 가려지면 그만 듣는다.
TEST(EditorAudio_AudioInspectorOutputHears) {
    InspectorScene scene("inspector-output", "inspector-output-engine");
    REQUIRE(scene.built && scene.tryout.Start(scene.preview.extensions));
    const editor::SoundAnalyzers& analyzers = *scene.session.Output().Analyzers();
    scene.Step(1);
    CHECK(analyzers.Channels() != 0 && !scene.session.NeedsFrames());
    REQUIRE(scene.PlayInTryout(HumId).IsValid());
    scene.Step();
    REQUIRE(!analyzers.Meter().Levels().IsEmpty());
    CHECK(analyzers.Meter().Levels()[0].heldPeak > 0.0f && scene.session.NeedsFrames());
    CHECK(analyzers.Loudness().IsMeasuring());
    CHECK(scene.panel->Output().IsShown(editor::SoundAnalyzerKind::Meter) &&
          scene.panel->Output().IsShown(editor::SoundAnalyzerKind::Loudness) &&
          scene.panel->Output().IsShown(editor::SoundAnalyzerKind::Spectrum));
    CHECK(!scene.panel->Output().IsShown(editor::SoundAnalyzerKind::Oscilloscope) &&
          !scene.panel->Output().IsShown(editor::SoundAnalyzerKind::Vectorscope) &&
          !scene.panel->Output().IsShown(editor::SoundAnalyzerKind::Spectrogram));

    scene.Step(1, false);
    CHECK(analyzers.Channels() == 0 && !analyzers.Loudness().IsMeasuring());
    scene.Step();
    CHECK(analyzers.Channels() != 0);
    REQUIRE(scene.panel->Docks()->CloseTab(editor::AudioInspectorOutputTab));
    scene.Step(1);
    CHECK(analyzers.Channels() == 0);
    REQUIRE(scene.panel->Docks()->OpenTab(editor::AudioInspectorOutputTab) && scene.Paint());
    scene.Step();
    CHECK(analyzers.Channels() != 0);
    REQUIRE(scene.tryout.Stop(scene.preview.extensions));
    scene.Step(1);
    CHECK(analyzers.Channels() == 0);
}

// 조용해지면 셸이 쉬고 링이 넘친다. 버린 것이 무음이므로 잰 Loudness가 남는다.
TEST(EditorAudio_AudioInspectorOutputKeepsLoudnessWhileIdle) {
    InspectorScene scene("inspector-idle", "inspector-idle-engine");
    REQUIRE(scene.built && scene.tryout.Start(scene.preview.extensions));
    const editor::SoundAnalyzers& analyzers = *scene.session.Output().Analyzers();
    scene.Step(1);
    auto played = scene.tryout.Audio()->Play2D(SquareTone(scene.allocator));
    REQUIRE(played);
    for (uint32 frame = 0;
         frame < FallFrameLimit && !analyzers.Loudness().Values().integrated.HasValue(); ++frame) {
        scene.Step(1);
    }

    REQUIRE(analyzers.Loudness().Values().integrated.HasValue());
    REQUIRE(scene.tryout.Audio()->Stop(played.Value()));
    for (uint32 frame = 0; frame < FallFrameLimit && !analyzers.IsSilent(); ++frame) {
        scene.Step(1);
    }

    REQUIRE(analyzers.IsSilent());
    const Optional<float> integrated = analyzers.Loudness().Values().integrated;
    // 셸이 쉬는 동안에도 게임은 돈다.
    scene.Frames(OverflowFrames);
    scene.Step(1);
    CHECK(analyzers.Loudness().IsMeasuring());
    const Optional<float>& kept = analyzers.Loudness().Values().integrated;
    REQUIRE(kept.HasValue() && integrated.HasValue());
    CHECK(kept.Value() == integrated.Value());
}

// 장치가 멈추면 값이 내려오지 않는다. 프레임을 끝없이 청하지 않는다.
TEST(EditorAudio_AudioInspectorOutputStopsWaiting) {
    InspectorScene scene("inspector-stuck", "inspector-stuck-engine");
    REQUIRE(scene.built && scene.tryout.Start(scene.preview.extensions));
    editor::AudioInspectorOutput& output = scene.session.Output();
    REQUIRE(scene.PlayInTryout(HumId).IsValid());
    scene.Step();
    REQUIRE(output.NeedsFrames());
    for (uint32 frame = 0; frame < FallFrameLimit && output.NeedsFrames(); ++frame) {
        output.Update(scene.tryout.Audio());
    }

    CHECK(!output.NeedsFrames() && !output.Analyzers()->IsSilent());
    scene.Step(1);
    CHECK(output.NeedsFrames());
}

// 도는 모듈레이터와 게임이 정한 전역 버스 값을 보인다.
TEST(EditorAudio_AudioInspectorModulationFollowsEngine) {
    constexpr float BusValue = 0.25f;
    constexpr uint64 BusKey = 77;
    constexpr StringView BusName = "Night";
    InspectorScene scene("inspector-modulation", "inspector-modulation-engine");
    REQUIRE(scene.built && scene.tryout.Start(scene.preview.extensions));
    REQUIRE(scene.panel->Docks()->ActivateTab(editor::AudioInspectorModulationTab));
    auto bus = SharedPtr<ControlModulatorData>::TryMake(scene.allocator);
    REQUIRE(bus);
    bus.Value()->key = BusKey;
    bus.Value()->serial = NextControlModulationSerial();
    bus.Value()->nameBytes = static_cast<uint32>(BusName.ByteCount());
    for (usize index = 0; index < BusName.ByteCount(); ++index) {
        bus.Value()->name[index] = BusName.Data()[index];
    }

    REQUIRE(scene.tryout.Audio()->SetGlobalControlBusValue(bus.Value(), BusValue, 0.0f));
    scene.Step();
    const AudioInspectorValueTable& modulators = *scene.panel->Modulation().Modulators();
    const AudioInspectorValueTable& mixes = *scene.panel->Modulation().Mixes();
    CHECK(Cell(modulators, BusKey, AudioInspectorModulatorColumn::Name) == BusName);
    CHECK(Cell(modulators, BusKey, AudioInspectorModulatorColumn::Type) == "Control Bus");
    CHECK(Cell(modulators, BusKey, AudioInspectorModulatorColumn::Value) == "0.25");
    const uint64 global = FindNamed(mixes, "Global Value");
    REQUIRE(global != 0);
    CHECK(Cell(mixes, global, AudioInspectorMixColumn::Bus) == BusName);
    CHECK(Cell(mixes, global, AudioInspectorMixColumn::Value) == "0.25");
    CHECK(Cell(mixes, global, AudioInspectorMixColumn::State) == "Active");
    CHECK(Cell(mixes, global, AudioInspectorMixColumn::TimeLeft).IsEmpty());

    REQUIRE(scene.tryout.Stop(scene.preview.extensions));
    scene.Step(1);
    CHECK(modulators.FindShownRow(BusKey)->IsFaded() && mixes.FindShownRow(global)->IsFaded());
}

// 믹스는 버스마다 한 줄이고, 단위 값은 매개변수의 단위로 적는다.
TEST(EditorAudio_AudioInspectorModulationRows) {
    InspectorScene scene("inspector-mix-rows", "inspector-mix-rows-engine");
    REQUIRE(scene.built);
    REQUIRE(scene.panel->Docks()->ActivateTab(editor::AudioInspectorModulationTab));
    auto volume = SharedPtr<ControlModulatorData>::TryMake(scene.allocator);
    auto filter = SharedPtr<ControlModulatorData>::TryMake(scene.allocator);
    auto lfo = SharedPtr<ControlModulatorData>::TryMake(scene.allocator);
    auto mix = SharedPtr<ControlMixData>::TryMake(scene.allocator);
    REQUIRE(volume && filter && lfo && mix);
    volume.Value()->key = 1;
    volume.Value()->asset = FixedId(HumId);
    volume.Value()->parameter = audio::DefaultControlParameter(audio::ControlParameterKind::Volume);
    filter.Value()->key = 2;
    filter.Value()->asset = FixedId(BuzzId);
    filter.Value()->parameter =
        audio::DefaultControlParameter(audio::ControlParameterKind::LowPass);
    lfo.Value()->key = 3;
    lfo.Value()->kind = ControlModulatorKind::Lfo;
    mix.Value()->key = 9;
    mix.Value()->asset = FixedId(HumId);
    AudioModulatorSnapshot modulators[4];
    modulators[0] = {.key = 1, .modulator = volume.Value(), .value = 1.0f};
    modulators[1] = {.key = 2, .modulator = filter.Value(), .value = 1.0f};
    modulators[2] = {.key = 3, .modulator = lfo.Value(), .value = 0.5f};
    // 첫 묶음이 돌아오지 않은 모듈레이터는 아직 보이지 않는다.
    modulators[3] = {.key = 4, .modulator = {}, .value = 1.0f};
    AudioControlMixSnapshot active;
    active.mix = mix.Value();
    active.stopping = true;
    active.remainingSeconds = 1.25;
    active.stageCount = 2;
    active.stages[0] = {.bus = volume.Value(), .value = 0.5f, .target = 0.125f};
    active.stages[1] = {.bus = filter.Value(), .value = 1.0f, .target = 0.0f};
    TestNames names;
    scene.panel->Modulation().Show(modulators, Span<const AudioControlMixSnapshot>(&active, 1),
                                   names);
    REQUIRE(scene.Paint());
    const AudioInspectorValueTable& table = *scene.panel->Modulation().Modulators();
    CHECK(table.VisibleCount() == 3);
    // 낮은 패널에서 넘친 글이 다음 구획에 겹치지 않는다.
    const ui::Element& sections = *scene.panel->Modulation().Root();
    REQUIRE(sections.ChildCount() == 2);
    CHECK(sections.ChildAt(0)->GetClipping() == ui::ElementClipping::ClipToBounds &&
          sections.ChildAt(1)->GetClipping() == ui::ElementClipping::ClipToBounds);
    CHECK(Cell(table, 1, AudioInspectorModulatorColumn::Name) == "Hum");
    CHECK(Cell(table, 1, AudioInspectorModulatorColumn::UnitValue) == "0 dB");
    CHECK(Cell(table, 2, AudioInspectorModulatorColumn::UnitValue) == "20,000 Hz");
    CHECK(Cell(table, 3, AudioInspectorModulatorColumn::Type) == "LFO");
    CHECK(Cell(table, 3, AudioInspectorModulatorColumn::UnitValue).IsEmpty());

    AudioInspectorValueTable& mixes = *scene.panel->Modulation().Mixes();
    REQUIRE(mixes.VisibleCount() == 2);
    mixes.SortBy(At(AudioInspectorMixColumn::Value), ui::ColumnSortMode::Ascending);
    REQUIRE(scene.Paint());
    const uint64 first = mixes.VisibleRow(0).Key();
    CHECK(Cell(mixes, first, AudioInspectorMixColumn::Mix) == "Hum");
    CHECK(Cell(mixes, first, AudioInspectorMixColumn::Bus) == "Hum");
    CHECK(Cell(mixes, first, AudioInspectorMixColumn::Target) == "0.125");
    CHECK(Cell(mixes, first, AudioInspectorMixColumn::State) == "Stopping");
    CHECK(Cell(mixes, first, AudioInspectorMixColumn::TimeLeft) == "1.3 s");
}

// 장치의 형식과 시간을 단위와 함께 적는다. 장치가 없는 엔진에서는 이름 대신 까닭을 적는다.
TEST(EditorAudio_AudioInspectorDeviceRows) {
    InspectorScene scene("inspector-device", "inspector-device-engine");
    REQUIRE(scene.built && scene.tryout.Start(scene.preview.extensions));
    REQUIRE(scene.panel->Docks()->ActivateTab(editor::AudioInspectorDeviceTab));
    constexpr usize ValueColumn = 1;
    scene.Step();
    const AudioInspectorValueTable& table = *scene.panel->Device().Table();
    CHECK(table.VisibleCount() == static_cast<usize>(AudioInspectorDeviceRow::DeviceChanges));
    CHECK(table.VisibleRow(0).Key() == KeyOf(AudioInspectorDeviceRow::Device));
    CHECK(Cell(table, KeyOf(AudioInspectorDeviceRow::Device), ValueColumn) ==
          "None (no sound is heard)");
    CHECK(Cell(table, KeyOf(AudioInspectorDeviceRow::Backend), ValueColumn) == "Null");
    CHECK(Cell(table, KeyOf(AudioInspectorDeviceRow::Device), NameColumn) == "Output Device");

    scene.panel->Device().Show({.name = "Speakers",
                                .backend = "WASAPI",
                                .sampleRate = 48000,
                                .channels = 6,
                                .averageRenderNanoseconds = 1250000,
                                .longestRenderNanoseconds = 2500000,
                                .renderLoadPercent = audio::TimingOverflowPercent,
                                .underruns = 4});
    REQUIRE(scene.Paint());
    const auto value = [&table](AudioInspectorDeviceRow row) noexcept {
        return Cell(table, KeyOf(row), ValueColumn);
    };
    CHECK(value(AudioInspectorDeviceRow::Device) == "Speakers");
    CHECK(value(AudioInspectorDeviceRow::SampleRate) == "48,000 Hz");
    CHECK(value(AudioInspectorDeviceRow::Channels) == "6");
    CHECK(value(AudioInspectorDeviceRow::AverageRenderTime) == "1.25 ms");
    CHECK(value(AudioInspectorDeviceRow::LongestRenderTime) == "2.5 ms");
    CHECK(value(AudioInspectorDeviceRow::RenderLoad) == "Over 200%");
    CHECK(value(AudioInspectorDeviceRow::Underruns) == "4");
}

} // namespace audio_inspector_tabs_tests_file

#endif // ROCKS_WITH_EDITOR_DATA

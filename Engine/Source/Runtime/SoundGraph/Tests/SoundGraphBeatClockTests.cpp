#include <AudioAssets/SoundPcm.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <SoundGraph/SoundGraphBeatClocks.h>
#include <SoundGraph/SoundGraphInstance.h>
#include <SoundGraph/SoundGraphProgramFormat.h>
#include <SoundGraph/SoundGraphServices.h>
#include <TestSupport/Test.h>

// AU10f7e BeatClock 노드 시험이다(Docs/Design/AudioSystem 3.57.44절): 빌더 시계 이름 표(같은 이름
// 한 칸·빈 이름·한도)와 형식 왕복, 직접 낸 시계 칸 → 블록 믹스 frame의 Beat·Bar trigger frame과
// Beat·Bar·Beat Position, 멈춘 시계·믹스 frame 모름·generation 바뀜·없는 이름은 trigger 없음·0.
namespace sound_graph_beat_clock_tests_file {

using namespace rocks;
using namespace rocks::soundgraph;

namespace {

constexpr uint32 ClockSlot = 3;
constexpr uint32 ClockGeneration = 5;
constexpr uint32 Scene = 0;
constexpr uint32 SceneEpoch = 1;
constexpr uint64 ClockStart = 1000;
constexpr double FramesPerTick = 100.0;
// tick 8 = beat 하나 = 800 frame이다.
constexpr uint64 BeatFrames = 800;
constexpr StringView ClockName = "Main";

// 값 출력 번호다(ClockGraph의 AddValueOutput 순서).
enum Output : uint32 {
    OnBeat,
    OnBar,
    Beat,
    Bar,
    Position
};

SoundGraphBeatClockState Running(bool running = true,
                                 uint32 generation = ClockGeneration) noexcept {
    SoundGraphBeatClockState state;
    state.generation = generation;
    state.running = running;
    audio::BeatTimeline& timeline = state.timeline;
    timeline.segments[0].startFrame = ClockStart;
    timeline.segments[0].framesPerTick = FramesPerTick;
    timeline.segments[0].transportStart = true;
    timeline.segmentCount = 1;
    timeline.sections[0].startFrame = ClockStart;
    if (!audio::BuildBeatSignature(audio::BeatTimeSignature{}, timeline.sections[0].info)) {
        platform::Fatal("Beat clock test signature was rejected");
    }

    timeline.sectionCount = 1;
    return state;
}

// 시계 이름 하나(name)의 BeatClock → Output 순서 값 출력, 오실레이터 → mono 출력이다.
SharedPtr<const SoundGraphProgram> ClockGraph(Allocator& allocator, StringView name) noexcept {
    SoundGraphBuilder builder(allocator);
    auto clock = builder.AddBeatClock(name);
    SoundNodeSettings settings;
    settings.ints[0] = clock ? static_cast<int32>(clock.Value()) : -1;
    auto node = builder.AddNode("Sound.BeatClock", settings);
    auto oscillator = builder.AddNode("Sound.Oscillator", SoundNodeSettings{});
    constexpr SoundPinType Types[] = {SoundPinType::Trigger, SoundPinType::Trigger,
                                      SoundPinType::Int, SoundPinType::Int, SoundPinType::Float};
    constexpr StringView Names[] = {"OnBeat", "OnBar", "Beat", "Bar", "Position"};
    bool ok = clock && node && oscillator &&
              builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
              builder.ConnectOutput(0, oscillator.Value(), 0).IsOk();
    for (uint32 output = 0; output < 5 && ok; ++output) {
        auto added = builder.AddValueOutput(Names[output], Types[output]);
        ok = added && builder.ConnectValueOutput(added.Value(), node.Value(), output).IsOk();
    }

    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        platform::Fatal("Sound graph beat clock test graph was not built");
    }

    return built.Value();
}

const TriggerBuffer& Triggers(const SoundGraphInstance& instance, Output output) noexcept {
    return *static_cast<const TriggerBuffer*>(instance.ValueOutput(output));
}

int32 IntOf(const SoundGraphInstance& instance, Output output) noexcept {
    return *static_cast<const int32*>(instance.ValueOutput(output));
}

float PositionOf(const SoundGraphInstance& instance) noexcept {
    return *static_cast<const float*>(instance.ValueOutput(Position));
}

void Render(SoundGraphInstance& instance, uint64 mixFrame) noexcept {
    instance.SetBlockMixFrame(mixFrame);
    instance.RenderBlock();
}

struct ClockFixture {
    explicit ClockFixture(Allocator& allocator) noexcept {
        auto made = SharedPtr<SoundGraphBeatClocks>::TryMake(allocator);
        if (!made) {
            platform::Fatal("Beat clock table was not allocated");
        }

        clocks = made.Value();
        clocks->Publish(ClockSlot, Scene, SceneEpoch, ClockName, Running());
        services.beatClocks = clocks;
        services.beatScene = Scene;
        services.beatSceneEpoch = SceneEpoch;
        environment.services = &services;
    }

    SharedPtr<SoundGraphBeatClocks> clocks;
    SoundGraphServices services;
    SoundNodeEnvironment environment;
};

} // namespace

// 같은 이름은 같은 번호, 빈 이름 InvalidArgument, 한도를 넘으면 TooManyBeatClocks다. 형식 왕복이
// 이름 표를 지킨다.
TEST(SoundGraph_BeatClockTable) {
    SystemAllocator allocator;
    {
        SoundGraphBuilder builder(allocator);
        CHECK(builder.AddBeatClock("").Error() == ErrorCode::InvalidArgument);
        char name[2] = {'A', 0};
        for (uint32 index = 0; index < MaxSoundGraphBeatClocks; ++index) {
            name[0] = static_cast<char>('A' + index);
            auto added = builder.AddBeatClock(StringView(name, 1));
            REQUIRE(added);
            CHECK(added.Value() == index);
        }

        CHECK(builder.AddBeatClock("A").Value() == 0);
        CHECK(!builder.AddBeatClock("Extra"));
        CHECK(builder.FirstError().code == SoundGraphBuildCode::TooManyBeatClocks);
    }

    const SharedPtr<const SoundGraphProgram> original = ClockGraph(allocator, ClockName);
    REQUIRE(original->BeatClocks().Size() == 1);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteSoundGraphProgram(*original, bytes));
    auto read =
        ReadSoundGraphProgram(bytes.View(), Span<const SharedPtr<const SoundPcm>>(), allocator);
    REQUIRE(read);
    REQUIRE(read.Value()->BeatClocks().Size() == 1);
    CHECK(read.Value()->BeatClocks()[0].View() == ClockName);
}

// 시작 블록은 frame 0에 Beat·Bar, 값 1·1·0이다. 다음 beat가 든 블록은 그 frame에 Beat만, 위치는
// 블록 시작의 bar 안 위치다.
TEST(SoundGraph_BeatClockTriggers) {
    SystemAllocator allocator;
    ClockFixture fixture(allocator);
    auto instance = SoundGraphInstance::TryCreate(ClockGraph(allocator, ClockName),
                                                  fixture.environment, allocator);
    REQUIRE(instance);
    SoundGraphInstance& graph = *instance.Value();
    Render(graph, ClockStart);
    REQUIRE(Triggers(graph, OnBeat).count == 1);
    CHECK(Triggers(graph, OnBeat).frames[0] == 0);
    REQUIRE(Triggers(graph, OnBar).count == 1);
    CHECK(Triggers(graph, OnBar).frames[0] == 0);
    CHECK(IntOf(graph, Beat) == 1);
    CHECK(IntOf(graph, Bar) == 1);
    CHECK(PositionOf(graph) == 0.0f);

    // [1600, 1856): beat 2가 1800에 온다. 1600은 beat 1의 3/4이다.
    Render(graph, ClockStart + 600);
    REQUIRE(Triggers(graph, OnBeat).count == 1);
    CHECK(Triggers(graph, OnBeat).frames[0] == 200);
    CHECK(Triggers(graph, OnBar).count == 0);
    CHECK(IntOf(graph, Beat) == 1);
    CHECK(PositionOf(graph) == 0.75f);

    // bar 2 시작(4 beat 뒤) 블록이다.
    Render(graph, ClockStart + 4 * BeatFrames - 10);
    REQUIRE(Triggers(graph, OnBar).count == 1);
    CHECK(Triggers(graph, OnBar).frames[0] == 10);
    CHECK(IntOf(graph, Bar) == 1);
}

// 멈춘 시계·믹스 frame 모름·generation 바뀜은 trigger 없음·값 0이다.
TEST(SoundGraph_BeatClockInactive) {
    SystemAllocator allocator;
    ClockFixture fixture(allocator);
    auto instance = SoundGraphInstance::TryCreate(ClockGraph(allocator, ClockName),
                                                  fixture.environment, allocator);
    REQUIRE(instance);
    SoundGraphInstance& graph = *instance.Value();
    Render(graph, NoSoundMixFrame);
    CHECK(Triggers(graph, OnBeat).count == 0);
    CHECK(IntOf(graph, Beat) == 0);

    fixture.clocks->Publish(ClockSlot, Scene, SceneEpoch, ClockName, Running(false));
    Render(graph, ClockStart);
    CHECK(Triggers(graph, OnBeat).count == 0);
    CHECK(IntOf(graph, Bar) == 0);

    fixture.clocks->Publish(ClockSlot, Scene, SceneEpoch, ClockName, Running());
    Render(graph, ClockStart);
    CHECK(Triggers(graph, OnBeat).count == 1);

    // 지우고 같은 이름으로 다시 만든 시계(generation 다름)는 보지 않는다.
    fixture.clocks->Clear(ClockSlot);
    fixture.clocks->Publish(ClockSlot, Scene, SceneEpoch, ClockName,
                            Running(true, ClockGeneration + 1));
    Render(graph, ClockStart);
    CHECK(Triggers(graph, OnBeat).count == 0);
    CHECK(IntOf(graph, Beat) == 0);
}

// 재생 scene에 없는 이름·서비스 없음은 무음 시계다(생성은 된다).
TEST(SoundGraph_BeatClockMissing) {
    SystemAllocator allocator;
    ClockFixture fixture(allocator);
    auto missing = SoundGraphInstance::TryCreate(ClockGraph(allocator, "Other"),
                                                 fixture.environment, allocator);
    REQUIRE(missing);
    Render(*missing.Value(), ClockStart);
    CHECK(Triggers(*missing.Value(), OnBeat).count == 0);

    fixture.services.beatSceneEpoch = SceneEpoch + 1;
    auto otherScene = SoundGraphInstance::TryCreate(ClockGraph(allocator, ClockName),
                                                    fixture.environment, allocator);
    REQUIRE(otherScene);
    Render(*otherScene.Value(), ClockStart);
    CHECK(Triggers(*otherScene.Value(), OnBeat).count == 0);

    auto bare = SoundGraphInstance::TryCreate(ClockGraph(allocator, ClockName),
                                              SoundNodeEnvironment{}, allocator);
    REQUIRE(bare);
    Render(*bare.Value(), ClockStart);
    CHECK(Triggers(*bare.Value(), OnBar).count == 0);
    CHECK(IntOf(*bare.Value(), Bar) == 0);
}

} // namespace sound_graph_beat_clock_tests_file

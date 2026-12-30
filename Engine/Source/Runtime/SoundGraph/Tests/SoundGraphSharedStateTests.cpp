#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <SoundGraph/SoundGraphGeneratorFactory.h>
#include <SoundGraph/SoundGraphInstance.h>
#include <SoundGraph/SoundGraphProgram.h>
#include <SoundGraph/SoundGraphSharedStates.h>
#include <TestSupport/Test.h>

// AU10f5d3 Random Get·Shuffle 공유 상태 시험이다(Docs/Design/AudioSystem 3.57.32절): 같은 표를 쓰는
// 두 인스턴스는 한 stream을 번갈아 쓴다(한 인스턴스가 두 배로 뽑은 수열과 같다), 꺼짐·미리 듣기는
// 따로, SameData는 배열 내용이 같을 때만 나눈다, Shuffle 공유는 두 인스턴스가 한 순열을 나눠 쓴다,
// 팩토리는 같은 scope에서만 표를 나눈다.
namespace sound_graph_shared_state_tests_file {

using namespace rocks;
using namespace rocks::soundgraph;

namespace {

constexpr uint32 Draws = 24;
constexpr uint32 ShuffleSize = 5;
constexpr int32 FixedSeed = 7;
constexpr int32 SameNodeBehavior = 0;
constexpr int32 SameDataBehavior = 2;

struct SharedGraph {
    SharedPtr<const SoundGraphProgram> program;
    uint32 next = NoSoundSlot;
    uint32 values = NoSoundSlot;
};

// 그래프 입력 Next → (Random Get Index | Shuffle Value) → Float → Audio 출력이다. In Array는 그래프
// 입력 Values(기본 0..4)다.
SharedGraph BuildSharedGraph(Allocator& allocator, bool shuffle, bool enable,
                             int32 behavior) noexcept {
    SoundGraphBuilder builder(allocator);
    SoundValue elements[ShuffleSize];
    for (uint32 index = 0; index < ShuffleSize; ++index) {
        elements[index] = SoundValue::Float(static_cast<float>(index));
    }

    SoundValue values = SoundValue::Of(SoundPinType::FloatArray);
    values.intValue = static_cast<int32>(
        builder.AddArray(SoundPinType::FloatArray, Span<const SoundValue>(elements)).Value());
    SharedGraph graph;
    graph.next =
        builder.AddInput("Next", SoundPinType::Trigger, SoundValue::Of(SoundPinType::Trigger))
            .Value();
    graph.values = builder.AddInput("Values", SoundPinType::FloatArray, values).Value();
    SoundNodeSettings settings;
    settings.ints[0] = static_cast<int32>(SoundPinType::FloatArray);
    settings.ints[1] = behavior;
    const uint32 node =
        builder.AddNode(shuffle ? "Sound.ArrayShuffle" : "Sound.ArrayRandomGet", settings).Value();
    SoundNodeSettings intToFloat;
    intToFloat.ints[0] = static_cast<int32>(SoundPinType::Int);
    intToFloat.ints[1] = static_cast<int32>(SoundPinType::Float);
    SoundNodeSettings floatToAudio;
    floatToAudio.ints[0] = static_cast<int32>(SoundPinType::Float);
    floatToAudio.ints[1] = static_cast<int32>(SoundPinType::Audio);
    const uint32 toAudio = builder.AddNode("Sound.Convert", floatToAudio).Value();
    // Random Get: 4 Seed·6 Enable·출력 3 Index, Shuffle: 4 Seed·6 Enable·출력 3 Value.
    bool ok = builder.ConnectInput(graph.next, node, 0).IsOk() &&
              builder.ConnectInput(graph.values, node, shuffle ? 3 : 2).IsOk() &&
              builder.SetDefault(node, 4, SoundValue::Int(FixedSeed)).IsOk() &&
              builder.SetDefault(node, 6, SoundValue::Bool(enable)).IsOk();
    if (shuffle) {
        ok = ok && builder.Connect(node, 3, toAudio, 0).IsOk();
    } else {
        const uint32 toFloat = builder.AddNode("Sound.Convert", intToFloat).Value();
        ok = ok && builder.Connect(node, 3, toFloat, 0).IsOk() &&
             builder.Connect(toFloat, 0, toAudio, 0).IsOk();
    }

    ok = ok && builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
         builder.ConnectOutput(0, toAudio, 0).IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        platform::Fatal("Sound graph shared state test program was not built");
    }

    graph.program = Move(built.Value());
    return graph;
}

UniquePtr<SoundGraphInstance> MakeInstance(const SharedGraph& graph, Allocator& allocator,
                                           SharedPtr<SoundGraphSharedStates> shared,
                                           bool preview = false) noexcept {
    SoundNodeEnvironment environment;
    environment.preview = preview;
    auto made = SoundGraphInstance::TryCreate(graph.program, environment, allocator, Move(shared));
    if (!made) {
        platform::Fatal("Sound graph shared state test instance was not created");
    }

    return Move(made.Value());
}

SharedPtr<SoundGraphSharedStates> MakeStates(const SharedGraph& graph,
                                             Allocator& allocator) noexcept {
    auto made = SoundGraphSharedStates::TryCreate(*graph.program, allocator);
    if (!made) {
        platform::Fatal("Sound graph shared state table was not created");
    }

    return Move(made.Value());
}

// Next 한 번 뒤 출력(번호·값)이다.
float Draw(SoundGraphInstance& instance, uint32 next) noexcept {
    (void)instance.Trigger(next);
    instance.RenderBlock();
    return instance.Output(0)[0];
}

} // namespace

// Random Get SameNode: 공유 켜면 두 인스턴스가 한 stream을 번갈아 쓴다, 끄면 같은 seed라 각자 같은
// 수열이다, 미리 듣기는 공유하지 않는다.
TEST(SoundGraph_RandomGetSharedState) {
    SystemAllocator allocator;
    const SharedGraph graph = BuildSharedGraph(allocator, false, true, SameNodeBehavior);
    UniquePtr<SoundGraphInstance> alone =
        MakeInstance(graph, allocator, MakeStates(graph, allocator));
    float sequence[Draws * 2] = {};
    for (float& value : sequence) {
        value = Draw(*alone, graph.next);
    }

    const SharedPtr<SoundGraphSharedStates> states = MakeStates(graph, allocator);
    CHECK(!states->IsEmpty());
    UniquePtr<SoundGraphInstance> first = MakeInstance(graph, allocator, states);
    UniquePtr<SoundGraphInstance> second = MakeInstance(graph, allocator, states);
    bool interleaved = true;
    for (uint32 draw = 0; draw < Draws; ++draw) {
        interleaved = interleaved && Draw(*first, graph.next) == sequence[draw * 2];
        interleaved = interleaved && Draw(*second, graph.next) == sequence[draw * 2 + 1];
    }

    CHECK(interleaved);

    UniquePtr<SoundGraphInstance> previewOne = MakeInstance(graph, allocator, states, true);
    UniquePtr<SoundGraphInstance> previewTwo = MakeInstance(graph, allocator, states, true);
    bool separate = true;
    for (uint32 draw = 0; draw < Draws; ++draw) {
        separate = separate && Draw(*previewOne, graph.next) == Draw(*previewTwo, graph.next);
    }

    CHECK(separate);

    const SharedGraph off = BuildSharedGraph(allocator, false, false, SameNodeBehavior);
    const SharedPtr<SoundGraphSharedStates> offStates = MakeStates(off, allocator);
    UniquePtr<SoundGraphInstance> offOne = MakeInstance(off, allocator, offStates);
    UniquePtr<SoundGraphInstance> offTwo = MakeInstance(off, allocator, offStates);
    bool independent = true;
    for (uint32 draw = 0; draw < Draws; ++draw) {
        independent = independent && Draw(*offOne, off.next) == Draw(*offTwo, off.next);
    }

    CHECK(independent);
}

// SameData: 배열 내용이 다르면 따로(각자 혼자 뽑은 수열), 같으면 나눈다.
TEST(SoundGraph_RandomGetSameData) {
    SystemAllocator allocator;
    const SharedGraph graph = BuildSharedGraph(allocator, false, true, SameDataBehavior);
    UniquePtr<SoundGraphInstance> alone =
        MakeInstance(graph, allocator, MakeStates(graph, allocator));
    float sequence[Draws] = {};
    for (float& value : sequence) {
        value = Draw(*alone, graph.next);
    }

    SystemAllocator valueAllocator;
    SoundGraphArray other(valueAllocator);
    other.type = SoundPinType::FloatArray;
    const SoundValue otherElements[] = {SoundValue::Float(9.0f), SoundValue::Float(8.0f),
                                        SoundValue::Float(7.0f), SoundValue::Float(6.0f),
                                        SoundValue::Float(5.0f)};
    REQUIRE(FillSoundGraphArray(other, Span<const SoundValue>(otherElements)));
    SoundValue otherValue = SoundValue::Of(SoundPinType::FloatArray);
    otherValue.arrayValue = &other;

    const SharedPtr<SoundGraphSharedStates> states = MakeStates(graph, allocator);
    UniquePtr<SoundGraphInstance> first = MakeInstance(graph, allocator, states);
    UniquePtr<SoundGraphInstance> second = MakeInstance(graph, allocator, states);
    REQUIRE(second->SetValue(graph.values, otherValue));
    bool separate = true;
    for (uint32 draw = 0; draw < Draws; ++draw) {
        separate = separate && Draw(*first, graph.next) == sequence[draw];
        (void)Draw(*second, graph.next);
    }

    CHECK(separate);
}

// Shuffle 공유: 두 인스턴스가 한 순열을 나눠 쓴다(번갈아 다섯 번이면 원소 다섯이 모두 나온다).
TEST(SoundGraph_ShuffleSharedState) {
    SystemAllocator allocator;
    const SharedGraph graph = BuildSharedGraph(allocator, true, true, SameNodeBehavior);
    const SharedPtr<SoundGraphSharedStates> states = MakeStates(graph, allocator);
    UniquePtr<SoundGraphInstance> first = MakeInstance(graph, allocator, states);
    UniquePtr<SoundGraphInstance> second = MakeInstance(graph, allocator, states);
    bool seen[ShuffleSize] = {};
    for (uint32 draw = 0; draw < ShuffleSize; ++draw) {
        SoundGraphInstance& instance = draw % 2 == 0 ? *first : *second;
        const float value = Draw(instance, graph.next);
        REQUIRE(value >= 0.0f && value < static_cast<float>(ShuffleSize));
        seen[static_cast<uint32>(value)] = true;
    }

    bool all = true;
    for (const bool hit : seen) {
        all = all && hit;
    }

    CHECK(all);
}

// 팩토리: 같은 scope의 인스턴스만 공유 표를 나눈다(scope null은 공유 없음).
TEST(SoundGraph_FactorySharedScopes) {
    SystemAllocator allocator;
    const SharedGraph graph = BuildSharedGraph(allocator, false, true, SameNodeBehavior);
    SoundGraphGeneratorFactory factory(allocator, graph.program, audio::DefaultMixSampleRate);
    const int scopeA = 0;
    const int scopeB = 0;
    SoundNodeEnvironment environment;
    auto sameOne = factory.CreateInstance(allocator, environment, &scopeA);
    auto sameTwo = factory.CreateInstance(allocator, environment, &scopeA);
    auto otherScope = factory.CreateInstance(allocator, environment, &scopeB);
    auto unscoped = factory.CreateInstance(allocator, environment, nullptr);
    REQUIRE(sameOne && sameTwo && otherScope && unscoped);
    // 같은 scope면 번갈아 뽑아 같은 값이 연달아 나오지 않는다(반복 금지 창 공유), 다른 scope·
    // scope 없음은 같은 seed라 첫 값이 같다.
    const float a = Draw(*sameOne.Value(), graph.next);
    const float b = Draw(*sameTwo.Value(), graph.next);
    CHECK(a != b);
    CHECK(Draw(*otherScope.Value(), graph.next) == a);
    CHECK(Draw(*unscoped.Value(), graph.next) == a);
}

} // namespace sound_graph_shared_state_tests_file

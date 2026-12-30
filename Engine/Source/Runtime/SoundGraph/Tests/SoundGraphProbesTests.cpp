#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <SoundGraph/SoundGraphInstance.h>
#include <SoundGraph/SoundGraphProbes.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// AU10h4c 중간 출력 감시 시험이다(Docs/Design/AudioSystem 3.60b.4절): 타입마다의 값, 노드가 돈 직후
// 읽기(칸 재사용), Audio 최대와 Trigger 누계, 글 자르기, 묶음 바꾸기, 물러나는 인스턴스, 거부,
// AudioRT 무할당.
namespace sound_graph_probes_tests_file {

using namespace rocks;
using namespace rocks::soundgraph;

namespace {

constexpr uint32 Block = SoundGraphBlockFrames;
constexpr float Tolerance = 1.0e-5f;
constexpr float ClipLevel = 0.01f;
constexpr uint32 ClipFrames = 48000;
constexpr uint32 PlayerAudioPin = 10;
constexpr uint32 ChainNodes = 6;
constexpr float ChainFactor = 2.0f;
constexpr uint32 FadeBlocks = 4;

bool Near(double actual, double expected) noexcept {
    return math::Abs(actual - expected) <= static_cast<double>(Tolerance);
}

SoundGraphProbe InputProbe(uint32 input) noexcept {
    return SoundGraphProbe{SoundGraphProbeKind::GraphInput, 0, input};
}

SoundGraphProbe NodeProbe(uint32 node, uint32 output = 0) noexcept {
    return SoundGraphProbe{SoundGraphProbeKind::NodeOutput, node, output};
}

SharedPtr<const SoundPcm> LevelClip(Allocator& allocator) noexcept {
    auto made = SoundPcm::TryAllocate(allocator, 1, ClipFrames, audio::DefaultMixSampleRate);
    if (!made) {
        platform::Fatal("Probe test clip was not allocated");
    }

    for (float& sample : made.Value()->MutableChannel(0)) {
        sample = ClipLevel;
    }

    return SharedPtr<const SoundPcm>(Move(made.Value()));
}

SharedPtr<const SoundGraphProgram> Finish(SoundGraphBuilder& builder, bool ok,
                                          Allocator& allocator) noexcept {
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        platform::Fatal("Probe test program was not built");
    }

    return built.Value();
}

// OnPlay → Clip Player → Gain(×2) ChainNodes개 → 출력이다. 단마다 크기가 두 배라 칸을 잘못 읽으면
// 드러난다. 노드 키를 단다.
SharedPtr<const SoundGraphProgram> ChainGraph(Allocator& allocator,
                                              const SharedPtr<const SoundPcm>& clip) noexcept {
    SoundGraphBuilder builder(allocator);
    SoundNodeSettings mono;
    mono.ints[0] = 1;
    const uint32 player = builder.AddNode("Sound.ClipPlayer", mono).Value();
    SoundValue value = SoundValue::Of(SoundPinType::Clip);
    value.intValue = static_cast<int32>(builder.AddClip(clip).Value());
    bool ok = builder.ConnectInput(SoundGraphOnPlayInput, player, 0).IsOk() &&
              builder.SetDefault(player, 2, value).IsOk() &&
              builder.SetNodeKey(player, Guid{9, 1}).IsOk();
    uint32 from = player;
    uint32 pin = PlayerAudioPin;
    for (uint32 index = 0; index < ChainNodes; ++index) {
        const uint32 gain = builder.AddNode("Sound.Gain", SoundNodeSettings{}).Value();
        ok = ok && builder.Connect(from, pin, gain, 0).IsOk() &&
             builder.SetDefault(gain, 1, SoundValue::Float(ChainFactor)).IsOk() &&
             builder.SetNodeKey(gain, Guid{9, 2 + index}).IsOk();
        from = gain;
        pin = 0;
    }

    ok = ok && builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
         builder.ConnectOutput(0, from, 0).IsOk();
    return Finish(builder, ok, allocator);
}

// 노드를 거치지 않은 타입마다의 입력이다(순서:
// Float·Int·Bool·Time·Go(Trigger)·Text·List·Clip·Bank).
struct TypedGraph {
    SharedPtr<const SoundGraphProgram> program;
    uint32 first = 0;
};

TypedGraph MakeTypedGraph(Allocator& allocator, const SharedPtr<const SoundPcm>& clip,
                          StringView text) noexcept {
    SoundGraphBuilder builder(allocator);
    SoundValue string = SoundValue::Of(SoundPinType::String);
    string.intValue = static_cast<int32>(builder.AddString(text).Value());
    const SoundValue elements[] = {SoundValue::Float(1.0f), SoundValue::Float(2.0f),
                                   SoundValue::Float(3.0f)};
    SoundValue list = SoundValue::Of(SoundPinType::FloatArray);
    list.intValue = static_cast<int32>(
        builder.AddArray(SoundPinType::FloatArray, Span<const SoundValue>(elements)).Value());
    (void)builder.AddClip(clip);
    SoundValue second = SoundValue::Of(SoundPinType::Clip);
    second.intValue = static_cast<int32>(builder.AddClip(clip).Value());
    TypedGraph made;
    made.first = builder.AddInput("Float", SoundPinType::Float, SoundValue::Float(0.25f)).Value();
    const bool ok =
        builder.AddInput("Int", SoundPinType::Int, SoundValue::Int(-7)).IsOk() &&
        builder.AddInput("Bool", SoundPinType::Bool, SoundValue::Bool(true)).IsOk() &&
        builder.AddInput("Time", SoundPinType::Time, SoundValue::Time(1.5)).IsOk() &&
        builder.AddInput("Go", SoundPinType::Trigger, SoundValue::Of(SoundPinType::Trigger))
            .IsOk() &&
        builder.AddInput("Text", SoundPinType::String, string).IsOk() &&
        builder.AddInput("List", SoundPinType::FloatArray, list).IsOk() &&
        builder.AddInput("Clip", SoundPinType::Clip, second).IsOk() &&
        builder
            .AddInput("Bank", SoundPinType::WaveTableBank,
                      SoundValue::Of(SoundPinType::WaveTableBank))
            .IsOk() &&
        builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk();
    made.program = Finish(builder, ok, allocator);
    return made;
}

UniquePtr<SoundGraphInstance> MakeInstance(SharedPtr<const SoundGraphProgram> program,
                                           Allocator& allocator) noexcept {
    auto made = SoundGraphInstance::TryCreate(Move(program), SoundNodeEnvironment{}, allocator);
    if (!made) {
        platform::Fatal("Probe test instance was not created");
    }

    return Move(made.Value());
}

SharedPtr<SoundGraphProbeSet> MakeSet(Allocator& allocator,
                                      const SharedPtr<const SoundGraphProgram>& program,
                                      Span<const SoundGraphProbe> probes) noexcept {
    auto made = SoundGraphProbeSet::TryCreate(allocator, program, probes);
    if (!made) {
        platform::Fatal("Probe test set was not created");
    }

    return Move(made.Value());
}

void Skip(SoundGraphGenerator& generator, uint32 blocks) noexcept {
    float samples[Block];
    audio::PlanarView view;
    view.channelCount = 1;
    view.frameCount = Block;
    view.channels[0] = samples;
    for (uint32 block = 0; block < blocks; ++block) {
        generator.Generate(view);
    }
}

} // namespace

// 타입마다 값을 그대로 옮긴다. 돌기 전에는 값이 없고, 파라미터를 바꾸면 다음 블록에 보인다.
TEST(SoundGraphProbes_EveryType) {
    SystemAllocator allocator;
    const TypedGraph graph = MakeTypedGraph(allocator, LevelClip(allocator), "hello");
    SoundGraphProbe probes[9];
    for (uint32 index = 0; index < 9; ++index) {
        probes[index] = InputProbe(graph.first + index);
    }

    const SharedPtr<SoundGraphProbeSet> set = MakeSet(allocator, graph.program, probes);
    const UniquePtr<SoundGraphInstance> instance = MakeInstance(graph.program, allocator);
    REQUIRE(instance->SetProbes(set));
    for (uint32 index = 0; index < 9; ++index) {
        CHECK(!set->Read(index).hasValue);
    }

    instance->RenderBlock();
    CHECK(set->Read(0).type == SoundPinType::Float && set->Read(0).number == 0.25);
    CHECK(set->Read(1).type == SoundPinType::Int && set->Read(1).integer == -7);
    CHECK(set->Read(2).type == SoundPinType::Bool && set->Read(2).integer == 1);
    CHECK(set->Read(3).type == SoundPinType::Time && set->Read(3).number == 1.5);
    CHECK(set->Read(4).type == SoundPinType::Trigger && set->Read(4).triggers == 0);
    const SoundGraphProbeReading text = set->Read(5);
    CHECK(text.hasValue && StringView(text.text, text.textBytes) == "hello");
    CHECK(set->Read(6).type == SoundPinType::FloatArray && set->Read(6).integer == 3);
    CHECK(set->Read(7).type == SoundPinType::Clip && set->Read(7).integer == 1);
    CHECK(set->Read(8).type == SoundPinType::WaveTableBank && set->Read(8).integer == -1);

    REQUIRE(instance->SetValue(graph.first, SoundValue::Float(0.75f)));
    REQUIRE(instance->SetValue(graph.first + 1, SoundValue::Int(2147483647)));
    REQUIRE(instance->SetValue(graph.first + 2, SoundValue::Bool(false)));
    REQUIRE(instance->SetValue(graph.first + 7, SoundValue::Of(SoundPinType::Clip)));
    REQUIRE(instance->Trigger(graph.first + 4));
    CHECK(set->Read(0).number == 0.25);
    instance->RenderBlock();
    CHECK(set->Read(0).number == 0.75 && set->Read(1).integer == 2147483647);
    CHECK(set->Read(2).integer == 0 && set->Read(4).triggers == 1);
    CHECK(set->Read(7).integer == -1);
    // 읽지 않은 수는 블록이 지나도 남고, 읽으면 0에서 다시 센다.
    REQUIRE(instance->Trigger(graph.first + 4));
    instance->RenderBlock();
    instance->RenderBlock();
    const SoundGraphProbeReading fired = set->Read(4);
    CHECK(fired.isNew && fired.triggers == 1);
    const SoundGraphProbeReading idle = set->Read(4);
    CHECK(idle.hasValue && !idle.isNew && idle.triggers == 0);
    instance->RenderBlock();
    CHECK(set->Read(4).isNew);
}

// 긴 글은 문자 가운데에서 자르지 않는다. 63 byte 뒤의 3 byte 문자는 통째로 빠진다.
TEST(SoundGraphProbes_LongTextIsCutAtCharacter) {
    SystemAllocator allocator;
    char text[SoundGraphProbeTextBytes + 3];
    for (char& each : text) {
        each = 'a';
    }

    text[63] = static_cast<char>(0xEA);
    text[64] = static_cast<char>(0xB0);
    text[65] = static_cast<char>(0x80);
    const TypedGraph graph =
        MakeTypedGraph(allocator, LevelClip(allocator), StringView(text, sizeof(text)));
    const SoundGraphProbe probe = InputProbe(graph.first + 5);
    const SharedPtr<SoundGraphProbeSet> set =
        MakeSet(allocator, graph.program, Span<const SoundGraphProbe>(&probe, 1));
    const UniquePtr<SoundGraphInstance> instance = MakeInstance(graph.program, allocator);
    REQUIRE(instance->SetProbes(set));
    instance->RenderBlock();
    CHECK(set->Read(0).textBytes == 63);
}

// 고정 값도 같은 모양으로 읽는다.
TEST(SoundGraphProbes_FixedValues) {
    SystemAllocator allocator;
    const TypedGraph graph = MakeTypedGraph(allocator, LevelClip(allocator), "hello");
    const SoundGraphProgram& program = *graph.program;
    CHECK(ReadFixedSoundValue(program, SoundValue::Float(0.5f)).number == 0.5);
    CHECK(ReadFixedSoundValue(program, SoundValue::Int(3)).integer == 3);
    CHECK(ReadFixedSoundValue(program, SoundValue::Bool(true)).integer == 1);
    CHECK(ReadFixedSoundValue(program, SoundValue::Time(2.0)).number == 2.0);
    for (const uint32 input : {5u, 6u, 7u, 8u}) {
        const SoundGraphProbeReading reading =
            ReadFixedSoundValue(program, program.Inputs()[graph.first + input].defaultValue);
        CHECK(reading.hasValue && reading.type == program.Inputs()[graph.first + input].type);
        CHECK(input != 5 || StringView(reading.text, reading.textBytes) == "hello");
        CHECK(input != 6 || reading.integer == 3);
        CHECK(input != 7 || reading.integer == 1);
    }

    SoundValue outside = SoundValue::Of(SoundPinType::String);
    outside.intValue = 99;
    CHECK(!ReadFixedSoundValue(program, outside).hasValue);
    outside.type = SoundPinType::Clip;
    CHECK(ReadFixedSoundValue(program, outside).hasValue &&
          ReadFixedSoundValue(program, outside).integer == -1);
    // bank는 프로그램 밖에 있어 번호를 그대로 준다.
    outside.type = SoundPinType::WaveTableBank;
    CHECK(ReadFixedSoundValue(program, outside).integer == 99);
}

// 칸은 같은 블록 안에서도 다시 쓰인다. 노드가 돈 직후 읽으므로 단마다의 크기가 맞다. 최대는 읽을 때
// 되돌아가고, 켜지 않은 노드는 묶음에 없다.
TEST(SoundGraphProbes_ReadsRightAfterNode) {
    SystemAllocator allocator;
    const SharedPtr<const SoundGraphProgram> program = ChainGraph(allocator, LevelClip(allocator));
    REQUIRE(program->Nodes().Size() == ChainNodes + 1);
    // 순서를 뒤집어 준다. Read 번호는 준 순서다.
    SoundGraphProbe probes[ChainNodes + 1];
    for (uint32 index = 0; index <= ChainNodes; ++index) {
        const uint32 node = ChainNodes - index;
        probes[index] = NodeProbe(node, node == 0 ? PlayerAudioPin : 0);
    }

    const SharedPtr<SoundGraphProbeSet> set = MakeSet(allocator, program, probes);
    const UniquePtr<SoundGraphInstance> instance = MakeInstance(program, allocator);
    REQUIRE(instance->SetProbes(set));
    for (uint32 block = 0; block < 4; ++block) {
        instance->RenderBlock();
    }

    for (uint32 index = 0; index <= ChainNodes; ++index) {
        (void)set->Read(index);
    }

    instance->RenderBlock();
    double expected = static_cast<double>(ClipLevel);
    for (uint32 node = 0; node <= ChainNodes; ++node) {
        const uint32 index = ChainNodes - node;
        CHECK(Near(set->Read(index).number, expected));
        CHECK(set->Read(index).number == 0.0);
        expected *= static_cast<double>(ChainFactor);
    }
}

// 새 묶음은 다음 블록부터 쓰고 앞 묶음은 더 쓰지 않는다. 받기 전에 또 걸면 마지막 것만 걸린다.
TEST(SoundGraphProbes_ExchangeSets) {
    SystemAllocator allocator;
    const SharedPtr<const SoundGraphProgram> program = ChainGraph(allocator, LevelClip(allocator));
    const SoundGraphProbe probe = NodeProbe(1);
    const Span<const SoundGraphProbe> probes(&probe, 1);
    SharedPtr<SoundGraphProbeSet> sets[4];
    for (SharedPtr<SoundGraphProbeSet>& set : sets) {
        set = MakeSet(allocator, program, probes);
    }

    const UniquePtr<SoundGraphInstance> instance = MakeInstance(program, allocator);
    REQUIRE(instance->SetProbes(sets[0]));
    instance->RenderBlock();
    instance->RenderBlock();
    CHECK(sets[0]->Read(0).number > 0.0);

    // AudioRT가 새 묶음을 받기 전에는 앞 묶음을 놓지 않는다. 받지 않고 버린 묶음은 바로 놓는다.
    REQUIRE(instance->SetProbes(sets[1]) && instance->SetProbes(sets[2]) &&
            instance->SetProbes(sets[3]));
    instance->CollectProbes();
    CHECK(sets[0].UseCount() == 2 && sets[1].UseCount() == 2 && sets[2].UseCount() == 1 &&
          sets[3].UseCount() == 2);
    instance->RenderBlock();
    instance->CollectProbes();
    CHECK(sets[0].UseCount() == 1);
    for (uint32 block = 0; block < 3; ++block) {
        instance->RenderBlock();
        instance->CollectProbes();
    }

    CHECK(sets[0]->Read(0).number == 0.0);
    CHECK(!sets[2]->Read(0).hasValue);
    CHECK(sets[3]->Read(0).number > 0.0);
    CHECK(sets[1].UseCount() == 1 && sets[2].UseCount() == 1 && sets[3].UseCount() == 2);

    REQUIRE(instance->SetProbes(SharedPtr<SoundGraphProbeSet>()));
    instance->RenderBlock();
    instance->CollectProbes();
    CHECK(sets[3].UseCount() == 1);
    (void)sets[3]->Read(0);
    instance->RenderBlock();
    CHECK(sets[3]->Read(0).number == 0.0);
}

// 교체로 물러나는 인스턴스는 페이드 동안 쓰지 않는다. 새 인스턴스에는 새로 건다.
TEST(SoundGraphProbes_RetiringInstanceStopsWriting) {
    SystemAllocator allocator;
    const SharedPtr<const SoundPcm> clip = LevelClip(allocator);
    const SharedPtr<const SoundGraphProgram> first = ChainGraph(allocator, clip);
    const SharedPtr<const SoundGraphProgram> second = ChainGraph(allocator, clip);
    const SoundGraphProbe probe = NodeProbe(1);
    const Span<const SoundGraphProbe> probes(&probe, 1);
    const SharedPtr<SoundGraphProbeSet> before = MakeSet(allocator, first, probes);
    const SharedPtr<SoundGraphProbeSet> after = MakeSet(allocator, second, probes);
    SoundGraphGenerator generator(MakeInstance(first, allocator));
    REQUIRE(generator.Instance().SetProbes(before));
    Skip(generator, 3);
    CHECK(before->Read(0).number > 0.0);

    UniquePtr<SoundGraphInstance> next = MakeInstance(second, allocator);
    REQUIRE(next->SetProbes(after));
    REQUIRE(generator.OfferReplacement(Move(next), FadeBlocks * Block,
                                       SoundGraphReplaceMode::KeepState));
    Skip(generator, 1);
    (void)before->Read(0);
    (void)after->Read(0);
    Skip(generator, 2);
    CHECK(before->Read(0).number == 0.0);
    CHECK(after->Read(0).number > 0.0);
    Skip(generator, FadeBlocks + 2);
}

TEST(SoundGraphProbes_RefusesWrongPlaces) {
    SystemAllocator allocator;
    const SharedPtr<const SoundPcm> clip = LevelClip(allocator);
    const SharedPtr<const SoundGraphProgram> program = ChainGraph(allocator, clip);
    const auto refused = [&](const SharedPtr<const SoundGraphProgram>& of,
                             SoundGraphProbe probe) noexcept {
        auto made =
            SoundGraphProbeSet::TryCreate(allocator, of, Span<const SoundGraphProbe>(&probe, 1));
        return !made && made.Error() == ErrorCode::InvalidArgument;
    };
    CHECK(refused({}, NodeProbe(0)));
    CHECK(refused(program, NodeProbe(ChainNodes + 1)));
    CHECK(refused(program, NodeProbe(1, 1)));
    CHECK(refused(program, InputProbe(static_cast<uint32>(program->Inputs().Size()))));

    Array<SoundGraphProbe> many(allocator);
    REQUIRE(many.TryResize(MaxSoundGraphProbes + 1));
    for (SoundGraphProbe& probe : many) {
        probe = NodeProbe(1);
    }

    auto over = SoundGraphProbeSet::TryCreate(allocator, program, many.View());
    CHECK(!over && over.Error() == ErrorCode::CapacityExceeded);
    // 같은 자리를 여러 번 보아도 된다.
    REQUIRE(many.TryResize(MaxSoundGraphProbes));
    const SharedPtr<SoundGraphProbeSet> full = MakeSet(allocator, program, many.View());
    const UniquePtr<SoundGraphInstance> instance = MakeInstance(program, allocator);
    REQUIRE(instance->SetProbes(full));
    instance->RenderBlock();
    CHECK(full->Read(0).hasValue && full->Read(MaxSoundGraphProbes - 1).hasValue);

    // 다른 프로그램의 묶음은 걸지 않고 앞 묶음을 둔다.
    const SoundGraphProbe probe = NodeProbe(1);
    const SharedPtr<SoundGraphProbeSet> other =
        MakeSet(allocator, ChainGraph(allocator, clip), Span<const SoundGraphProbe>(&probe, 1));
    auto set = instance->SetProbes(other);
    CHECK(!set && set.Error() == ErrorCode::InvalidArgument);
    (void)full->Read(0);
    instance->RenderBlock();
    CHECK(full->Read(0).number > 0.0 && !other->Read(0).hasValue);
}

TEST(SoundGraphProbes_DoesNotAllocateWhileRendering) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    const SharedPtr<const SoundGraphProgram> program = ChainGraph(allocator, LevelClip(allocator));
    const SoundGraphProbe probes[] = {NodeProbe(0, PlayerAudioPin), NodeProbe(3),
                                      InputProbe(SoundGraphOnPlayInput)};
    const SharedPtr<SoundGraphProbeSet> first = MakeSet(allocator, program, probes);
    const SharedPtr<SoundGraphProbeSet> second = MakeSet(allocator, program, probes);
    const UniquePtr<SoundGraphInstance> instance = MakeInstance(program, allocator);
    const uint64 attempts = allocator.Attempts();
    REQUIRE(instance->SetProbes(first));
    instance->RenderBlock();
    CHECK(first->Read(2).triggers == 1);
    REQUIRE(instance->SetProbes(second));
    instance->RenderBlock();
    instance->CollectProbes();
    instance->RenderBlock();
    CHECK(allocator.Attempts() == attempts);
}

} // namespace sound_graph_probes_tests_file

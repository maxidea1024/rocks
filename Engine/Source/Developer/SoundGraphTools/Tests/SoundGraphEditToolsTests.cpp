#include "SoundGraphToolsTestEnv.h"

#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphMutator.h>
#include <SoundGraphTools/SoundGraphEditTools.h>
#include <SoundGraphTools/SoundGraphPatchTools.h>

// AU10f9b SoundGraph 편집 도우미 시험이다(Docs/Design/AudioSystem 3.57.46절 f9b2–f9b4):
// ConnectSoundGraphFormats는 UE 결합 표대로 채널을 잇고(형식 쌍·받는 핀 바꾸기·같은 간선 건너뜀),
// 형식이 없는 노드는 InvalidArgument, 없는 노드는 NotFound다. 명령은 mutator 한 번으로 적용된다.
namespace sound_graph_edit_tools_tests_file {

using namespace sound_graph_tools_test_env;

namespace {

constexpr uint64 EditSource = 1;
constexpr uint64 EditIdSeed = 0x534e44454449544full;
constexpr Guid EditPatchId{0x534e445041544348ull, 90};

struct PinSpec {
    StringView name;
    SoundPinType type;
};

// 채널 핀 count개(prefix 0…)의 Audio 핀 목록이다.
constexpr PinSpec InChannels[] = {{"In 0", SoundPinType::Audio}, {"In 1", SoundPinType::Audio},
                                  {"In 2", SoundPinType::Audio}, {"In 3", SoundPinType::Audio},
                                  {"In 4", SoundPinType::Audio}, {"In 5", SoundPinType::Audio},
                                  {"In 6", SoundPinType::Audio}, {"In 7", SoundPinType::Audio}};
constexpr PinSpec OutChannels[] = {{"Out 0", SoundPinType::Audio}, {"Out 1", SoundPinType::Audio},
                                   {"Out 2", SoundPinType::Audio}, {"Out 3", SoundPinType::Audio},
                                   {"Out 4", SoundPinType::Audio}, {"Out 5", SoundPinType::Audio},
                                   {"Out 6", SoundPinType::Audio}, {"Out 7", SoundPinType::Audio}};

// patch를 부르는 Patch 호출 노드 속성이다(사본 inputs·outputs).
Array<uint8> CallRecordOf(SoundToolsEnv& env, Guid patch, const PinSpec* inputSpecs, uint32 inputs,
                          const PinSpec* outputSpecs, uint32 outputs) noexcept {
    SoundPatchProperties properties(env.objects.ObjectAllocator());
    properties.patch = patch;
    bool ok = true;
    const auto append = [&](const PinSpec* specs, uint32 count,
                            Array<SoundPatchPin>& out) noexcept {
        for (uint32 index = 0; index < count; ++index) {
            SoundPatchPin pin(env.objects.ObjectAllocator());
            pin.type = static_cast<int32>(specs[index].type);
            ok = ok && pin.name.TryAssign(specs[index].name).IsOk() &&
                 out.TryPushBack(Move(pin)).IsOk();
        }
    };

    append(inputSpecs, inputs, properties.inputs);
    append(outputSpecs, outputs, properties.outputs);
    if (!ok) {
        platform::Fatal("Sound graph edit test call record was not built");
    }

    return env.Save(properties);
}

// 입력 채널 inputs개·출력 채널 outputs개인 Patch 호출 노드 속성이다.
Array<uint8> CallRecord(SoundToolsEnv& env, uint32 inputs, uint32 outputs) noexcept {
    return CallRecordOf(env, EditPatchId, InChannels, inputs, OutChannels, outputs);
}

Array<uint8> OutputRecord(SoundToolsEnv& env, StringView name) noexcept {
    SoundGraphOutputProperties properties(env.objects.ObjectAllocator());
    if (!properties.name.TryAssign(name)) {
        platform::Fatal("Sound graph edit test output name was not assigned");
    }

    return env.Save(properties);
}

// 정규 순서로 맞춘 Patch 문서를 공급자에 더한다.
void AddPatch(SoundGraphPatchSources& sources, Guid asset, SoundDocument& patch) noexcept {
    if (!patch.ready ||
        !nodegraph::CanonicalizeGraphDocument(patch.document, nullptr, patch.env.names,
                                              patch.env.allocator) ||
        !sources.Add(asset, "Patch", patch.document)) {
        platform::Fatal("Sound graph edit test patch was not added");
    }
}

constexpr PinSpec FreshInputs[] = {{"X", SoundPinType::Float}};
constexpr PinSpec FreshOutputs[] = {{"Y", SoundPinType::Float}};
constexpr PinSpec StaleInputs[] = {{"Old", SoundPinType::Float}};
constexpr Guid OtherPatchId{0x534e445041544348ull, 91};
constexpr Guid BrokenPatchId{0x534e445041544348ull, 92};

// 정규 문서 위 mutator다(배치는 노드마다 원점).
struct EditScene {
    explicit EditScene(SoundDocument& source) noexcept
        : document(source), layout(source.env.allocator), ids(EditIdSeed, EditPatchId),
          mutator(source.document, layout, source.env.registry, ids) {
        ready = source.ready &&
                nodegraph::CanonicalizeGraphDocument(source.document, nullptr, source.env.names,
                                                     source.env.allocator)
                    .IsOk();
        for (const nodegraph::Graph& graph : source.document.graphs) {
            nodegraph::GraphLayout placed(source.env.allocator);
            placed.graph = graph.id;
            for (const nodegraph::GraphNode& node : graph.nodes) {
                nodegraph::NodeLayout at(source.env.allocator);
                at.node = node.id;
                ready = ready && placed.nodes.TryPushBack(Move(at)).IsOk();
            }

            ready = ready && layout.graphs.TryPushBack(Move(placed)).IsOk();
        }

        ready = ready && mutator.Initialize().IsOk();
    }

    // from → to 형식 잇기를 적용하고 더한 간선 수다(실패면 그 오류).
    Result<uint32> Connect(Guid from, Guid to) noexcept {
        SoundToolsEnv& env = document.env;
        nodegraph::GraphCommandList list(env.allocator);
        auto added = ConnectSoundGraphFormats(mutator.View(), SoundMainGraphId, from, to,
                                              env.catalog, env.names, env.allocator, list);
        if (!added) {
            return Result<uint32>::Failure(added.Error());
        }

        if (added.Value() == 0) {
            return Result<uint32>::Success(0);
        }

        auto applied = mutator.Execute(EditSource, mutator.Revision(), list);
        return applied ? Result<uint32>::Success(added.Value())
                       : Result<uint32>::Failure(applied.Error());
    }

    // to의 입력 핀 toPin으로 들어오는 간선의 (출처 노드, 출처 핀)이 (from, fromPin)인가.
    bool Edge(Guid from, StringView fromPin, Guid to, StringView toPin) noexcept {
        SoundToolsEnv& env = document.env;
        for (const nodegraph::GraphEdge& edge : document.Graph(SoundMainGraphId).edges) {
            if (edge.toNode == to && edge.toPin == env.Intern(toPin)) {
                return edge.fromNode == from && edge.fromPin == env.Intern(fromPin);
            }
        }

        return false;
    }

    // to로 들어오는 간선 수다.
    uint32 EdgesInto(Guid to) noexcept {
        uint32 count = 0;
        for (const nodegraph::GraphEdge& edge : document.Graph(SoundMainGraphId).edges) {
            count += edge.toNode == to ? 1 : 0;
        }

        return count;
    }

    SoundDocument& document;
    nodegraph::GraphDocumentLayout layout;
    nodegraph::SeededGraphIdSource ids;
    nodegraph::GraphMutator mutator;
    bool ready = false;
};

} // namespace

// 7.1 Patch 출력 → Quad 출력 노드는 앞·옆 넷(Out 0·1·4·5 → Out 0·1·2·3), Stereo 출력 → Mono 출력은
// 왼쪽 하나다. 다시 부르면 같은 간선이라 더하지 않는다.
TEST(SoundGraphEdit_ConnectFormatsToOutput) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid surround = document.Add("Sound.Patch", CallRecord(env, 0, 8));
    const Guid stereo = document.Add("Sound.Patch", CallRecord(env, 0, 2));
    const Guid quad = document.Add("Sound.Output.Quad");
    EditScene scene(document);
    REQUIRE(scene.ready);
    auto added = scene.Connect(surround, quad);
    REQUIRE(added);
    CHECK(added.Value() == 4);
    CHECK(scene.Edge(surround, "Out 0", quad, "Out 0"));
    CHECK(scene.Edge(surround, "Out 1", quad, "Out 1"));
    CHECK(scene.Edge(surround, "Out 4", quad, "Out 2"));
    CHECK(scene.Edge(surround, "Out 5", quad, "Out 3"));
    auto again = scene.Connect(surround, quad);
    REQUIRE(again);
    CHECK(again.Value() == 0);

    // 받는 핀의 다른 간선은 바뀐다(UE 기본 — 기존 연결 바꾸기).
    auto replaced = scene.Connect(stereo, quad);
    REQUIRE(replaced);
    CHECK(replaced.Value() == 2);
    CHECK(scene.Edge(stereo, "Out 0", quad, "Out 0"));
    CHECK(scene.Edge(stereo, "Out 1", quad, "Out 1"));
    CHECK(scene.Edge(surround, "Out 4", quad, "Out 2"));
    CHECK(scene.EdgesInto(quad) == 4);
}

// 입력 형식 노드 → Patch 호출 입력: Mono → Stereo 호출은 왼쪽만, Stereo → Mono 출력은 왼쪽만이다.
TEST(SoundGraphEdit_ConnectFormatsToPatchInput) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid mono = document.Add("Sound.InputFormat.Mono");
    const Guid stereoCall = document.Add("Sound.Patch", CallRecord(env, 2, 2));
    const Guid output = document.Add("Sound.Output.Mono");
    EditScene scene(document);
    REQUIRE(scene.ready);
    auto added = scene.Connect(mono, stereoCall);
    REQUIRE(added);
    CHECK(added.Value() == 1);
    CHECK(scene.Edge(mono, "In 0", stereoCall, "In 0"));
    CHECK(scene.EdgesInto(stereoCall) == 1);
    auto down = scene.Connect(stereoCall, output);
    REQUIRE(down);
    CHECK(down.Value() == 1);
    CHECK(scene.Edge(stereoCall, "Out 0", output, "Out 0"));
}

// 형식 없음: 받는 쪽이 입력 형식 노드·보내는 쪽이 출력 노드·채널 수가 형식이 아님(3)·Patch가
// 아닌 노드는 InvalidArgument, 없는 노드·그래프는 NotFound다. 명령은 더하지 않는다.
TEST(SoundGraphEdit_ConnectFormatsRejects) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid format = document.Add("Sound.InputFormat.Stereo");
    const Guid three = document.Add("Sound.Patch", CallRecord(env, 3, 3));
    const Guid gain = document.Add("Sound.Gain");
    const Guid output = document.Add("Sound.Output.Stereo");
    EditScene scene(document);
    REQUIRE(scene.ready);
    nodegraph::GraphCommandList list(env.allocator);
    const auto connect = [&](Guid graph, Guid from, Guid to) noexcept {
        return ConnectSoundGraphFormats(scene.mutator.View(), graph, from, to, env.catalog,
                                        env.names, env.allocator, list)
            .Error();
    };

    CHECK(connect(SoundMainGraphId, format, format) == ErrorCode::InvalidArgument);
    CHECK(connect(SoundMainGraphId, output, output) == ErrorCode::InvalidArgument);
    CHECK(connect(SoundMainGraphId, three, output) == ErrorCode::InvalidArgument);
    CHECK(connect(SoundMainGraphId, format, three) == ErrorCode::InvalidArgument);
    CHECK(connect(SoundMainGraphId, gain, output) == ErrorCode::InvalidArgument);
    CHECK(connect(SoundMainGraphId, format, Guid{1, 1}) == ErrorCode::NotFound);
    CHECK(connect(Guid{1, 1}, format, output) == ErrorCode::NotFound);
    CHECK(list.Size() == 0);
}

// Refresh(f9b3): 낡은 사본(입력 Old)을 실제 interface(X → Y)로 바꾼다 — Old의 간선은 고아 핀으로
// 남는다. 다시 부르면 그대로다. 없는 Patch는 missing, interface 문제(입력 형식 둘)가 있는 Patch는
// skipped로 그대로 둔다.
TEST(SoundGraphEdit_RefreshPatchNodes) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundGraphPatchSources patches(env.allocator);
    SoundDocument patch(env);
    const Guid x = patch.AddInput("Sound.Input.Float", "X", 1.0f);
    const Guid y = patch.Add("Sound.ValueOutput.Float", OutputRecord(env, "Y"));
    patch.Connect(x, "Value", y, "Value");
    AddPatch(patches, EditPatchId, patch);
    SoundDocument broken(env);
    (void)broken.Add("Sound.InputFormat.Mono");
    (void)broken.Add("Sound.InputFormat.Stereo");
    AddPatch(patches, BrokenPatchId, broken);

    SoundDocument document(env);
    const Guid call = document.Add("Sound.Patch",
                                   CallRecordOf(env, EditPatchId, StaleInputs, 1, FreshOutputs, 1));
    const Guid source = document.AddInput("Sound.Input.Float", "F", 2.0f);
    document.Connect(source, "Value", call, "Old");
    const Guid missing = document.Add(
        "Sound.Patch", CallRecordOf(env, OtherPatchId, StaleInputs, 1, FreshOutputs, 1));
    const Guid skipped = document.Add(
        "Sound.Patch", CallRecordOf(env, BrokenPatchId, StaleInputs, 1, FreshOutputs, 1));
    EditScene scene(document);
    REQUIRE(scene.ready);
    const Array<uint8> missingBefore = [&]() noexcept {
        Array<uint8> bytes(env.allocator);
        (void)bytes.TryAppend(document.Find(missing)->properties.bytes.View());
        return bytes;
    }();

    nodegraph::GraphCommandList list(env.allocator);
    SoundPatchRefreshResult result;
    REQUIRE(RefreshSoundGraphPatchNodes(scene.mutator.View(), patches, env.catalog, env.names,
                                        env.objects, env.objects.OwnerAccess(), env.allocator, list,
                                        result));
    CHECK(result.updated == 1 && result.unchanged == 0);
    CHECK(result.missing == 1 && result.skipped == 1);
    REQUIRE(list.Size() == 1);
    REQUIRE(scene.mutator.Execute(EditSource, scene.mutator.Revision(), list));

    const Array<uint8> fresh = CallRecordOf(env, EditPatchId, FreshInputs, 1, FreshOutputs, 1);
    const nodegraph::GraphNode* refreshed = document.Find(call);
    REQUIRE(refreshed != nullptr);
    const Span<const uint8> bytes = refreshed->properties.bytes.View();
    bool same = bytes.Size() == fresh.Size();
    for (usize index = 0; same && index < bytes.Size(); ++index) {
        same = bytes[index] == fresh[index];
    }

    CHECK(same);
    bool retained = false;
    for (const nodegraph::RetainedPin& pin : refreshed->retainedPins) {
        retained = retained || pin.key == env.Intern("Old");
    }

    CHECK(retained);
    CHECK(scene.EdgesInto(call) == 1);
    const Span<const uint8> untouched = document.Find(missing)->properties.bytes.View();
    CHECK(untouched.Size() == missingBefore.Size());

    nodegraph::GraphCommandList again(env.allocator);
    REQUIRE(RefreshSoundGraphPatchNodes(scene.mutator.View(), patches, env.catalog, env.names,
                                        env.objects, env.objects.OwnerAccess(), env.allocator,
                                        again, result));
    CHECK(result.updated == 0 && result.unchanged == 1);
    CHECK(again.Size() == 0);
    (void)skipped;
}

namespace {

constexpr Guid ClipA{0x534e44434c495031ull, 11};
constexpr Guid ClipB{0x534e44434c495031ull, 12};
constexpr uint32 UnknownChannelCount = 3;

// Randomizer를 적용한다(실패면 그 오류).
Result<void> Randomize(EditScene& scene, const SoundRandomizerOptions& options,
                       SoundRandomizerResult& result) noexcept {
    SoundToolsEnv& env = scene.document.env;
    nodegraph::GraphCommandList list(env.allocator);
    if (auto made = ConfigureSoundGraphRandomizer(scene.mutator.View(), SoundMainGraphId, options,
                                                  env.names, env.objects, env.objects.OwnerAccess(),
                                                  scene.ids, env.allocator, list, result);
        !made) {
        return made;
    }

    auto applied = scene.mutator.Execute(EditSource, scene.mutator.Revision(), list);
    return applied ? Result<void>::Success() : Result<void>::Failure(applied.Error());
}

// 주 그래프에서 type인 노드(없으면 null)와 그 종류의 노드 수다.
const nodegraph::GraphNode* FindType(SoundDocument& document, StringView type,
                                     uint32* count = nullptr) noexcept {
    const nodegraph::GraphNode* found = nullptr;
    uint32 seen = 0;
    for (const nodegraph::GraphNode& node : document.Graph(SoundMainGraphId).nodes) {
        if (node.type == document.env.Intern(type)) {
            found = node.id != Guid{} ? &node : found;
            ++seen;
        }
    }

    if (count != nullptr) {
        *count = seen;
    }

    return found;
}

// node의 입력 pin 기본값 byte가 value의 Record와 같은가.
bool DefaultIs(SoundToolsEnv& env, const nodegraph::GraphNode& node, StringView pin,
               const SoundPinValue& value) noexcept {
    const Array<uint8> expected = env.Save(value);
    for (const nodegraph::PinValueEntry& entry : node.inputDefaults) {
        if (entry.pin != env.Intern(pin)) {
            continue;
        }

        const Span<const uint8> bytes = entry.value.bytes.View();
        bool same = bytes.Size() == expected.Size();
        for (usize index = 0; same && index < bytes.Size(); ++index) {
            same = bytes[index] == expected[index];
        }

        return same;
    }

    return false;
}

} // namespace

// Randomizer(f9b4): Mono·Stereo clip이면 Stereo Clip Player·출력, 반복(Loop 참), 노드 여섯·간선
// 일곱, 지금 노드는 빠진다. 만든 문서는 clip 표로 컴파일된다(Stereo 출력).
TEST(SoundGraphEdit_RandomizerLooping) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid old = document.Add("Sound.Gain");
    EditScene scene(document);
    REQUIRE(scene.ready);
    const SoundRandomizerClip clips[] = {{ClipA, 1}, {ClipB, 2}};
    SoundRandomizerOptions options;
    options.clips = Span<const SoundRandomizerClip>(clips);
    SoundRandomizerResult result;
    REQUIRE(Randomize(scene, options, result));
    CHECK(result.channels == 2 && !result.unknownChannels);
    CHECK(document.Find(old) == nullptr);
    CHECK(document.Graph(SoundMainGraphId).nodes.Size() == 6);
    CHECK(document.Graph(SoundMainGraphId).edges.Size() == 7);
    const nodegraph::GraphNode* player = FindType(document, "Sound.ClipPlayer.Stereo");
    const nodegraph::GraphNode* pitch = FindType(document, "Sound.Random.Float");
    REQUIRE(player != nullptr && pitch != nullptr);
    CHECK(FindType(document, "Sound.Output.Stereo") != nullptr);
    SoundPinValue loop(env.objects.ObjectAllocator());
    loop.boolValue = true;
    CHECK(DefaultIs(env, *player, "Loop", loop));
    SoundPinValue low(env.objects.ObjectAllocator());
    SoundPinValue high(env.objects.ObjectAllocator());
    low.floatValue = -3.0f;
    high.floatValue = 3.0f;
    CHECK(DefaultIs(env, *pitch, "Min", low) && DefaultIs(env, *pitch, "Max", high));

    const Guid table[] = {ClipA, ClipB};
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = document.Compile(diagnostics, Span<const Guid>(table));
    REQUIRE(compiled);
    CHECK(compiled.Value()->OutputFormat() == audio::ChannelLayout::Stereo);
}

// oneShot·모르는 채널 수(3): Mono로 만들고 unknownChannels, Clip Player On Finished → 출력 On
// Finished. pitch는 한도로 자르고 순서를 바로잡는다. clip이 없으면 OnPlay·Mono 출력만이다.
TEST(SoundGraphEdit_RandomizerOneShotAndEmpty) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    EditScene scene(document);
    REQUIRE(scene.ready);
    const SoundRandomizerClip clips[] = {{ClipA, UnknownChannelCount}};
    SoundRandomizerOptions options;
    options.oneShot = true;
    options.clips = Span<const SoundRandomizerClip>(clips);
    options.pitchMin = 50.0f;
    options.pitchMax = -50.0f;
    SoundRandomizerResult result;
    REQUIRE(Randomize(scene, options, result));
    CHECK(result.channels == 1 && result.unknownChannels);
    const nodegraph::GraphNode* player = FindType(document, "Sound.ClipPlayer.Mono");
    const nodegraph::GraphNode* output = FindType(document, "Sound.Output.Mono");
    const nodegraph::GraphNode* pitch = FindType(document, "Sound.Random.Float");
    REQUIRE(player != nullptr && output != nullptr && pitch != nullptr);
    CHECK(scene.Edge(player->id, "On Finished", output->id, "On Finished"));
    CHECK(player->inputDefaults.IsEmpty());
    SoundPinValue low(env.objects.ObjectAllocator());
    SoundPinValue high(env.objects.ObjectAllocator());
    low.floatValue = MinSoundRandomizerPitch;
    high.floatValue = MaxSoundRandomizerPitch;
    CHECK(DefaultIs(env, *pitch, "Min", low) && DefaultIs(env, *pitch, "Max", high));

    SoundRandomizerOptions empty;
    REQUIRE(Randomize(scene, empty, result));
    CHECK(result.channels == 1 && !result.unknownChannels);
    CHECK(document.Graph(SoundMainGraphId).nodes.Size() == 2);
    CHECK(document.Graph(SoundMainGraphId).edges.IsEmpty());
    CHECK(FindType(document, "Sound.OnPlay") != nullptr);
    CHECK(FindType(document, "Sound.Output.Mono") != nullptr);
    nodegraph::GraphCommandList list(env.allocator);
    CHECK(ConfigureSoundGraphRandomizer(scene.mutator.View(), Guid{1, 1}, empty, env.names,
                                        env.objects, env.objects.OwnerAccess(), scene.ids,
                                        env.allocator, list, result)
              .Error() == ErrorCode::NotFound);
}

} // namespace sound_graph_edit_tools_tests_file

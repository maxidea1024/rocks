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

// 입력 채널 inputs개·출력 채널 outputs개인 Patch 호출 노드 속성이다.
Array<uint8> CallRecord(SoundToolsEnv& env, uint32 inputs, uint32 outputs) noexcept {
    SoundPatchProperties properties(env.objects.ObjectAllocator());
    properties.patch = EditPatchId;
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

    append(InChannels, inputs, properties.inputs);
    append(OutChannels, outputs, properties.outputs);
    if (!ok) {
        platform::Fatal("Sound graph edit test call record was not built");
    }

    return env.Save(properties);
}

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

} // namespace sound_graph_edit_tools_tests_file

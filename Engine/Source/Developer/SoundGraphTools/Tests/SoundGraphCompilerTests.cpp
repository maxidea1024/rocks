#include "SoundGraphToolsTestEnv.h"

#include <NodeGraph/GraphReadView.h>
#include <SoundGraph/SoundGraphInstance.h>
#include <SoundGraph/SoundGraphProgramFormat.h>

// AU10f3 SoundGraph 문서 등록·컴파일 시험이다(Docs/Design/AudioSystem 3.57.17절): 종류 테이블
// 등록과 schema 판정, 문서 → 프로그램(빌더로 직접 만든 프로그램과 같은 출력), Reroute·Collapsed
// 평탄화, 자동 변환, 가지치기, 결정성, 문서 오류 진단.
namespace sound_graph_compiler_tests_file {

using namespace sound_graph_tools_test_env;

namespace {

constexpr Guid ClipAssetId{0x534e44434c495031ull, 1};
constexpr float VolumeDefault = 0.5f;
// 출력 비교에 쓰는 블록 수다(두 번째 블록에서 clip이 끝난다).
constexpr uint32 CompareBlocks = 2;

// 블록 CompareBlocks개의 mono 출력과 OnFinished frame이다.
struct RenderedOutput {
    float samples[CompareBlocks * SoundGraphBlockFrames] = {};
    uint32 finished = NoSoundSlot;
};

RenderedOutput Render(SharedPtr<const SoundGraphProgram> program, Allocator& allocator) noexcept {
    auto made = SoundGraphInstance::TryCreate(Move(program), SoundNodeEnvironment{}, allocator);
    if (!made) {
        platform::Fatal("Sound graph compiler test instance was not created");
    }

    RenderedOutput rendered;
    for (uint32 block = 0; block < CompareBlocks; ++block) {
        made.Value()->RenderBlock();
        for (uint32 frame = 0; frame < SoundGraphBlockFrames; ++frame) {
            rendered.samples[block * SoundGraphBlockFrames + frame] =
                made.Value()->Output(0)[frame];
        }

        rendered.finished = made.Value()->FinishedFrame();
    }

    return rendered;
}

bool SameOutput(const RenderedOutput& left, const RenderedOutput& right) noexcept {
    bool same = left.finished == right.finished;
    for (uint32 index = 0; index < CompareBlocks * SoundGraphBlockFrames; ++index) {
        same = same && left.samples[index] == right.samples[index];
    }

    return same;
}

// 빌더로 직접 만든 기준 프로그램: OnPlay → Clip Player(mono) → Gain(파라미터 Volume) → 출력.
SharedPtr<const SoundGraphProgram>
ReferenceProgram(Allocator& allocator, const SharedPtr<const SoundPcm>& clip) noexcept {
    SoundGraphBuilder builder(allocator);
    SoundNodeSettings mono;
    mono.ints[0] = 1;
    const uint32 player = builder.AddNode("Sound.ClipPlayer", mono).Value();
    const uint32 gain = builder.AddNode("Sound.Gain", {}).Value();
    SoundValue clipValue = SoundValue::Of(SoundPinType::Clip);
    clipValue.intValue = static_cast<int32>(builder.AddClip(clip).Value());
    const uint32 volume =
        builder.AddInput("Volume", SoundPinType::Float, SoundValue::Float(VolumeDefault)).Value();
    const bool ok = builder.ConnectInput(SoundGraphOnPlayInput, player, 0).IsOk() &&
                    builder.SetDefault(player, 2, clipValue).IsOk() &&
                    builder.Connect(player, 10, gain, 0).IsOk() &&
                    builder.ConnectInput(volume, gain, 1).IsOk() &&
                    builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                    builder.ConnectOutput(0, gain, 0).IsOk() &&
                    builder.ConnectFinished(player, 1).IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        platform::Fatal("Sound graph compiler reference program was not built");
    }

    return built.Value();
}

// 같은 그래프의 문서다. 노드 id를 돌려준다.
struct PlayerDocument {
    Guid onPlay;
    Guid player;
    Guid gain;
    Guid volume;
    Guid output;
};

PlayerDocument BuildPlayerDocument(SoundDocument& document) noexcept {
    PlayerDocument nodes;
    nodes.onPlay = document.Add("Sound.OnPlay");
    nodes.player = document.Add("Sound.ClipPlayer.Mono");
    nodes.gain = document.Add("Sound.Gain");
    nodes.volume = document.AddInput("Sound.Input.Float", "Volume", VolumeDefault);
    nodes.output = document.Add("Sound.Output.Mono");
    SoundPinValue clip(document.env.objects.ObjectAllocator());
    clip.clipAsset = AssetId{ClipAssetId};
    document.SetValue(nodes.player, "Clip", clip);
    document.Connect(nodes.onPlay, "On Play", nodes.player, "Play");
    document.Connect(nodes.player, "Out 0", nodes.gain, "In");
    document.Connect(nodes.volume, "Value", nodes.gain, "Gain");
    document.Connect(nodes.gain, "Out", nodes.output, "Out 0");
    document.Connect(nodes.player, "On Finished", nodes.output, "On Finished");
    return nodes;
}

bool HasRuntimeNode(const SoundGraphProgram& program, StringView id) noexcept {
    for (const SoundGraphNodeRecord& node : program.Nodes()) {
        if (node.type->id == id) {
            return true;
        }
    }

    return false;
}

} // namespace

// 등록: 종류 테이블 전체가 등록되고 핀은 런타임 설명과 같다(Audio·Trigger 입력은 값 숨김). schema는
// 같은 타입 연결, 변환 쌍 MakeWithConversion, 그 밖 거부(TypeMismatch)다.
TEST(SoundGraphTools_CatalogRegistersDocumentTypes) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    const Name domain = env.Intern(SoundGraphDomainName);
    for (const SoundDocumentNodeType& type : SoundDocumentNodeTypes()) {
        const Name name = env.Intern(type.type);
        CHECK(env.catalog.Find(name) == &type);
        CHECK(env.registry.FindNodeType(domain, name) != nullptr);
    }

    SoundDocument document(env);
    const Guid player = document.Add("Sound.ClipPlayer.Stereo");
    const Guid gain = document.Add("Sound.Gain");
    const Guid toInt = document.Add("Sound.Constant.Int");
    REQUIRE(document.ready);
    const nodegraph::Graph& graph = document.Graph(SoundMainGraphId);
    nodegraph::PinList pins(env.allocator);
    REQUIRE(env.registry.CollectPins(document.document, graph, *document.Find(player), pins));
    // 입력 여덟(Play·Stop·Clip·Start Time·Pitch Shift·Loop·Loop Start·Loop Duration), 출력 열(2판 —
    // 3.57.33절) + 채널 둘.
    CHECK(pins.Size() == 20);
    const nodegraph::PinDescriptor* play = pins.Find(env.Intern("Play"));
    const nodegraph::PinDescriptor* pitch = pins.Find(env.Intern("Pitch Shift"));
    const nodegraph::PinDescriptor* right = pins.Find(env.Intern("Out 1"));
    REQUIRE(play != nullptr && pitch != nullptr && right != nullptr);
    CHECK(play->valuePolicy == nodegraph::PinValuePolicy::Hidden);
    CHECK(pitch->valuePolicy == nodegraph::PinValuePolicy::Editable);
    CHECK(right->type == static_cast<nodegraph::PinTypeId>(SoundPinType::Audio));

    // schema 판정.
    nodegraph::GraphReadView view(document.document, env.registry);
    nodegraph::PinList gainPins(env.allocator);
    nodegraph::PinList intPins(env.allocator);
    REQUIRE(env.registry.CollectPins(document.document, graph, *document.Find(gain), gainPins));
    REQUIRE(env.registry.CollectPins(document.document, graph, *document.Find(toInt), intPins));
    nodegraph::ConnectQuery query;
    query.graph = &graph;
    query.from = nodegraph::PinRef{toInt, env.Intern("Value")};
    query.to = nodegraph::PinRef{gain, env.Intern("Gain")};
    query.fromPin = intPins.Find(query.from.pin);
    query.toPin = gainPins.Find(query.to.pin);
    const nodegraph::ConnectVerdict convert = env.catalog.Schema().CanConnect(view, query);
    CHECK(convert.action == nodegraph::ConnectAction::MakeWithConversion);
    CHECK(convert.conversionNodeType == env.Intern("Sound.Convert.IntToFloat"));
    // Trigger → Float는 변환이 없다.
    query.from = nodegraph::PinRef{player, env.Intern("On Play")};
    query.fromPin = pins.Find(query.from.pin);
    const nodegraph::ConnectVerdict deny = env.catalog.Schema().CanConnect(view, query);
    CHECK(deny.action == nodegraph::ConnectAction::Deny);
    CHECK(deny.reasonCode == static_cast<uint32>(SoundGraphDiagnosticCode::TypeMismatch));
    query.from = nodegraph::PinRef{player, env.Intern("Out 0")};
    query.fromPin = pins.Find(query.from.pin);
    query.to = nodegraph::PinRef{gain, env.Intern("In")};
    query.toPin = gainPins.Find(query.to.pin);
    CHECK(env.catalog.Schema().CanConnect(view, query).action == nodegraph::ConnectAction::Make);
    CHECK(SoundConvertNodeType(SoundPinType::Int, SoundPinType::Audio).IsEmpty());
    CHECK(!SoundConvertNodeType(SoundPinType::Audio, SoundPinType::Float).IsEmpty());
}

// 컴파일: 문서 프로그램은 빌더로 직접 만든 프로그램과 출력·OnFinished frame이 같고 파라미터
// 테이블이 같다. 같은 문서를 두 번 컴파일하면 같은 byte다. clip은 에셋마다 한 번 푼다.
TEST(SoundGraphTools_CompileMatchesBuilderProgram) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    const SharedPtr<const SoundPcm> clip = RampClip(env.allocator);
    const Guid clips[] = {ClipAssetId};
    SoundDocument document(env);
    (void)BuildPlayerDocument(document);
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = document.Compile(diagnostics, Span<const Guid>(clips));
    REQUIRE(compiled);
    CHECK(diagnostics.items.IsEmpty());
    // 컴파일 결과는 PCM 없는 clip 칸이라 바로 실행할 수 없다(byte → PCM으로 읽는다).
    CHECK(compiled.Value()->Clips().Size() == 1);
    CHECK(SoundGraphInstance::TryCreate(compiled.Value(), SoundNodeEnvironment{}, env.allocator)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(compiled.Value()->FindInput("Volume") != NoSoundSlot);
    CHECK(SameOutput(Render(Runnable(*compiled.Value(), clip, env.allocator), env.allocator),
                     Render(ReferenceProgram(env.allocator, clip), env.allocator)));

    auto again = document.Compile(diagnostics, Span<const Guid>(clips));
    REQUIRE(again);
    Array<uint8> first(env.allocator);
    Array<uint8> second(env.allocator);
    REQUIRE(WriteSoundGraphProgram(*compiled.Value(), first));
    REQUIRE(WriteSoundGraphProgram(*again.Value(), second));
    CHECK(first.Size() == second.Size() &&
          platform::MemoryCompare(first.Data(), second.Data(), first.Size()) == 0);
}

// Reroute: Gain 출력이 Reroute 둘을 지나 출력에 닿아도 같은 프로그램이다. 들어오는 간선이 없는
// Reroute에서 오는 입력은 연결 없음(기본값)이다.
TEST(SoundGraphTools_CompileFollowsReroutes) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    const SharedPtr<const SoundPcm> clip = RampClip(env.allocator);
    const Guid clips[] = {ClipAssetId};
    SoundDocument document(env);
    PlayerDocument nodes = BuildPlayerDocument(document);
    // Gain → 출력 간선을 Reroute 둘로 바꾼다.
    nodegraph::Graph& main = document.Graph(SoundMainGraphId);
    for (usize index = 0; index < main.edges.Size(); ++index) {
        if (main.edges[index].toNode == nodes.output &&
            main.edges[index].toPin == env.Intern("Out 0")) {
            REQUIRE(main.edges.TryRemoveAt(index));
            break;
        }
    }

    const Guid first = document.Add(nodegraph::RerouteNodeTypeName);
    const Guid second = document.Add(nodegraph::RerouteNodeTypeName, Array<uint8>(env.allocator));
    const Guid dangling = document.Add(nodegraph::RerouteNodeTypeName);
    document.Connect(nodes.gain, "Out", first, "In");
    document.Connect(first, "Out", second, "In");
    document.Connect(second, "Out", nodes.output, "Out 0");
    // Loop Start는 빈 Reroute에서 온다 — 기본값 그대로다.
    document.Connect(dangling, "Out", nodes.player, "Loop Start");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = document.Compile(diagnostics, Span<const Guid>(clips));
    REQUIRE(compiled);
    CHECK(SameOutput(Render(Runnable(*compiled.Value(), clip, env.allocator), env.allocator),
                     Render(ReferenceProgram(env.allocator, clip), env.allocator)));
}

// Collapsed: Gain을 하위 그래프로 접은 문서도 같은 출력이다(평탄화 공용 도우미).
TEST(SoundGraphTools_CompileFlattensCollapsedGraphs) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    const SharedPtr<const SoundPcm> clip = RampClip(env.allocator);
    const Guid clips[] = {ClipAssetId};
    SoundDocument document(env);
    const Guid onPlay = document.Add("Sound.OnPlay");
    const Guid player = document.Add("Sound.ClipPlayer.Mono");
    const Guid volume = document.AddInput("Sound.Input.Float", "Volume", VolumeDefault);
    const Guid output = document.Add("Sound.Output.Mono");
    SoundPinValue clipValue(env.objects.ObjectAllocator());
    clipValue.clipAsset = AssetId{ClipAssetId};
    document.SetValue(player, "Clip", clipValue);
    document.Connect(onPlay, "On Play", player, "Play");
    document.Connect(player, "On Finished", output, "On Finished");

    // 하위 그래프: Graph.Input(In0 Audio·In1 Float) → Gain → Graph.Output(Out0 Audio).
    const Guid subId{0x534e44535542475aull, 1};
    const Guid collapsed = document.Add(nodegraph::CollapsedNodeTypeName);
    nodegraph::Graph sub(env.allocator);
    sub.id = subId;
    sub.role = nodegraph::GraphRole::Collapsed;
    sub.ownerNode = collapsed;
    const auto boundary = [&](StringView key, StringView type) noexcept {
        nodegraph::GraphBoundaryPin pin;
        pin.key = env.Intern(key);
        pin.type = env.Intern(type);
        return pin;
    };

    REQUIRE(sub.inputs.TryPushBack(boundary("In0", "Audio")));
    REQUIRE(sub.inputs.TryPushBack(boundary("In1", "Float")));
    REQUIRE(sub.outputs.TryPushBack(boundary("Out0", "Audio")));
    REQUIRE(document.document.graphs.TryPushBack(Move(sub)));
    const Guid boundaryIn =
        document.AddTo(subId, nodegraph::GraphInputNodeTypeName, Array<uint8>(env.allocator),
                       nodegraph::BoundarySchemaVersion);
    const Guid boundaryOut =
        document.AddTo(subId, nodegraph::GraphOutputNodeTypeName, Array<uint8>(env.allocator),
                       nodegraph::BoundarySchemaVersion);
    const Guid gain = document.AddTo(subId, "Sound.Gain", Array<uint8>(env.allocator));
    document.ConnectIn(subId, boundaryIn, "In0", gain, "In");
    document.ConnectIn(subId, boundaryIn, "In1", gain, "Gain");
    document.ConnectIn(subId, gain, "Out", boundaryOut, "Out0");
    document.Connect(player, "Out 0", collapsed, "In0");
    document.Connect(volume, "Value", collapsed, "In1");
    document.Connect(collapsed, "Out0", output, "Out 0");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = document.Compile(diagnostics, Span<const Guid>(clips));
    REQUIRE(compiled);
    CHECK(diagnostics.items.IsEmpty());
    CHECK(SameOutput(Render(Runnable(*compiled.Value(), clip, env.allocator), env.allocator),
                     Render(ReferenceProgram(env.allocator, clip), env.allocator)));
}

// 자동 변환: Int 파라미터를 Float 입력(Gain)에 바로 이으면 변환 노드를 넣는다(UE 자동 변환 노드).
// 연결 없는 상수는 가지치기 Warning이고 프로그램에 없다.
TEST(SoundGraphTools_CompileInsertsConversionsAndPrunes) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    const Guid clips[] = {ClipAssetId};
    SoundDocument document(env);
    PlayerDocument nodes = BuildPlayerDocument(document);
    const Guid steps = document.AddInput("Sound.Input.Int", "Steps", 1.0f);
    // 속성 struct가 있는 종류는 속성 Record가 있어야 한다(GI13).
    const Guid unused = document.Add(
        "Sound.Constant.Bool", env.Save(SoundConstantProperties(env.objects.ObjectAllocator())));
    nodegraph::Graph& main = document.Graph(SoundMainGraphId);
    for (nodegraph::GraphEdge& edge : main.edges) {
        if (edge.toNode == nodes.gain && edge.toPin == env.Intern("Gain")) {
            edge.fromNode = steps;
        }
    }

    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = document.Compile(diagnostics, Span<const Guid>(clips));
    REQUIRE(compiled);
    CHECK(HasRuntimeNode(*compiled.Value(), SoundConvertRuntimeId));
    CHECK(!HasRuntimeNode(*compiled.Value(), "Sound.Constant.Bool"));
    CHECK(HasDiagnostic(diagnostics, SoundGraphDiagnosticCode::NodePruned,
                        nodegraph::GraphDiagnosticSeverity::Warning));
    REQUIRE(diagnostics.items.Size() == 1);
    CHECK(diagnostics.items[0].node == unused);
    // 쓰이지 않는 Volume 입력도 파라미터 테이블에 남는다(인터페이스).
    CHECK(compiled.Value()->FindInput("Volume") != NoSoundSlot);
}

// 연결하지 않은 출력 채널은 무음이고 진단이 없다(새 SoundGraph의 기본 노드 둘이 이 모양이다).
TEST(SoundGraphTools_CompileUnconnectedOutput) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    (void)document.Add("Sound.OnPlay");
    (void)document.Add("Sound.Output.Stereo");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = document.Compile(diagnostics, {});
    REQUIRE(compiled);
    CHECK(diagnostics.items.IsEmpty());
    CHECK(compiled.Value()->Nodes().IsEmpty());
    auto made =
        SoundGraphInstance::TryCreate(compiled.Value(), SoundNodeEnvironment{}, env.allocator);
    REQUIRE(made);
    made.Value()->RenderBlock();
    bool silent = true;
    for (uint32 frame = 0; frame < SoundGraphBlockFrames; ++frame) {
        silent = silent && made.Value()->Output(0)[frame] == 0.0f &&
                 made.Value()->Output(1)[frame] == 0.0f;
    }

    CHECK(silent && made.Value()->FinishedFrame() == NoSoundSlot);
}

// 문서 오류: 출력 없음·출력 둘·모르는 종류·버전 다름·타입 불일치·순환·입력 이름(빈·예약·중복)·
// 고아 핀 간선·풀 수 없는 clip·도메인이 다름은 InvalidArgument와 그 진단이다.
TEST(SoundGraphTools_CompileReportsDocumentErrors) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    const Guid clips[] = {ClipAssetId};
    const auto expect = [&](SoundDocument& document, SoundGraphDiagnosticCode code,
                            Span<const Guid> table) noexcept {
        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        auto compiled = document.Compile(diagnostics, table);
        return document.ready && !compiled && compiled.Error() == ErrorCode::InvalidArgument &&
               HasDiagnostic(diagnostics, code);
    };

    {
        SoundDocument document(env);
        (void)document.Add("Sound.OnPlay");
        CHECK(expect(document, SoundGraphDiagnosticCode::MissingOutput, Span<const Guid>(clips)));
    }

    {
        SoundDocument document(env);
        (void)BuildPlayerDocument(document);
        (void)document.Add("Sound.Output.Stereo");
        CHECK(expect(document, SoundGraphDiagnosticCode::DuplicateOutput, Span<const Guid>(clips)));
    }

    {
        SoundDocument document(env);
        (void)BuildPlayerDocument(document);
        (void)document.Add("Sound.NotANode");
        CHECK(expect(document, SoundGraphDiagnosticCode::UnknownNodeType, Span<const Guid>(clips)));
    }

    {
        SoundDocument document(env);
        PlayerDocument nodes = BuildPlayerDocument(document);
        const Guid other = document.Add("Sound.Gain");
        // Trigger → Float는 자동 변환이 없다.
        document.Connect(nodes.player, "On Finished", other, "Gain");
        document.Connect(other, "Out", nodes.output, "Out 0");
        nodegraph::Graph& main = document.Graph(SoundMainGraphId);
        for (usize index = 0; index < main.edges.Size(); ++index) {
            if (main.edges[index].toNode == nodes.output &&
                main.edges[index].fromNode == nodes.gain) {
                REQUIRE(main.edges.TryRemoveAt(index));
                break;
            }
        }

        CHECK(expect(document, SoundGraphDiagnosticCode::TypeMismatch, Span<const Guid>(clips)));
    }

    {
        SoundDocument document(env);
        PlayerDocument nodes = BuildPlayerDocument(document);
        const Guid first = document.Add("Sound.Gain");
        const Guid second = document.Add("Sound.Gain");
        document.Connect(first, "Out", second, "In");
        document.Connect(second, "Out", first, "In");
        document.Connect(second, "Out", nodes.gain, "In");
        nodegraph::Graph& main = document.Graph(SoundMainGraphId);
        for (usize index = 0; index < main.edges.Size(); ++index) {
            if (main.edges[index].toNode == nodes.gain &&
                main.edges[index].fromNode == nodes.player) {
                REQUIRE(main.edges.TryRemoveAt(index));
                break;
            }
        }

        CHECK(expect(document, SoundGraphDiagnosticCode::Cycle, Span<const Guid>(clips)));
    }

    {
        SoundDocument document(env);
        (void)BuildPlayerDocument(document);
        (void)document.AddInput("Sound.Input.Float", "Volume", 1.0f);
        CHECK(expect(document, SoundGraphDiagnosticCode::DuplicateInputName,
                     Span<const Guid>(clips)));
    }

    {
        SoundDocument document(env);
        (void)BuildPlayerDocument(document);
        (void)document.AddInput("Sound.Input.Bool", "OnPlay", 0.0f);
        CHECK(
            expect(document, SoundGraphDiagnosticCode::ReservedInputName, Span<const Guid>(clips)));
    }

    {
        SoundDocument document(env);
        (void)BuildPlayerDocument(document);
        (void)document.AddInput("Sound.Input.Trigger", "", 0.0f);
        CHECK(expect(document, SoundGraphDiagnosticCode::EmptyInputName, Span<const Guid>(clips)));
    }

    {
        // 버전 다름(서술 1보다 옛 0은 GI13 — 새 2는 이 빌드가 모르는 판).
        SoundDocument document(env);
        (void)BuildPlayerDocument(document);
        const Guid newer =
            document.AddTo(SoundMainGraphId, "Sound.Gain", Array<uint8>(env.allocator), 2);
        (void)newer;
        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        auto compiled = document.Compile(diagnostics, Span<const Guid>(clips));
        CHECK(!compiled && compiled.Error() == ErrorCode::InvalidArgument &&
              !diagnostics.items.IsEmpty());
    }

    {
        // 고아 핀 간선: 서술에 없는 입력 "Old"(고아 핀으로 보존)에 간선이 닿는다.
        SoundDocument document(env);
        PlayerDocument nodes = BuildPlayerDocument(document);
        nodegraph::RetainedPin retained(env.allocator);
        retained.key = env.Intern("Old");
        retained.direction = nodegraph::PinDirection::Input;
        retained.lastType = static_cast<uint32>(SoundPinType::Float);
        REQUIRE(document.Find(nodes.gain)->retainedPins.TryPushBack(Move(retained)));
        document.Connect(nodes.volume, "Value", nodes.gain, "Old");
        CHECK(expect(document, SoundGraphDiagnosticCode::RetainedPinConnected,
                     Span<const Guid>(clips)));
    }

    {
        SoundDocument document(env);
        (void)BuildPlayerDocument(document);
        CHECK(expect(document, SoundGraphDiagnosticCode::UnresolvedClip, Span<const Guid>{}));
    }

    {
        SoundDocument document(env);
        (void)BuildPlayerDocument(document);
        document.document.domain = env.Intern("Material");
        CHECK(expect(document, SoundGraphDiagnosticCode::WrongDomain, Span<const Guid>(clips)));
    }
}

} // namespace sound_graph_compiler_tests_file

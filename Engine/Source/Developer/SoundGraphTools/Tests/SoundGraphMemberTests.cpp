#include "SoundGraphMemberTestScene.h"

#include <Base/InitializerList.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraphTools/GraphText.h>
#include <SoundGraphTools/SoundGraphMemberEdits.h>
#include <SoundGraphTools/SoundGraphMembers.h>
#include <SoundGraphTools/SoundGraphPatchTools.h>

// SoundGraph 멤버 시험이다(Docs/Design/AudioSystem 3.60a.7절): 같은 입력 노드 합치기, 멤버 목록,
// 더하기·이름 바꾸기·지우기·복제·놓기 명령과 되돌리기.
namespace sound_graph_member_tests_file {

using namespace sound_graph_tools_test_env;
using namespace sound_graph_member_test_scene;

namespace {

constexpr float MemberLevel = 0.5f;

// Level → Gain 둘 → 섞어 출력하는 문서다. shared면 Level을 노드 둘로 둔다.
void BuildSharedLevel(SoundDocument& document, bool shared, float second = MemberLevel) noexcept {
    const Guid source = document.AddInput("Sound.Input.Float", "Source", 1.0f);
    const Guid convert = document.Add("Sound.Convert.FloatToAudio");
    const Guid left = document.Add("Sound.Gain");
    const Guid right = document.Add("Sound.Gain");
    const Guid output = document.Add("Sound.Output.Stereo");
    const Guid level = document.AddInput("Sound.Input.Float", "Level", MemberLevel);
    const Guid other = shared ? document.AddInput("Sound.Input.Float", "Level", second) : level;
    document.Connect(source, "Value", convert, "In");
    document.Connect(convert, "Out", left, "In");
    document.Connect(convert, "Out", right, "In");
    document.Connect(level, "Value", left, "Gain");
    document.Connect(other, "Value", right, "Gain");
    document.Connect(left, "Out", output, "Out 0");
    document.Connect(right, "Out", output, "Out 1");
}

bool SameProgram(const SoundGraphProgram& left, const SoundGraphProgram& right,
                 Allocator& allocator) noexcept {
    Array<uint8> first(allocator);
    Array<uint8> second(allocator);
    if (!WriteSoundGraphProgram(left, first) || !WriteSoundGraphProgram(right, second) ||
        first.Size() != second.Size()) {
        return false;
    }

    for (usize index = 0; index < first.Size(); ++index) {
        if (first[index] != second[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

// 같은 입력 노드 둘은 노드 하나로 만든 문서와 같은 프로그램이다. 기본값이 다르면 이름 겹침 오류다.
TEST(SoundGraphMembers_SharedInputsCompileAsOne) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument single(env);
    BuildSharedLevel(single, false);
    SoundDocument shared(env);
    BuildSharedLevel(shared, true);
    REQUIRE(single.ready && shared.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto expected = single.Compile(diagnostics, {});
    auto merged = shared.Compile(diagnostics, {});
    REQUIRE(expected && merged);
    CHECK(diagnostics.items.IsEmpty());
    CHECK(SameProgram(*expected.Value(), *merged.Value(), env.allocator));

    SoundDocument different(env);
    BuildSharedLevel(different, true, MemberLevel + 1.0f);
    CHECK(!different.Compile(diagnostics, {}));
    CHECK(HasDiagnostic(diagnostics, SoundGraphDiagnosticCode::DuplicateInputName));

    // 값 타입이 달라도 이름 겹침이다.
    SoundDocument mixed(env);
    BuildSharedLevel(mixed, false);
    const Guid count = mixed.AddInput("Sound.Input.Int", "Level", MemberLevel);
    const Guid result = mixed.Add("Sound.ValueOutput.Int", NamedOutput(env, "Result"));
    mixed.Connect(count, "Value", result, "Value");
    REQUIRE(mixed.ready);
    nodegraph::GraphDiagnosticList mixedDiagnostics(env.allocator);
    CHECK(!mixed.Compile(mixedDiagnostics, {}));
    CHECK(HasDiagnostic(mixedDiagnostics, SoundGraphDiagnosticCode::DuplicateInputName));
}

// 버전이나 상태가 다른 같은 이름의 입력은 컴파일러가 합치지 않으므로 목록에서도 멤버가 둘이다.
// 이름이 같은 멤버는 첫 노드의 문서 순서로 놓인다.
TEST(SoundGraphMembers_ListMatchesCompilerMerge) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid first = document.AddInput("Sound.Input.Float", "Level", 2.0f);
    const Guid second = document.AddInput("Sound.Input.Float", "Level", 1.0f);
    const Guid third = document.AddInput("Sound.Input.Float", "Level", 2.0f);
    document.Find(third)->enableState = nodegraph::NodeEnableState::Disabled;
    REQUIRE(document.ready);
    SoundGraphMemberList members(env.allocator);
    REQUIRE(CollectSoundGraphMembers(document.document, env.catalog, env.allocator, members));
    REQUIRE(members.members.Size() == 3);
    const Guid expected[] = {first, second, third};
    for (usize index = 0; index < 3; ++index) {
        const SoundGraphMember& member = members.members[index];
        CHECK(member.nodeCount == 1);
        CHECK(members.NodesOf(member)[0].node == expected[index]);
    }
}

// Patch의 같은 입력 노드 둘은 핀 하나다. 남는 노드는 id가 작은 것이다.
TEST(SoundGraphMembers_SharedInputsMakeOnePatchPin) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument patch(env);
    const Guid first = patch.AddInput("Sound.Input.Float", "Amount", MemberLevel);
    const Guid second = patch.AddInput("Sound.Input.Float", "Amount", MemberLevel);
    const Guid left = patch.Add("Sound.ValueOutput.Float", NamedOutput(env, "Left"));
    const Guid right = patch.Add("Sound.ValueOutput.Float", NamedOutput(env, "Right"));
    patch.Connect(first, "Value", left, "Value");
    patch.Connect(second, "Value", right, "Value");
    REQUIRE(patch.ready);
    Array<SoundPatchInterfacePin> pins(env.allocator);
    Array<SoundPatchInterfaceProblem> problems(env.allocator);
    REQUIRE(CollectSoundGraphPatchInterface(patch.document, env.catalog, env.names, env.allocator,
                                            pins, problems));
    CHECK(problems.IsEmpty());
    REQUIRE(pins.Size() == 3);
    CHECK(!pins[0].output && pins[0].name == "Amount" && pins[0].node == first);
    // 속성은 준 문서의 byte를 빌린다(합친 사본이 아니다).
    CHECK(pins[0].properties.Data() == patch.Find(first)->properties.bytes.View().Data());

    // 문서 순서가 달라도 남는 것은 id가 작은 노드다.
    nodegraph::Graph& graph = patch.Graph(SoundMainGraphId);
    nodegraph::GraphNode moved = Move(graph.nodes[0]);
    graph.nodes[0] = Move(graph.nodes[1]);
    graph.nodes[1] = Move(moved);
    REQUIRE(CollectSoundGraphPatchInterface(patch.document, env.catalog, env.names, env.allocator,
                                            pins, problems));
    CHECK(problems.IsEmpty() && pins.Size() == 3 && pins[0].node == first);

    // 기본값이 다르면 핀 이름 겹침이다.
    SoundDocument clash(env);
    const Guid level = clash.AddInput("Sound.Input.Float", "Amount", MemberLevel);
    const Guid other = clash.AddInput("Sound.Input.Float", "Amount", MemberLevel + 1.0f);
    REQUIRE(clash.ready);
    REQUIRE(CollectSoundGraphPatchInterface(clash.document, env.catalog, env.names, env.allocator,
                                            pins, problems));
    REQUIRE(problems.Size() == 2);
    CHECK(problems[0].code == SoundGraphDiagnosticCode::PatchPinNameClash);
    CHECK(problems[0].node == level);
    CHECK(problems[1].code == SoundGraphDiagnosticCode::PatchPinNameClash);
    CHECK(problems[1].node == other);
}

// 목록: 종류와 이름 순이고, 같은 입력·변수의 노드는 한 멤버, 값 출력은 노드마다 멤버다. 기본값이
// 다른 같은 이름은 따로다. 이름이 빈 노드는 들고, 읽을 수 없는 노드는 빠진다.
TEST(SoundGraphMembers_CollectGroupsNodes) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid level = document.AddInput("Sound.Input.Float", "Level", MemberLevel);
    (void)document.AddInput("Sound.Input.Float", "Level", MemberLevel);
    (void)document.AddInput("Sound.Input.Float", "Level", 2.0f);
    (void)document.AddInput("Sound.Input.Int", "Count", 1.0f);
    (void)document.AddInput("Sound.Input.Bool", "", 0.0f);
    const Guid result = document.Add("Sound.ValueOutput.Float", NamedOutput(env, "Result"));
    (void)document.Add("Sound.ValueOutput.Float", NamedOutput(env, "Result"));
    (void)document.Add("Sound.VariableGet.Float", NamedVariable(env, "Speed", 1.0f));
    (void)document.Add("Sound.VariableSet.Float", NamedVariable(env, "Speed", 1.0f));
    (void)document.Add("Sound.OnPlay");
    (void)document.Add("Sound.Output.Mono");
    Array<uint8> broken(env.allocator);
    REQUIRE(broken.TryPushBack(uint8{0xff}));
    (void)document.Add("Sound.Input.Time", broken);
    document.Connect(level, "Value", result, "Value");
    REQUIRE(document.ready);

    SoundGraphMemberList members(env.allocator);
    REQUIRE(CollectSoundGraphMembers(document.document, env.catalog, env.allocator, members));
    REQUIRE(members.members.Size() == 7);
    struct Expected {
        SoundGraphMemberKind kind;
        StringView name;
        SoundPinType type;
    };
    constexpr Expected Order[] = {{SoundGraphMemberKind::Input, "", SoundPinType::Bool},
                                  {SoundGraphMemberKind::Input, "Count", SoundPinType::Int},
                                  {SoundGraphMemberKind::Input, "Level", SoundPinType::Float},
                                  {SoundGraphMemberKind::Input, "Level", SoundPinType::Float},
                                  {SoundGraphMemberKind::Output, "Result", SoundPinType::Float},
                                  {SoundGraphMemberKind::Output, "Result", SoundPinType::Float},
                                  {SoundGraphMemberKind::Variable, "Speed", SoundPinType::Float}};
    uint32 nodes = 0;
    uint32 levels = 0;
    bool connected = false;
    for (usize index = 0; index < members.members.Size(); ++index) {
        const SoundGraphMember& member = members.members[index];
        CHECK(member.kind == Order[index].kind);
        CHECK(member.name.View() == Order[index].name);
        CHECK(member.type == Order[index].type);
        nodes += member.nodeCount;
        levels += member.name.View() == "Level" && member.nodeCount == 2 ? 1 : 0;
        for (const SoundGraphMemberNode& node : members.NodesOf(member)) {
            CHECK(node.graph == SoundMainGraphId);
            CHECK(node.connected == (node.node == level || node.node == result));
            connected = connected || node.connected;
        }
    }

    CHECK(nodes == 9);
    CHECK(levels == 1);
    CHECK(connected);
    CHECK(members.members[6].nodeCount == 2);
}

// 접은 하위 그래프 안의 같은 입력도 한 입력이고 한 멤버다.
TEST(SoundGraphMembers_SharedInputInCollapsedGraph) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid subId{0x534e444d454d5355ull, 1};
    const Guid outer = document.AddInput("Sound.Input.Float", "Level", MemberLevel);
    const Guid convert = document.Add("Sound.Convert.FloatToAudio");
    const Guid output = document.Add("Sound.Output.Mono");
    const Guid collapsed = document.Add(nodegraph::CollapsedNodeTypeName);
    nodegraph::Graph sub(env.allocator);
    sub.id = subId;
    sub.role = nodegraph::GraphRole::Collapsed;
    sub.ownerNode = collapsed;
    const auto boundary = [&](StringView key) noexcept {
        nodegraph::GraphBoundaryPin pin;
        pin.key = env.Intern(key);
        pin.type = env.Intern("Audio");
        return pin;
    };
    REQUIRE(sub.inputs.TryPushBack(boundary("In0")));
    REQUIRE(sub.outputs.TryPushBack(boundary("Out0")));
    REQUIRE(document.document.graphs.TryPushBack(Move(sub)));
    const Array<uint8> none(env.allocator);
    const Guid subIn = document.AddTo(subId, nodegraph::GraphInputNodeTypeName, none,
                                      nodegraph::BoundarySchemaVersion);
    const Guid subOut = document.AddTo(subId, nodegraph::GraphOutputNodeTypeName, none,
                                       nodegraph::BoundarySchemaVersion);
    const Guid gain = document.AddTo(subId, "Sound.Gain", none);
    const Guid inner =
        document.AddTo(subId, "Sound.Input.Float", document.Find(outer)->properties.bytes);
    document.ConnectIn(subId, subIn, "In0", gain, "In");
    document.ConnectIn(subId, inner, "Value", gain, "Gain");
    document.ConnectIn(subId, gain, "Out", subOut, "Out0");
    document.Connect(outer, "Value", convert, "In");
    document.Connect(convert, "Out", collapsed, "In0");
    document.Connect(collapsed, "Out0", output, "Out 0");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    CHECK(document.Compile(diagnostics, {}));
    CHECK(diagnostics.items.IsEmpty());

    SoundGraphMemberList members(env.allocator);
    REQUIRE(CollectSoundGraphMembers(document.document, env.catalog, env.allocator, members));
    REQUIRE(members.members.Size() == 1);
    REQUIRE(members.members[0].nodeCount == 2);
    const Span<const SoundGraphMemberNode> nodes = members.NodesOf(members.members[0]);
    CHECK(nodes[0].graph != nodes[1].graph);
    CHECK(nodes[0].connected && nodes[1].connected);

    // 지우기는 그래프마다 명령 하나다.
    nodegraph::GraphCommandList list(env.allocator);
    REQUIRE(RemoveSoundGraphMember(nodes, env.allocator, list));
    CHECK(list.Size() == 2);
}

// 더하기: 구역마다 Float 노드 하나다. 이름이 겹치지 않고, 변수는 이미 있는 변수에 잇지 않는다.
// 되돌리면 사라진다.
TEST(SoundGraphMembers_AddMakesNewMember) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    (void)document.AddInput("Sound.Input.Int", "input", 1.0f);
    (void)document.Add("Sound.VariableGet.Float", NamedVariable(env, "Variable", 1.0f));
    MemberScene scene(document);
    REQUIRE(scene.ready);
    constexpr SoundGraphMemberKind Kinds[] = {
        SoundGraphMemberKind::Input, SoundGraphMemberKind::Output, SoundGraphMemberKind::Variable};
    constexpr StringView Names[] = {"Input_1", "Output", "Variable_1"};
    for (usize index = 0; index < 3; ++index) {
        Guid created{};
        CHECK(scene.Run([&](const SoundGraphMemberEditContext& context,
                            nodegraph::GraphCommandList& list) noexcept {
            auto added = AddSoundGraphMember(context, Kinds[index], scene.Spot(), scene.ids, list);
            created = added ? added.Value() : Guid{};
            return added.IsOk();
        }));
        const SoundGraphMember* member = scene.Find(Kinds[index], Names[index]);
        REQUIRE(member != nullptr);
        CHECK(member->type == SoundPinType::Float && member->nodeCount == 1);
        CHECK(scene.members.NodesOf(*member)[0].node == created);
    }

    REQUIRE(scene.Undo());
    CHECK(scene.Find(SoundGraphMemberKind::Variable, "Variable_1") == nullptr);
}

// 이름 바꾸기: 멤버의 노드가 모두 바뀌고 한 멤버로 남는다. 되돌리기 한 번에 돌아온다. 같은 이름은
// 명령이 없다. 대소문자만 바꿔도 된다. 받지 않는 이름은 저마다 사유가 있다.
TEST(SoundGraphMembers_Rename) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    BuildSharedLevel(document, true);
    const Guid result = document.Add("Sound.ValueOutput.Float", NamedOutput(env, "Result"));
    const Guid speed = document.Add("Sound.VariableGet.Float", NamedVariable(env, "Speed", 1.0f));
    document.Connect(speed, "Value", result, "Value");
    MemberScene scene(document);
    REQUIRE(scene.ready);
    constexpr SoundGraphMemberKind Input = SoundGraphMemberKind::Input;
    SoundGraphMemberNameReject reject = SoundGraphMemberNameReject::None;
    CHECK(scene.Rename(Input, "Level", "Volume", reject));
    const SoundGraphMember* renamed = scene.Find(Input, "Volume");
    REQUIRE(renamed != nullptr);
    CHECK(renamed->nodeCount == 2);
    CHECK(scene.Find(Input, "Level") == nullptr);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    CHECK(document.Compile(diagnostics, {}));
    REQUIRE(scene.Undo());
    CHECK(scene.Find(Input, "Level") != nullptr);

    CHECK(scene.Rename(Input, "Level", "Level", reject));
    CHECK(scene.commands == 0);
    CHECK(scene.Rename(Input, "Level", "LEVEL", reject));
    CHECK(scene.Find(Input, "LEVEL") != nullptr);

    CHECK(!scene.Rename(Input, "LEVEL", "", reject));
    CHECK(reject == SoundGraphMemberNameReject::Empty);
    CHECK(!scene.Rename(Input, "LEVEL", "result", reject));
    CHECK(reject == SoundGraphMemberNameReject::Taken);
    StringBuilder<> longName(env.allocator);
    for (usize index = 0; index <= MaxSoundGraphMemberNameBytes; ++index) {
        REQUIRE(longName.TryAppend("a"));
    }

    CHECK(!scene.Rename(Input, "LEVEL", longName.View(), reject));
    CHECK(reject == SoundGraphMemberNameReject::TooLong);
    CHECK(!scene.Rename(Input, "LEVEL", "in 0", reject, true));
    CHECK(reject == SoundGraphMemberNameReject::Reserved);
    // 채널 핀 이름은 Patch에서만 막는다. 변수는 입력과 같은 이름을 쓸 수 있다.
    CHECK(scene.Rename(Input, "LEVEL", "In 0", reject));
    CHECK(scene.Rename(SoundGraphMemberKind::Variable, "Speed", "In 0", reject, true));
}

// 지우기는 멤버의 노드와 간선을 모두 지운다. 복제는 값이 같은 새 이름의 노드 하나다.
TEST(SoundGraphMembers_RemoveAndDuplicate) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    BuildSharedLevel(document, true);
    MemberScene scene(document);
    REQUIRE(scene.ready);
    constexpr SoundGraphMemberKind Input = SoundGraphMemberKind::Input;
    const SoundGraphMember* level = scene.Find(Input, "Level");
    REQUIRE(level != nullptr);
    CHECK(scene.Run([&](const SoundGraphMemberEditContext& context,
                        nodegraph::GraphCommandList& list) noexcept {
        return DuplicateSoundGraphMember(context, scene.members.NodesOf(*level)[0], scene.Spot(),
                                         scene.ids, list)
            .IsOk();
    }));
    const SoundGraphMember* copy = scene.Find(Input, "Level_1");
    REQUIRE(copy != nullptr);
    CHECK(copy->nodeCount == 1);
    const nodegraph::GraphNode* node = document.Find(scene.members.NodesOf(*copy)[0].node);
    REQUIRE(node != nullptr);
    auto reader =
        nodegraph::NodePropertyReader::Open(env.allocator, node->properties.bytes.View(),
                                            GeneratedType<SoundGraphInputProperties>::Schema());
    REQUIRE(reader);
    CHECK(reader.Value().ReadFloat("floatValue", 0.0f).Value() == MemberLevel);
    REQUIRE(scene.Undo());
    CHECK(scene.Find(Input, "Level_1") == nullptr);

    const usize nodes = document.Graph(SoundMainGraphId).nodes.Size();
    const usize edges = document.Graph(SoundMainGraphId).edges.Size();
    level = scene.Find(Input, "Level");
    REQUIRE(level != nullptr);
    CHECK(scene.Run([&](const SoundGraphMemberEditContext& context,
                        nodegraph::GraphCommandList& list) noexcept {
        return RemoveSoundGraphMember(scene.members.NodesOf(*level), context.allocator, list)
            .IsOk();
    }));
    CHECK(document.Graph(SoundMainGraphId).nodes.Size() == nodes - 2);
    CHECK(document.Graph(SoundMainGraphId).edges.Size() == edges - 2);
    CHECK(scene.Find(Input, "Level") == nullptr);
    REQUIRE(scene.Undo());
    CHECK(document.Graph(SoundMainGraphId).edges.Size() == edges);
}

// 놓기: 입력은 같은 멤버의 노드가 늘고, 핀에 놓으면 이어진다. 맞지 않는 핀이면 노드만 생긴다.
// 변수는 role의 노드다. 값 출력은 받지 않는다.
TEST(SoundGraphMembers_Place) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    (void)document.AddInput("Sound.Input.Float", "Level", MemberLevel);
    const Guid gain = document.Add("Sound.Gain");
    const Guid player = document.Add("Sound.ClipPlayer.Mono");
    (void)document.Add("Sound.ValueOutput.Float", NamedOutput(env, "Result"));
    (void)document.Add("Sound.VariableGet.Float", NamedVariable(env, "Speed", 1.0f));
    MemberScene scene(document);
    REQUIRE(scene.ready);
    const auto place = [&](SoundGraphMemberKind kind, StringView name, SoundDocumentRole role,
                           Guid pinNode, StringView pin, Guid& created) noexcept {
        const SoundGraphMember* member = scene.Find(kind, name);
        SoundGraphMemberSpot spot = scene.Spot();
        if (pinNode != Guid{}) {
            spot.pin = nodegraph::GraphMenuPin{nodegraph::PinRef{pinNode, env.Intern(pin)},
                                               nodegraph::PinDirection::Input};
        }

        return member != nullptr && scene.Run([&](const SoundGraphMemberEditContext& context,
                                                  nodegraph::GraphCommandList& list) noexcept {
            auto placed = PlaceSoundGraphMember(context, scene.members.NodesOf(*member)[0], role,
                                                spot, scene.ids, list);
            created = placed ? placed.Value() : Guid{};
            return placed.IsOk();
        });
    };
    const auto edgesFrom = [&](Guid node) noexcept {
        uint32 count = 0;
        for (const nodegraph::GraphEdge& edge : document.Graph(SoundMainGraphId).edges) {
            count += edge.fromNode == node ? 1 : 0;
        }

        return count;
    };
    constexpr SoundGraphMemberKind Input = SoundGraphMemberKind::Input;
    constexpr SoundGraphMemberKind Variable = SoundGraphMemberKind::Variable;
    Guid created{};
    CHECK(place(Input, "Level", SoundDocumentRole::Input, gain, "Gain", created));
    CHECK(edgesFrom(created) == 1);
    CHECK(scene.Find(Input, "Level")->nodeCount == 2);
    // Float는 Trigger 핀에 이을 수 없다.
    CHECK(place(Input, "Level", SoundDocumentRole::Input, player, "Play", created));
    CHECK(created != Guid{} && edgesFrom(created) == 0);
    CHECK(scene.Find(Input, "Level")->nodeCount == 3);
    REQUIRE(scene.Undo());
    CHECK(scene.Find(Input, "Level")->nodeCount == 2);

    constexpr SoundDocumentRole Roles[] = {SoundDocumentRole::VariableGet,
                                           SoundDocumentRole::VariableSet,
                                           SoundDocumentRole::VariableGetDelayed};
    for (const SoundDocumentRole role : Roles) {
        CHECK(place(Variable, "Speed", role, Guid{}, "", created));
        const nodegraph::GraphNode* node = document.Find(created);
        REQUIRE(node != nullptr);
        CHECK(env.catalog.Find(node->type)->role == role);
    }

    CHECK(scene.Find(Variable, "Speed")->nodeCount == 4);
    CHECK(!place(SoundGraphMemberKind::Output, "Result", SoundDocumentRole::ValueOutput, Guid{}, "",
                 created));
    CHECK(!place(Variable, "Speed", SoundDocumentRole::Input, Guid{}, "", created));
}

// 붙여넣기: 문서에 같은 이름이 있으면 값 출력은 늘, 입력과 변수는 속성이 다를 때만 새 이름을
// 받는다. 조각 안의 한 멤버는 한 이름을 나눠 갖는다. 겹치지 않는 이름은 그대로다.
TEST(SoundGraphMembers_PreparePaste) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    (void)document.AddInput("Sound.Input.Float", "Level", MemberLevel);
    (void)document.Add("Sound.ValueOutput.Float", NamedOutput(env, "Result"));
    (void)document.Add("Sound.VariableGet.Float", NamedVariable(env, "Speed", 1.0f));
    MemberScene scene(document);
    REQUIRE(scene.ready);

    SoundDocument source(env);
    const Guid nodes[] = {source.AddInput("Sound.Input.Float", "Level", MemberLevel),
                          source.AddInput("Sound.Input.Float", "Level", MemberLevel + 1.0f),
                          source.AddInput("Sound.Input.Float", "Level", MemberLevel + 1.0f),
                          source.Add("Sound.ValueOutput.Float", NamedOutput(env, "result")),
                          source.Add("Sound.VariableGet.Float", NamedVariable(env, "Speed", 1.0f)),
                          source.Add("Sound.VariableSet.Float", NamedVariable(env, "Speed", 2.0f)),
                          source.Add("Sound.VariableGet.Float", NamedVariable(env, "Speed", 2.0f)),
                          source.AddInput("Sound.Input.Float", "Other", MemberLevel),
                          source.AddInput("Sound.Input.Float", "In 0", MemberLevel)};
    REQUIRE(source.ready);
    const auto prepare = [&](nodegraph::GraphFragment& fragment, bool patch) noexcept {
        for (const Guid id : nodes) {
            const nodegraph::GraphNode* node = source.Find(id);
            if (node == nullptr ||
                !scene.Prepare(Span<const nodegraph::GraphNode>(node, 1), fragment, patch)) {
                return false;
            }
        }

        return true;
    };
    const auto nameAt = [&](const nodegraph::GraphFragment& fragment, usize at) noexcept {
        String name(env.allocator);
        const nodegraph::GraphNode& node = fragment.nodes[at].node;
        const SoundDocumentNodeType* type = env.catalog.Find(node.type);
        const TypeSchema* schema = type->role == SoundDocumentRole::Input
                                       ? &GeneratedType<SoundGraphInputProperties>::Schema()
                                   : type->role == SoundDocumentRole::ValueOutput
                                       ? &GeneratedType<SoundGraphOutputProperties>::Schema()
                                       : &GeneratedType<SoundVariableProperties>::Schema();
        auto reader = nodegraph::NodePropertyReader::Open(env.allocator,
                                                          node.properties.bytes.View(), *schema);
        if (reader) {
            auto text = reader.Value().ReadText("name");
            CHECK(text && name.TryAssign(text.Value()));
        }

        return name;
    };

    // 조각을 한 번에 넘긴다.
    Array<nodegraph::GraphNode> all(env.allocator);
    for (const Guid id : nodes) {
        const nodegraph::GraphNode* node = source.Find(id);
        REQUIRE(node != nullptr);
        nodegraph::GraphNode copy(env.allocator);
        copy.id = node->id;
        copy.type = node->type;
        copy.typeSchemaVersion = node->typeSchemaVersion;
        REQUIRE(copy.properties.bytes.TryAppend(node->properties.bytes.View()) &&
                all.TryPushBack(Move(copy)));
    }

    nodegraph::GraphFragment fragment(env.allocator);
    REQUIRE(scene.Prepare(all.View(), fragment));
    const StringView expected[] = {"Level",   "Level_1", "Level_1", "result_1", "Speed",
                                   "Speed_1", "Speed_1", "Other",   "In 0"};
    for (usize at = 0; at < 9; ++at) {
        CHECK(nameAt(fragment, at).View() == expected[at]);
    }

    // 값은 그대로이고 한 멤버의 노드는 byte가 같다.
    CHECK(fragment.nodes[1].node.properties.bytes.Size() ==
          fragment.nodes[2].node.properties.bytes.Size());
    auto reader = nodegraph::NodePropertyReader::Open(
        env.allocator, fragment.nodes[1].node.properties.bytes.View(),
        GeneratedType<SoundGraphInputProperties>::Schema());
    REQUIRE(reader);
    CHECK(reader.Value().ReadFloat("floatValue", 0.0f).Value() == MemberLevel + 1.0f);

    // Patch에서는 채널 핀 이름도 바꾼다.
    nodegraph::GraphFragment patched(env.allocator);
    REQUIRE(prepare(patched, true));
    CHECK(nameAt(patched, 8).View() == "In 0_1");
}

// 붙이는 Set: 그 변수의 Set이 문서나 조각의 앞에 있으면 간선과 함께 뺀다. Get은 남는다. 이름을 새로
// 받은 변수의 Set은 남는다.
TEST(SoundGraphMembers_PastedSettersStayUnique) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    (void)document.Add("Sound.VariableSet.Float", NamedVariable(env, "Speed", 1.0f));
    (void)document.Add("Sound.VariableGet.Float", NamedVariable(env, "Free", 1.0f));
    MemberScene scene(document);
    REQUIRE(scene.ready);

    SoundDocument source(env);
    const auto add = [&](StringView type, StringView name, float value) noexcept {
        return source.Add(type, NamedVariable(env, name, value));
    };
    const Guid get = add("Sound.VariableGet.Float", "Speed", 1.0f);
    const Guid extra = add("Sound.VariableSet.Float", "Speed", 1.0f);
    const Guid renamed = add("Sound.VariableSet.Float", "Speed", 2.0f);
    const Guid free = add("Sound.VariableSet.Float", "Free", 1.0f);
    const Guid freeAgain = add("Sound.VariableSet.Float", "Free", 1.0f);
    source.Connect(get, "Value", extra, "Value");
    source.Connect(get, "Value", free, "Value");
    REQUIRE(source.ready);
    nodegraph::GraphFragment fragment(env.allocator);
    REQUIRE(fragment.edges.TryAppend(source.Graph(SoundMainGraphId).edges.View()));
    REQUIRE(scene.Prepare(source.Graph(SoundMainGraphId).nodes.View(), fragment));
    CHECK(scene.removedSetters == 2);
    REQUIRE(fragment.nodes.Size() == 3);
    CHECK(fragment.nodes[0].node.id == get && fragment.nodes[1].node.id == renamed &&
          fragment.nodes[2].node.id == free);
    REQUIRE(fragment.edges.Size() == 1);
    CHECK(fragment.edges[0].toNode == free);
    for (const nodegraph::GraphFragmentNode& node : fragment.nodes) {
        CHECK(node.node.id != freeAgain);
    }

    // 남는 Set만 붙이면 조각이 빈다. 바깥으로 이은 간선도 함께 빠진다.
    const nodegraph::GraphNode* setter = source.Find(extra);
    REQUIRE(setter != nullptr);
    nodegraph::GraphFragment only(env.allocator);
    nodegraph::GraphEdge outside;
    outside.fromNode = get;
    outside.fromPin = env.Intern(SoundVariableValuePinName);
    outside.toNode = extra;
    outside.toPin = env.Intern(SoundVariableValuePinName);
    REQUIRE(only.externalEdges.TryPushBack(outside));
    REQUIRE(scene.Prepare(Span<const nodegraph::GraphNode>(setter, 1), only));
    CHECK(scene.removedSetters == 1);
    CHECK(only.nodes.IsEmpty() && only.externalEdges.IsEmpty());
}

// 접힌 노드를 복제하면 그 그래프 안의 멤버도 같은 규칙을 따른다(NodeGraph 10.2절): 고른 노드와 안쪽
// 노드가 한 이름 공간이고, 남는 Set은 안쪽 간선과 함께 빠진다.
TEST(SoundGraphMembers_PastedSubgraphMembers) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    (void)document.AddInput("Sound.Input.Float", "Level", MemberLevel);
    (void)document.Add("Sound.ValueOutput.Float", NamedOutput(env, "Result"));
    (void)document.Add("Sound.VariableSet.Float", NamedVariable(env, "Speed", 1.0f));
    MemberScene scene(document);
    REQUIRE(scene.ready);

    SoundDocument source(env);
    const Guid outerInput = source.AddInput("Sound.Input.Float", "Level", MemberLevel + 1.0f);
    const Guid outerOutput = source.Add("Sound.ValueOutput.Float", NamedOutput(env, "Result"));
    const Guid innerInput = source.AddInput("Sound.Input.Float", "Level", MemberLevel + 1.0f);
    const Guid innerOutput = source.Add("Sound.ValueOutput.Float", NamedOutput(env, "Result"));
    const Guid innerGet = source.Add("Sound.VariableGet.Float", NamedVariable(env, "Speed", 1.0f));
    const Guid innerSet = source.Add("Sound.VariableSet.Float", NamedVariable(env, "Speed", 1.0f));
    // 처음 값이 달라 새 이름을 받는 변수다. 그 Set은 남는다.
    const Guid otherGet = source.Add("Sound.VariableGet.Float", NamedVariable(env, "Speed", 2.0f));
    const Guid otherSet = source.Add("Sound.VariableSet.Float", NamedVariable(env, "Speed", 2.0f));
    source.Connect(innerGet, "Value", innerSet, "Value");
    REQUIRE(source.ready);

    nodegraph::GraphFragment fragment(env.allocator);
    auto graph = fragment.graphs.TryEmplaceBack(env.allocator);
    REQUIRE(graph);
    REQUIRE(graph.Value()->edges.TryAppend(source.Graph(SoundMainGraphId).edges.View()));
    const auto copy = [&](Guid id, Array<nodegraph::GraphFragmentNode>& out) noexcept {
        const nodegraph::GraphNode* node = source.Find(id);
        auto added = out.TryEmplaceBack(env.allocator);
        if (node == nullptr || !added) {
            return false;
        }

        nodegraph::GraphNode& to = added.Value()->node;
        to.id = node->id;
        to.type = node->type;
        to.typeSchemaVersion = node->typeSchemaVersion;
        return to.properties.bytes.TryAppend(node->properties.bytes.View()).IsOk();
    };

    for (const Guid id : {outerInput, outerOutput}) {
        REQUIRE(copy(id, fragment.nodes));
    }

    for (const Guid id : {innerInput, innerOutput, innerGet, innerSet, otherGet, otherSet}) {
        REQUIRE(copy(id, graph.Value()->nodes));
    }

    REQUIRE(scene.Prepare(Span<const nodegraph::GraphNode>(), fragment));
    CHECK(scene.removedSetters == 1);
    const nodegraph::GraphFragmentGraph& inner = fragment.graphs[0];
    REQUIRE(fragment.nodes.Size() == 2 && inner.nodes.Size() == 5);
    CHECK(inner.nodes[2].node.id == innerGet);
    CHECK(inner.edges.IsEmpty());
    const auto nameOf = [&](const nodegraph::GraphFragmentNode& entry,
                            const TypeSchema& schema) noexcept {
        String name(env.allocator);
        auto reader = nodegraph::NodePropertyReader::Open(
            env.allocator, entry.node.properties.bytes.View(), schema);
        if (reader) {
            auto text = reader.Value().ReadText("name");
            CHECK(text && name.TryAssign(text.Value()));
        }

        return name;
    };

    // 바깥과 안쪽의 같은 입력은 한 멤버로 남고, 값 출력은 서로도 겹치지 않는다.
    const TypeSchema& input = GeneratedType<SoundGraphInputProperties>::Schema();
    const TypeSchema& output = GeneratedType<SoundGraphOutputProperties>::Schema();
    CHECK(nameOf(fragment.nodes[0], input).View() == StringView("Level_1"));
    CHECK(nameOf(inner.nodes[0], input).View() == StringView("Level_1"));
    CHECK(nameOf(fragment.nodes[1], output).View() == StringView("Result_1"));
    CHECK(nameOf(inner.nodes[1], output).View() == StringView("Result_2"));
    const TypeSchema& variable = GeneratedType<SoundVariableProperties>::Schema();
    CHECK(nameOf(inner.nodes[2], variable).View() == StringView("Speed"));
    CHECK(nameOf(inner.nodes[3], variable).View() == StringView("Speed_1"));
    CHECK(nameOf(inner.nodes[4], variable).View() == StringView("Speed_1"));
}

} // namespace sound_graph_member_tests_file

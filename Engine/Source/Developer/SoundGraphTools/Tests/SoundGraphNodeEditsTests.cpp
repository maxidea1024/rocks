#include "SoundGraphMemberTestScene.h"

#include <Base/InitializerList.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <SoundGraphTools/SoundGraphEditTools.h>
#include <SoundGraphTools/SoundGraphNodeEdits.h>
#include <SoundGraphTools/SoundGraphPatchTools.h>

// Details의 노드 속성 편집 시험이다(Docs/Design/AudioSystem 3.60a.9절): 멤버의 노드를 함께
// 고치기, 이름 규칙, 타입 바꾸기, Patch 고르기.
namespace sound_graph_node_edits_tests_file {

using namespace sound_graph_tools_test_env;
using namespace sound_graph_member_test_scene;

namespace {

constexpr float NodeEditLevel = 0.5f;
constexpr float NodeEditOther = 0.25f;
constexpr Guid NodeEditSubGraph{0x534e444544495453ull, 1};
constexpr Guid NodeEditPatchId{0x534e444544495453ull, 2};
constexpr Guid NodeEditOtherPatchId{0x534e444544495453ull, 3};
constexpr Guid NodeEditBrokenPatchId{0x534e444544495453ull, 4};
constexpr Guid NodeEditMissingPatchId{0x534e444544495453ull, 5};

Array<uint8> NamedInput(SoundToolsEnv& env, StringView name, float value) noexcept {
    SoundGraphInputProperties properties(env.objects.ObjectAllocator());
    if (!properties.name.TryAssign(name)) {
        platform::Fatal("Sound graph node edit test input was not named");
    }

    properties.floatValue = value;
    return env.Save(properties);
}

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    bool same = left.Size() == right.Size();
    for (usize index = 0; same && index < left.Size(); ++index) {
        same = left[index] == right[index];
    }

    return same;
}

// node에 properties를 쓰는 편집 하나를 멤버 규칙과 함께 실행한다. Details가 하는 순서와 같다.
bool RunEdit(MemberScene& scene, Span<const SoundNodePropertyEdit> edits,
             SoundGraphMemberNameReject& reject, bool patch = false) noexcept {
    return scene.Run(
        [&](const SoundGraphMemberEditContext& context,
            nodegraph::GraphCommandList& list) noexcept {
            nodegraph::GraphCommandList after(context.allocator);
            if (!ShareSoundGraphMemberEdits(context, SoundMainGraphId, edits, after, reject)) {
                return false;
            }

            for (const SoundNodePropertyEdit& edit : edits) {
                if (!list.SetNodeProperties(SoundMainGraphId, edit.node, edit.properties)) {
                    return false;
                }
            }

            return list.Append(after).IsOk();
        },
        patch);
}

bool RunEdit(MemberScene& scene, Guid node, const Array<uint8>& properties,
             SoundGraphMemberNameReject& reject, bool patch = false) noexcept {
    const SoundNodePropertyEdit edits[] = {{.node = node, .properties = properties.View()}};
    return RunEdit(scene, edits, reject, patch);
}

// 접은 하위 그래프를 경계 노드 둘과 함께 더한다. 다른 노드는 부른 쪽이 넣는다.
bool AddSubGraph(SoundDocument& document) noexcept {
    nodegraph::Graph sub(document.env.allocator);
    sub.id = NodeEditSubGraph;
    sub.role = nodegraph::GraphRole::Collapsed;
    sub.ownerNode = document.Add(nodegraph::CollapsedNodeTypeName);
    if (!document.document.graphs.TryPushBack(Move(sub))) {
        return false;
    }

    const Array<uint8> none(document.env.allocator);
    (void)document.AddTo(NodeEditSubGraph, nodegraph::GraphInputNodeTypeName, none,
                         nodegraph::BoundarySchemaVersion);
    (void)document.AddTo(NodeEditSubGraph, nodegraph::GraphOutputNodeTypeName, none,
                         nodegraph::BoundarySchemaVersion);
    return document.ready;
}

} // namespace

// 필드가 Guid이던 때의 Record와 AssetId인 지금의 Record는 byte가 같다. 옛 문서가 그대로 읽힌다.
TEST(SoundGraphNodeEdits_AssetFieldsKeepTheRecord) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundGraphInputProperties properties(env.objects.ObjectAllocator());
    REQUIRE(properties.name.TryAssign("Clip"));
    properties.clipAsset = AssetId{NodeEditPatchId};
    nodegraph::NodePropertyWriter writer(env.allocator,
                                         GeneratedType<SoundGraphInputProperties>::Schema());
    REQUIRE(writer.WriteText("name", "Clip"));
    REQUIRE(writer.WriteGuid("clipAsset", NodeEditPatchId));
    auto written = writer.Finish();
    REQUIRE(written);

    const Array<uint8> saved = env.Save(properties);
    const Span<const uint8> records[] = {written.Value().View(), saved.View()};
    for (const Span<const uint8> record : records) {
        auto reader = nodegraph::NodePropertyReader::Open(
            env.allocator, record, GeneratedType<SoundGraphInputProperties>::Schema());
        REQUIRE(reader);
        auto clip = reader.Value().ReadGuid("clipAsset", Guid{});
        REQUIRE(clip);
        CHECK(clip.Value() == NodeEditPatchId);
    }

    SoundGraphInputProperties loaded(env.objects.ObjectAllocator());
    auto lease = env.objects.Types().AcquireValueType(
        GeneratedType<SoundGraphInputProperties>::Id(), TypeKind::Struct);
    REQUIRE(lease);
    REQUIRE(LoadStructRecord(env.allocator, env.objects, env.objects.OwnerAccess(),
                             written.Value().View(), lease.Value(), &loaded));
    CHECK(loaded.clipAsset.value == NodeEditPatchId);
}

// 멤버의 노드 하나를 고치면 하위 그래프까지 나머지 노드가 함께 바뀐다. 값이 다른 같은 이름의
// 입력과 다른 멤버는 그대로다. 되돌리기는 하나다.
TEST(SoundGraphNodeEdits_ShareWithMember) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid first = document.AddInput("Sound.Input.Float", "Level", NodeEditLevel);
    const Guid second = document.AddInput("Sound.Input.Float", "Level", NodeEditLevel);
    const Guid apart = document.AddInput("Sound.Input.Float", "Level", NodeEditOther);
    const Guid other = document.AddInput("Sound.Input.Float", "Other", NodeEditLevel);
    const Guid getter =
        document.Add("Sound.VariableGet.Float", NamedVariable(env, "Speed", NodeEditLevel));
    const Guid setter =
        document.Add("Sound.VariableSet.Float", NamedVariable(env, "Speed", NodeEditLevel));
    const Guid gain = document.Add("Sound.Gain");
    REQUIRE(AddSubGraph(document));
    const Guid inner = document.AddTo(NodeEditSubGraph, "Sound.Input.Float",
                                      document.Find(first)->properties.bytes);
    MemberScene scene(document);
    REQUIRE(scene.ready);
    const auto properties = [&](Guid node) noexcept {
        return document.Find(node)->properties.bytes.View();
    };
    const auto innerProperties = [&]() noexcept {
        for (const nodegraph::GraphNode& node : document.Graph(NodeEditSubGraph).nodes) {
            if (node.id == inner) {
                return node.properties.bytes.View();
            }
        }

        return Span<const uint8>();
    };

    const Array<uint8> before = NamedInput(env, "Level", NodeEditLevel);
    const Array<uint8> after = NamedInput(env, "Volume", NodeEditOther);
    SoundGraphMemberNameReject reject = SoundGraphMemberNameReject::None;
    CHECK(RunEdit(scene, first, after, reject));
    CHECK(reject == SoundGraphMemberNameReject::None);
    CHECK(SameBytes(properties(first), after.View()));
    CHECK(SameBytes(properties(second), after.View()));
    CHECK(SameBytes(innerProperties(), after.View()));
    CHECK(SameBytes(properties(apart), NamedInput(env, "Level", NodeEditOther).View()));
    CHECK(SameBytes(properties(other), NamedInput(env, "Other", NodeEditLevel).View()));
    const SoundGraphMember* renamed = scene.Find(SoundGraphMemberKind::Input, "Volume");
    REQUIRE(renamed != nullptr);
    CHECK(renamed->nodeCount == 3);

    REQUIRE(scene.Undo());
    CHECK(SameBytes(properties(first), before.View()));
    CHECK(SameBytes(properties(second), before.View()));
    CHECK(SameBytes(innerProperties(), before.View()));

    // 값만 바꿔도 같다. 이름은 다시 보지 않는다(이미 겹친 이름도 값은 고칠 수 있다).
    const Array<uint8> louder = NamedInput(env, "Level", 1.0f);
    CHECK(RunEdit(scene, first, louder, reject));
    CHECK(SameBytes(properties(second), louder.View()));

    // 같은 멤버를 모두 고르고 고치면 더할 명령이 없다.
    const SoundNodePropertyEdit both[] = {{.node = first, .properties = before.View()},
                                          {.node = second, .properties = before.View()}};
    CHECK(RunEdit(scene, both, reject));
    CHECK(scene.commands == 3);

    // 변수는 종류가 다른 노드(Get·Set)가 함께 바뀐다.
    const Array<uint8> speed = NamedVariable(env, "Speed", NodeEditOther);
    CHECK(RunEdit(scene, getter, speed, reject));
    CHECK(SameBytes(properties(setter), speed.View()));

    // 멤버가 아닌 노드는 그대로 지난다.
    const Array<uint8> none(env.allocator);
    CHECK(RunEdit(scene, gain, none, reject));
    CHECK(scene.commands == 1);
}

// 받지 않는 이름은 저마다 사유가 있고 명령이 없다. 한 편집의 두 멤버가 같은 이름이 되어도 막는다.
TEST(SoundGraphNodeEdits_RejectNames) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid level = document.AddInput("Sound.Input.Float", "Level", NodeEditLevel);
    const Guid other = document.AddInput("Sound.Input.Float", "Other", NodeEditLevel);
    const Guid result = document.Add("Sound.ValueOutput.Float", NamedOutput(env, "Result"));
    const Guid speed = document.Add("Sound.VariableGet.Float", NamedVariable(env, "Speed", 0.0f));
    MemberScene scene(document);
    REQUIRE(scene.ready);
    char tooLong[MaxSoundGraphMemberNameBytes + 1];
    for (char& letter : tooLong) {
        letter = 'a';
    }

    struct Rejected {
        StringView name;
        SoundGraphMemberNameReject reject;
        bool patch = false;
    };
    const Rejected cases[] = {
        {"", SoundGraphMemberNameReject::Empty},
        {StringView(tooLong, sizeof(tooLong)), SoundGraphMemberNameReject::TooLong},
        {"other", SoundGraphMemberNameReject::Taken},
        {"Result", SoundGraphMemberNameReject::Taken},
        {"in 0", SoundGraphMemberNameReject::Reserved, true}};
    SoundGraphMemberNameReject reject = SoundGraphMemberNameReject::None;
    for (const Rejected& each : cases) {
        CHECK(
            !RunEdit(scene, level, NamedInput(env, each.name, NodeEditLevel), reject, each.patch));
        CHECK(reject == each.reject);
        CHECK(scene.Find(SoundGraphMemberKind::Input, "Level") != nullptr);
    }

    // 변수는 이름 공간이 다르다. 채널 핀 이름은 Patch에서만 막는다.
    CHECK(RunEdit(scene, speed, NamedVariable(env, "Level", 0.0f), reject));
    CHECK(RunEdit(scene, level, NamedInput(env, "In 0", NodeEditLevel), reject));
    REQUIRE(scene.Undo());

    const Array<uint8> input = NamedInput(env, "Same", NodeEditLevel);
    const Array<uint8> output = NamedOutput(env, "same");
    const SoundNodePropertyEdit clash[] = {{.node = other, .properties = input.View()},
                                           {.node = result, .properties = output.View()}};
    CHECK(!RunEdit(scene, clash, reject));
    CHECK(reject == SoundGraphMemberNameReject::Taken);
}

// 멤버가 될 수 있는 모든 타입으로 바꾼다: id, 자리, 설명, 상태, 이름이 남고 간선과 기본값은
// 사라진다. 이름 때문에 새 진단이 생기지 않는다. 되돌리기 하나로 간선까지 돌아온다.
TEST(SoundGraphNodeEdits_ChangeType) {
    struct Case {
        SoundGraphMemberKind kind;
        StringView type;
    };
    constexpr Case Cases[] = {{SoundGraphMemberKind::Input, "Sound.Input.Float"},
                              {SoundGraphMemberKind::Output, "Sound.ValueOutput.Float"},
                              {SoundGraphMemberKind::Variable, "Sound.VariableGet.Float"}};
    constexpr Vec2 Placed{320.0f, 160.0f};
    for (const bool patch : {false, true}) {
        for (const Case& each : Cases) {
            SoundToolsEnv env;
            REQUIRE(env.ready);
            SoundDocument document(env);
            const Array<uint8> properties = each.kind == SoundGraphMemberKind::Input
                                                ? NamedInput(env, "Own", NodeEditLevel)
                                            : each.kind == SoundGraphMemberKind::Output
                                                ? NamedOutput(env, "Own")
                                                : NamedVariable(env, "Own", NodeEditLevel);
            const Guid node = document.Add(each.type, properties);
            const Guid gain = document.Add("Sound.Gain");
            const Guid source = document.AddInput("Sound.Input.Float", "Source", 1.0f);
            if (each.kind == SoundGraphMemberKind::Output) {
                document.Connect(source, "Value", node, "Value");
            } else {
                document.Connect(node, "Value", gain, "Gain");
            }

            MemberScene scene(document);
            REQUIRE(scene.ready);
            for (nodegraph::NodeLayout& placed : scene.layout.graphs[0].nodes) {
                if (placed.node == node) {
                    placed.position = Placed;
                    REQUIRE(placed.bubble.TryAssign("Note"));
                }
            }

            Array<SoundPinType> types(env.allocator);
            REQUIRE(CollectSoundGraphMemberTypes(each.kind, patch, types));
            CHECK(types.Size() > 1);
            for (const SoundPinType type : types) {
                const SoundGraphMember* member = scene.Find(each.kind, "Own");
                REQUIRE(member != nullptr);
                CHECK(scene.Run(
                    [&](const SoundGraphMemberEditContext& context,
                        nodegraph::GraphCommandList& list) noexcept {
                        return ChangeSoundGraphMemberType(context, scene.members.NodesOf(*member),
                                                          type, scene.layout, list)
                            .IsOk();
                    },
                    patch));
                if (type == SoundPinType::Float) {
                    CHECK(scene.commands == 0);
                    continue;
                }

                CHECK(scene.commands == 2);
                const SoundGraphMember* changed = scene.Find(each.kind, "Own");
                REQUIRE(changed != nullptr);
                CHECK(changed->type == type && changed->nodeCount == 1);
                const SoundGraphMemberNode& moved = scene.members.NodesOf(*changed)[0];
                CHECK(moved.node == node && !moved.connected);
                bool placed = false;
                for (const nodegraph::NodeLayout& at : scene.layout.graphs[0].nodes) {
                    placed = placed || (at.node == node && at.position == Placed &&
                                        at.bubble.View() == "Note");
                }

                CHECK(placed);
                REQUIRE(scene.Undo());
                const SoundGraphMember* restored = scene.Find(each.kind, "Own");
                REQUIRE(restored != nullptr);
                CHECK(restored->type == SoundPinType::Float);
                CHECK(scene.members.NodesOf(*restored)[0].connected);
                CHECK(SameBytes(document.Find(node)->properties.bytes.View(), properties.View()));
            }
        }
    }
}

// 변수의 노드는 모두 저마다의 종류로 바뀌어 한 멤버로 남는다. Patch에서만 쓰는 타입은 원본
// 그래프에서 받지 않는다.
TEST(SoundGraphNodeEdits_ChangeTypeOfEveryNode) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    constexpr StringView Nodes[] = {"Sound.VariableGet.Float", "Sound.VariableSet.Float",
                                    "Sound.VariableGetDelayed.Float"};
    for (const StringView node : Nodes) {
        (void)document.Add(node, NamedVariable(env, "Speed", NodeEditLevel));
    }

    (void)document.AddInput("Sound.Input.Float", "Level", NodeEditLevel);
    MemberScene scene(document);
    REQUIRE(scene.ready);
    const auto change = [&](SoundGraphMemberKind kind, StringView name, SoundPinType type,
                            bool patch) noexcept {
        const SoundGraphMember* member = scene.Find(kind, name);
        return member != nullptr &&
               scene.Run(
                   [&](const SoundGraphMemberEditContext& context,
                       nodegraph::GraphCommandList& list) noexcept {
                       return ChangeSoundGraphMemberType(context, scene.members.NodesOf(*member),
                                                         type, scene.layout, list)
                           .IsOk();
                   },
                   patch);
    };
    CHECK(change(SoundGraphMemberKind::Variable, "Speed", SoundPinType::IntArray, false));
    const SoundGraphMember* speed = scene.Find(SoundGraphMemberKind::Variable, "Speed");
    REQUIRE(speed != nullptr);
    CHECK(speed->type == SoundPinType::IntArray && speed->nodeCount == 3);

    CHECK(!change(SoundGraphMemberKind::Input, "Level", SoundPinType::Audio, false));
    CHECK(change(SoundGraphMemberKind::Input, "Level", SoundPinType::Audio, true));
}

// Patch 고르기: 핀 사본이 새 Patch의 것이 되고 같은 핀의 간선은 남는다. 비우면 핀이 없고 간선은
// 고아 핀으로 남는다. 없는 Patch, 문제가 있는 Patch, Patch가 아닌 노드는 오류다.
TEST(SoundGraphNodeEdits_ChangePatch) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundGraphPatchSources patches(env.allocator);
    const auto addPatch = [&](Guid id, SoundDocument& patch) noexcept {
        return patch.ready &&
               nodegraph::CanonicalizeGraphDocument(patch.document, nullptr, env.names,
                                                    env.allocator)
                   .IsOk() &&
               patches.Add(id, "Patch", patch.document).IsOk();
    };
    SoundDocument first(env);
    (void)first.AddInput("Sound.Input.Float", "Shared", NodeEditLevel);
    (void)first.AddInput("Sound.Input.Float", "Gone", NodeEditLevel);
    REQUIRE(addPatch(NodeEditPatchId, first));
    SoundDocument second(env);
    (void)second.AddInput("Sound.Input.Float", "Shared", NodeEditOther);
    (void)second.Add("Sound.ValueOutput.Float", NamedOutput(env, "Level"));
    REQUIRE(addPatch(NodeEditOtherPatchId, second));
    SoundDocument broken(env);
    (void)broken.Add("Sound.InputFormat.Mono");
    (void)broken.Add("Sound.InputFormat.Stereo");
    REQUIRE(addPatch(NodeEditBrokenPatchId, broken));

    SoundDocument document(env);
    SoundPatchProperties empty(env.objects.ObjectAllocator());
    const Guid call = document.Add("Sound.Patch", env.Save(empty));
    const Guid source = document.AddInput("Sound.Input.Float", "Source", 1.0f);
    MemberScene scene(document);
    REQUIRE(scene.ready);
    ErrorCode error = ErrorCode::None;
    const auto choose = [&](Guid node, Guid patch) noexcept {
        error = ErrorCode::None;
        return scene.Run([&](const SoundGraphMemberEditContext& context,
                             nodegraph::GraphCommandList& list) noexcept {
            auto properties =
                ChangeSoundGraphPatch(context, SoundMainGraphId, node, patch, patches, list);
            error = properties ? ErrorCode::None : properties.Error();
            return properties &&
                   list.SetNodeProperties(SoundMainGraphId, node, properties.Value().View()).IsOk();
        });
    };
    const auto pins = [&]() noexcept {
        nodegraph::PinList listed(env.allocator);
        const nodegraph::GraphReadView view = scene.mutator.View();
        const nodegraph::Graph* graph = view.FindGraph(SoundMainGraphId);
        return graph != nullptr && view.CollectPins(*graph, *document.Find(call), listed)
                   ? listed.Size()
                   : usize{0};
    };
    const auto connect = [&](StringView pin) noexcept {
        return scene.Run(
            [&](const SoundGraphMemberEditContext&, nodegraph::GraphCommandList& list) noexcept {
                nodegraph::GraphEdge edge;
                edge.fromNode = source;
                edge.fromPin = env.Intern("Value");
                edge.toNode = call;
                edge.toPin = env.Intern(pin);
                return list.Connect(SoundMainGraphId, edge).IsOk();
            });
    };

    CHECK(choose(call, NodeEditPatchId));
    CHECK(pins() == 2);
    REQUIRE(connect("Shared"));
    REQUIRE(connect("Gone"));

    CHECK(choose(call, NodeEditOtherPatchId));
    CHECK(pins() == 2);
    Guid called{};
    REQUIRE(ReadSoundPatchNode(*document.Find(call), env.catalog, env.allocator, called));
    CHECK(called == NodeEditOtherPatchId);
    CHECK(document.Graph(SoundMainGraphId).edges.Size() == 2);
    REQUIRE(document.Find(call)->retainedPins.Size() == 1);
    CHECK(document.Find(call)->retainedPins[0].key == env.Intern("Gone"));

    // 고른 것은 Refresh가 할 일이 없는 상태다.
    nodegraph::GraphCommandList list(env.allocator);
    SoundPatchRefreshResult refreshed;
    REQUIRE(RefreshSoundGraphPatchNodes(scene.mutator.View(), patches, env.catalog, env.names,
                                        env.objects, env.objects.OwnerAccess(), env.allocator, list,
                                        refreshed));
    CHECK(refreshed.unchanged == 1 && refreshed.updated == 0);

    CHECK(choose(call, Guid{}));
    CHECK(pins() == 0);
    CHECK(document.Find(call)->retainedPins.Size() == 2);
    REQUIRE(scene.Undo());
    CHECK(pins() == 2);

    CHECK(!choose(call, NodeEditMissingPatchId));
    CHECK(error == ErrorCode::NotFound);
    CHECK(!choose(call, NodeEditBrokenPatchId));
    CHECK(error == ErrorCode::InvalidArgument);
    CHECK(!choose(source, NodeEditPatchId));
    CHECK(error == ErrorCode::NotFound);
}

} // namespace sound_graph_node_edits_tests_file

#include "AnimationGraphEditTestScene.h"
#include "AnimationMachineDocumentScene.h"

#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/AnimationProgramLimits.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SharedPtr.h>
#include <NodeGraph/GraphNodeName.h>
#include <NodeGraph/NodePropertyReader.h>

// 화면에서 노드의 이름을 고치는 규칙의 시험이다(Docs/Design/AnimationGraph 16.3절).
namespace animation_node_rename_tests {

using namespace animation_graph_tools_test;
using nodegraph::NodeNameIssue;

struct TextField {
    StringView name;
    StringView value;
};

// 글 속성 몇 개만 적은 Record다.
Array<uint8> WithText(ToolsEnv& env, StringView type, Span<const TextField> fields) noexcept {
    const AnimationNodeType* found = env.documentNodes.Catalog().Find(env.N(type));
    if (found == nullptr || found->properties == nullptr) {
        platform::Fatal("Animation rename test node type has no properties");
    }

    nodegraph::NodePropertyWriter writer(env.Memory(), found->properties());
    for (const TextField& field : fields) {
        CHECK(writer.WriteText(field.name, field.value));
    }

    auto bytes = writer.Finish();
    if (!bytes) {
        platform::Fatal("Animation rename test properties were not written");
    }

    return Move(bytes.Value());
}

struct RenameScene {
    explicit RenameScene(ToolsEnv& environment) noexcept : env(environment), document(environment) {
    }

    Guid Named(Guid graph, StringView type, StringView name) noexcept {
        const TextField fields[] = {{"name", name}};
        return document.AddTo(graph, type, WithText(env, type, fields));
    }

    Guid Reads(Guid graph, StringView type, StringView machine, StringView state) noexcept {
        const TextField fields[] = {{"machine", machine}, {"state", state}};
        return document.AddTo(graph, type, WithText(env, type, fields));
    }

    bool TextIs(Guid node, StringView field, StringView expected) noexcept {
        const nodegraph::GraphNode& found = document.Node(node);
        const AnimationNodeType* type = env.documentNodes.Catalog().Find(found.type);
        auto reader =
            OpenAnimationNodeProperties(*type, found.properties.bytes.View(), env.Memory());
        if (!reader) {
            return false;
        }

        auto text = reader.Value().ReadText(field);
        return text && text.Value() == expected;
    }

    // 문서를 다 만든 뒤에 부른다.
    bool Open() noexcept {
        auto made = SharedPtr<EditScene>::TryMake(env.Memory(), document);
        if (!made) {
            return false;
        }

        edit = made.Value();
        return edit->ready;
    }

    Guid GraphOf(Guid node) const noexcept {
        for (const nodegraph::Graph& graph : document.document.graphs) {
            for (const nodegraph::GraphNode& each : graph.nodes) {
                if (each.id == node) {
                    return graph.id;
                }
            }
        }

        return Guid{};
    }

    NodeNameIssue Check(Guid node, StringView name, nodegraph::GraphCommandList& out) noexcept {
        const nodegraph::GraphReadView view(document.document, env.documentNodes.Registry());
        auto check =
            nodegraph::BuildGraphNodeRename(view, GraphOf(node), node, name, env.Memory(), out);
        CHECK(check);
        return check ? check.Value().issue : NodeNameIssue::Empty;
    }

    // 문제가 issue이고 고치는 명령이 없는지다.
    bool Refuses(Guid node, StringView name, NodeNameIssue issue) noexcept {
        nodegraph::GraphCommandList list(env.Memory());
        return Check(node, name, list) == issue && list.Size() == 0;
    }

    bool Accepts(Guid node, StringView name) noexcept {
        nodegraph::GraphCommandList list(env.Memory());
        return Check(node, name, list) == NodeNameIssue::None && list.Size() != 0;
    }

    // 고치고 되돌리는 것까지 본다. inside는 고친 문서를 확인한다.
    template <class Inside>
    void Rename(Guid node, StringView name, Inside&& inside) noexcept {
        nodegraph::GraphCommandList list(env.Memory());
        REQUIRE(Check(node, name, list) == NodeNameIssue::None);
        auto patch = edit->mutator.Execute(TestSource, edit->mutator.Revision(), list);
        REQUIRE(patch);
        CHECK(TextIs(node, "name", name));
        inside();
        REQUIRE(edit->mutator.Undo(TestSource, patch.Value()));
    }

    ToolsEnv& env;
    TwoStateDocument document;
    SharedPtr<EditScene> edit;
};

// 고칠 수 있는 종류다. 나머지에는 이름이 없거나 서명이라 다른 곳에서 고친다.
TEST(AnimationNodeRename_NamesThatCanBeEdited) {
    ToolsEnv env;
    REQUIRE(env.ready);
    RenameScene scene(env);
    const Guid machine = scene.document.machine.graph;
    const Guid condition = scene.document.go.graph;
    struct NameCase {
        Guid node;
        bool canEdit;
        StringView name;
    };

    const NameCase cases[] = {
        {scene.document.machine.node, true, "Main"},
        {scene.document.idle.node, true, "Idle"},
        {scene.document.AddJunction(machine, "Fork").node, true, "Fork"},
        {scene.Named(machine, AnimationStateAliasNodeKey, "Any"), true, "Any"},
        {scene.Named(MainGraphId, AnimationSavePoseNodeKey, "Base"), true, "Base"},
        {scene.Named(MainGraphId, AnimationCallGraphNodeKey, "Upper"), true, "Upper"},
        {scene.Named(MainGraphId, AnimationLayerNodeKey, "Lower"), true, "Lower"},
        // 이름을 아직 주지 않은 별칭이다.
        {scene.document.AddAlias(machine, {}), true, ""},
        {scene.Named(MainGraphId, AnimationUsePoseNodeKey, "Base"), false, ""},
        {scene.Named(MainGraphId, AnimationInputPoseNodeKey, "In"), false, ""},
        {scene.document.go.node, false, ""},
        {scene.Reads(condition, AnimationStateWeightNodeKey, "", "Idle"), false, ""},
    };
    REQUIRE(scene.Open());
    const nodegraph::GraphReadView view(scene.document.document, env.documentNodes.Registry());
    for (const NameCase& expected : cases) {
        String name(env.Memory());
        auto read = nodegraph::ReadGraphNodeName(view, scene.document.Node(expected.node),
                                                 env.Memory(), name);
        REQUIRE(read);
        CHECK(read.Value() == expected.canEdit && name.View() == expected.name);
    }

    // 읽을 수 없는 속성은 고쳐 쓸 수 없다.
    nodegraph::GraphNode broken(env.Memory());
    broken.type = env.N(AnimationStateNodeKey);
    REQUIRE(broken.properties.bytes.TryPushBack(uint8{0xff}));
    String name(env.Memory());
    auto read = nodegraph::ReadGraphNodeName(view, broken, env.Memory(), name);
    REQUIRE(read);
    CHECK(!read.Value() && name.IsEmpty());
}

// 새 상태의 이름은 상태, 분기점, 별칭이 이미 쓰는 이름을 피한다.
TEST(AnimationNodeRename_NewStateAvoidsAliasNames) {
    ToolsEnv env;
    REQUIRE(env.ready);
    RenameScene scene(env);
    const Guid machine = scene.document.machine.graph;
    const Guid first = scene.document.AddTo(
        machine, AnimationStateNodeKey, NewProperties(scene.document, AnimationStateNodeKey, true));
    String taken(env.Memory());
    {
        const nodegraph::GraphReadView view(scene.document.document, env.documentNodes.Registry());
        auto read =
            nodegraph::ReadGraphNodeName(view, scene.document.Node(first), env.Memory(), taken);
        REQUIRE(read && read.Value() && !taken.IsEmpty());
    }

    // 같은 이름을 별칭만 쓰게 하고 다시 만든다.
    const TextField elsewhere[] = {{"name", "Elsewhere"}};
    scene.document.Node(first).properties.bytes = WithText(env, AnimationStateNodeKey, elsewhere);
    (void)scene.Named(machine, AnimationStateAliasNodeKey, taken.View());
    const Guid second = scene.document.AddTo(
        machine, AnimationStateNodeKey, NewProperties(scene.document, AnimationStateNodeKey, true));
    CHECK(!scene.TextIs(second, "name", taken.View()) && !scene.TextIs(second, "name", ""));
}

TEST(AnimationNodeRename_Rules) {
    ToolsEnv env;
    REQUIRE(env.ready);
    RenameScene scene(env);
    TwoStateDocument& document = scene.document;
    const Guid machine = document.machine.graph;
    const Guid idle = document.idle.node;
    const Guid junction = document.AddJunction(machine, "Fork").node;
    const Guid alias = scene.Named(machine, AnimationStateAliasNodeKey, "Any");
    const MachineDocument::Owner inner = document.AddMachine("Inner", document.idle.graph);
    (void)document.AddState(inner.graph, "Jump");
    const Guid base = scene.Named(MainGraphId, AnimationSavePoseNodeKey, "Base");
    (void)scene.Named(document.run.graph, AnimationSavePoseNodeKey, "Legs");
    const Guid upper = scene.Named(MainGraphId, AnimationCallGraphNodeKey, "Upper");
    (void)scene.Named(document.run.graph, AnimationLayerNodeKey, "Lower");
    REQUIRE(scene.Open());

    // 상태, 분기점, 별칭은 같은 상태 기계 안에서만 겹치면 안 된다.
    CHECK(scene.Refuses(idle, "RUN", NodeNameIssue::Taken));
    CHECK(scene.Refuses(idle, "Fork", NodeNameIssue::Taken));
    CHECK(scene.Refuses(idle, "Any", NodeNameIssue::Taken));
    CHECK(scene.Refuses(junction, "Idle", NodeNameIssue::Taken));
    CHECK(scene.Refuses(alias, "Fork", NodeNameIssue::Taken));
    CHECK(scene.Accepts(idle, "Jump"));
    CHECK(scene.Accepts(idle, "Main"));
    // 경로에 들지 않으므로 '/'를 쓸 수 있다.
    CHECK(scene.Accepts(idle, "Idle/Slow"));
    CHECK(scene.Accepts(alias, "PostProcess"));

    // 상태 기계, 저장한 자세, 부르는 노드는 문서 전체에서 본다.
    CHECK(scene.Refuses(document.machine.node, "inner", NodeNameIssue::Taken));
    CHECK(scene.Refuses(document.machine.node, "A/B", NodeNameIssue::InvalidCharacter));
    CHECK(scene.Accepts(document.machine.node, "PostProcess"));
    CHECK(scene.Accepts(document.machine.node, "Upper"));
    CHECK(scene.Refuses(base, "legs", NodeNameIssue::Taken));
    CHECK(scene.Accepts(base, "Base/2"));
    CHECK(scene.Refuses(upper, "Lower", NodeNameIssue::Taken));
    CHECK(scene.Refuses(upper, "A/B", NodeNameIssue::InvalidCharacter));
    CHECK(scene.Refuses(upper, "postprocess", NodeNameIssue::Reserved));

    // 모든 종류의 규칙이다.
    String longest(env.Memory());
    for (uint32 index = 0; index < AnimationMaxNameBytes; ++index) {
        REQUIRE(longest.TryAppend("a"));
    }

    for (const Guid node : {idle, junction, alias, document.machine.node, base, upper}) {
        CHECK(scene.Refuses(node, "", NodeNameIssue::Empty));
        CHECK(scene.Refuses(node, "none", NodeNameIssue::Reserved));
        CHECK(scene.Accepts(node, longest.View()));
    }

    REQUIRE(longest.TryAppend("a"));
    for (const Guid node : {idle, base}) {
        CHECK(scene.Refuses(node, longest.View(), NodeNameIssue::TooLong));
    }
}

TEST(AnimationNodeRename_PoseReadersFollow) {
    ToolsEnv env;
    REQUIRE(env.ready);
    RenameScene scene(env);
    const Guid base = scene.Named(MainGraphId, AnimationSavePoseNodeKey, "Base");
    const Guid other = scene.Named(MainGraphId, AnimationSavePoseNodeKey, "Other");
    const Guid shallow = scene.Named(MainGraphId, AnimationUsePoseNodeKey, "base");
    const Guid deep = scene.Named(scene.document.run.graph, AnimationUsePoseNodeKey, "Base");
    const Guid apart = scene.Named(MainGraphId, AnimationUsePoseNodeKey, "Other");
    const Guid empty = scene.Named(MainGraphId, AnimationUsePoseNodeKey, "");
    REQUIRE(scene.Open());
    scene.Rename(base, "Legs", [&]() noexcept {
        CHECK(scene.TextIs(shallow, "name", "Legs") && scene.TextIs(deep, "name", "Legs"));
        CHECK(scene.TextIs(apart, "name", "Other") && scene.TextIs(empty, "name", ""));
        CHECK(scene.TextIs(other, "name", "Other"));
    });
    CHECK(scene.TextIs(base, "name", "Base") && scene.TextIs(shallow, "name", "base") &&
          scene.TextIs(deep, "name", "Base"));

    // 대소문자만 바꿔도 읽는 노드가 따라온다.
    scene.Rename(base, "BASE", [&]() noexcept { CHECK(scene.TextIs(shallow, "name", "BASE")); });
}

TEST(AnimationNodeRename_MachineReadersFollow) {
    ToolsEnv env;
    REQUIRE(env.ready);
    RenameScene scene(env);
    TwoStateDocument& document = scene.document;
    const MachineDocument::Owner inner = document.AddMachine("Inner", document.idle.graph);
    const Guid condition = document.go.graph;
    const Guid seconds = document.AddTo(condition, AnimationStateSecondsNodeKey, [&]() noexcept {
        const TextField fields[] = {{"machine", "main"}};
        return WithText(env, AnimationStateSecondsNodeKey, fields);
    }());
    const Guid weight = scene.Reads(MainGraphId, AnimationStateWeightNodeKey, "Main", "Idle");
    const Guid empty = scene.Reads(condition, AnimationStateWeightNodeKey, "", "Idle");
    const Guid apart = scene.Reads(MainGraphId, AnimationStateWeightNodeKey, "Inner", "Main");
    REQUIRE(scene.Open());
    scene.Rename(document.machine.node, "Locomotion", [&]() noexcept {
        CHECK(scene.TextIs(seconds, "machine", "Locomotion"));
        CHECK(scene.TextIs(weight, "machine", "Locomotion") &&
              scene.TextIs(weight, "state", "Idle"));
        CHECK(scene.TextIs(empty, "machine", ""));
        CHECK(scene.TextIs(apart, "machine", "Inner") && scene.TextIs(apart, "state", "Main"));
        CHECK(scene.TextIs(inner.node, "name", "Inner"));
    });
    CHECK(scene.TextIs(weight, "machine", "Main"));
}

TEST(AnimationNodeRename_StateReadersFollow) {
    ToolsEnv env;
    REQUIRE(env.ready);
    RenameScene scene(env);
    TwoStateDocument& document = scene.document;
    // 다른 상태 기계에도 이름이 Idle인 상태가 있다.
    const MachineDocument::Owner inner = document.AddMachine("Inner", document.run.graph);
    const MachineDocument::Owner first = document.AddState(inner.graph, "Idle");
    const MachineDocument::Owner second = document.AddState(inner.graph, "Fall");
    const MachineDocument::Owner fall = document.Go(inner.graph, first.node, second.node);
    const Guid named = scene.Reads(MainGraphId, AnimationStateWeightNodeKey, "MAIN", "idle");
    const Guid seconds =
        scene.Reads(document.go.graph, AnimationStateRemainingSecondsNodeKey, "", "Idle");
    const Guid fraction =
        scene.Reads(document.go.graph, AnimationStateRemainingFractionNodeKey, "Main", "Run");
    const Guid innerEmpty = scene.Reads(fall.graph, AnimationStateWeightNodeKey, "", "Idle");
    const Guid innerNamed = scene.Reads(MainGraphId, AnimationStateWeightNodeKey, "Inner", "Idle");
    REQUIRE(scene.Open());
    scene.Rename(document.idle.node, "Rest", [&]() noexcept {
        CHECK(scene.TextIs(named, "state", "Rest") && scene.TextIs(named, "machine", "MAIN"));
        CHECK(scene.TextIs(seconds, "state", "Rest"));
        CHECK(scene.TextIs(fraction, "state", "Run"));
        CHECK(scene.TextIs(innerEmpty, "state", "Idle"));
        CHECK(scene.TextIs(innerNamed, "state", "Idle"));
    });
    scene.Rename(first.node, "Rest", [&]() noexcept {
        CHECK(scene.TextIs(innerEmpty, "state", "Rest") &&
              scene.TextIs(innerNamed, "state", "Rest"));
        CHECK(scene.TextIs(named, "state", "idle") && scene.TextIs(seconds, "state", "Idle"));
    });
}

// 어느 것을 가리키는지 알 수 없으면 읽는 노드를 고치지 않는다.
TEST(AnimationNodeRename_AmbiguousNamesKeepTheirReaders) {
    ToolsEnv env;
    REQUIRE(env.ready);
    RenameScene scene(env);
    TwoStateDocument& document = scene.document;
    const Guid base = scene.Named(MainGraphId, AnimationSavePoseNodeKey, "Base");
    (void)scene.Named(MainGraphId, AnimationSavePoseNodeKey, "BASE");
    const Guid pose = scene.Named(MainGraphId, AnimationUsePoseNodeKey, "Base");
    // 이름이 같은 상태 기계가 둘이면 이름으로 가리킨 노드의 상태는 고치지 않는다.
    (void)document.AddMachine("Main", document.run.graph);
    const Guid named = scene.Reads(MainGraphId, AnimationStateWeightNodeKey, "Main", "Idle");
    const Guid inside = scene.Reads(document.go.graph, AnimationStateWeightNodeKey, "", "Idle");
    const Guid alias = document.AddAlias(document.machine.graph, {});
    const Guid unnamed = scene.Reads(MainGraphId, AnimationStateWeightNodeKey, "Main", "");
    REQUIRE(scene.Open());
    scene.Rename(base, "Legs", [&]() noexcept { CHECK(scene.TextIs(pose, "name", "Base")); });
    scene.Rename(document.machine.node, "Other",
                 [&]() noexcept { CHECK(scene.TextIs(named, "machine", "Main")); });
    scene.Rename(document.idle.node, "Rest", [&]() noexcept {
        CHECK(scene.TextIs(named, "state", "Idle"));
        CHECK(scene.TextIs(inside, "state", "Rest"));
    });
    // 이름이 없던 노드에 이름을 줘도 비워 둔 참조는 그대로다.
    scene.Rename(alias, "Any", [&]() noexcept { CHECK(scene.TextIs(unnamed, "state", "")); });
}

} // namespace animation_node_rename_tests

#include "AnimationGraphEditTestScene.h"
#include "AnimationMachineDocumentScene.h"

#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraph/Nodes/AnimationInputPoseProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationInputPoseProperties.h>
#include <AnimationGraphTools/AnimationGraphMemberEdits.h>
#include <Base/InitializerList.h>
#include <NodeGraph/NodePropertyReader.h>

// 멤버의 이름을 고치고 노드를 만드는 시험이다(Docs/Design/AnimationGraph 24.7절).
namespace animation_graph_member_edit_tests {

using namespace animation_graph_tools_test;
using nodegraph::GraphCommandList;
using nodegraph::NodeNameIssue;

struct MemberEditScene {
    explicit MemberEditScene(ToolsEnv& environment) noexcept
        : env(environment), document(environment) {
    }

    AnimationGraphMemberContext Context() noexcept {
        return {document.document, env.documentNodes.Catalog(), document.parameters.View(),
                env.assets.names, env.Memory()};
    }

    Guid AddInput(StringView name) noexcept {
        AnimationInputPoseProperties properties;
        properties.name = env.N(name);
        return document.Add(AnimationInputPoseNodeKey, env.Save(properties));
    }

    Guid AddReader(Guid graph, StringView type, StringView name) noexcept {
        return document.AddTo(graph, type, env.ParameterName(name));
    }

    bool NameIs(Guid node, StringView expected) noexcept {
        const nodegraph::GraphNode& found = document.Node(node);
        return PropertyIs(found.type, found.properties.bytes, expected);
    }

    bool PropertyIs(Name type, const Array<uint8>& bytes, StringView expected) noexcept {
        const AnimationNodeType* found = env.documentNodes.Catalog().Find(type);
        if (found == nullptr) {
            return false;
        }

        auto reader = OpenAnimationNodeProperties(*found, bytes.View(), env.Memory());
        if (!reader) {
            return false;
        }

        auto text = reader.Value().ReadText("name");
        return text && text.Value() == expected;
    }

    // 문제가 없으면 None이다. 검사가 실패하면 시험도 실패한다.
    NodeNameIssue CheckParameter(usize index, StringView name) noexcept {
        auto check = CheckAnimationParameterName(Context(), index, name);
        CHECK(check);
        return check ? check.Value().issue : NodeNameIssue::Empty;
    }

    NodeNameIssue CheckInput(Guid node, StringView name) noexcept {
        GraphCommandList list(env.Memory());
        auto check = BuildAnimationInputPoseRename(Context(), MainGraphId, node, name, list);
        CHECK(check);
        // 이름에 문제가 있으면 고치는 명령이 없다.
        CHECK(!check || check.Value().IsValid() || list.Size() == 0);
        return check ? check.Value().issue : NodeNameIssue::Empty;
    }

    ToolsEnv& env;
    TwoStateDocument document;
};

TEST(AnimationGraphMemberEdits_ParameterNameRules) {
    ToolsEnv env;
    REQUIRE(env.ready);
    MemberEditScene scene(env);
    scene.document.AddParameter("Speed", AnimationValueType::Float);
    scene.document.AddParameter("Style", AnimationValueType::Name);
    (void)scene.AddInput("Base");
    String longest(env.Memory());
    for (uint32 index = 0; index < AnimationMaxNameBytes; ++index) {
        REQUIRE(longest.TryAppend("a"));
    }

    for (const usize index : {usize{0}, IndexNone}) {
        CHECK(scene.CheckParameter(index, "Fast") == NodeNameIssue::None);
        CHECK(scene.CheckParameter(index, "  Fast ") == NodeNameIssue::None);
        CHECK(scene.CheckParameter(index, "") == NodeNameIssue::Empty);
        CHECK(scene.CheckParameter(index, "  ") == NodeNameIssue::Empty);
        CHECK(scene.CheckParameter(index, "none") == NodeNameIssue::Reserved);
        CHECK(scene.CheckParameter(index, "A/B") == NodeNameIssue::InvalidCharacter);
        CHECK(scene.CheckParameter(index, "style") == NodeNameIssue::Taken);
        // 부르는 노드에서는 입력 pose도 핀이다.
        CHECK(scene.CheckParameter(index, "base") == NodeNameIssue::Taken);
        CHECK(scene.CheckParameter(index, longest.View()) == NodeNameIssue::None);
    }

    REQUIRE(longest.TryAppend("a"));
    CHECK(scene.CheckParameter(0, longest.View()) == NodeNameIssue::TooLong);
    // 자기 이름은 받는다. 새 파라미터에는 자기 이름이 없다.
    CHECK(scene.CheckParameter(0, "Speed") == NodeNameIssue::None);
    CHECK(scene.CheckParameter(0, "SPEED") == NodeNameIssue::None);
    CHECK(scene.CheckParameter(IndexNone, "SPEED") == NodeNameIssue::Taken);

    auto outside = CheckAnimationParameterName(scene.Context(), 2, "Fast");
    CHECK(!outside && outside.Error() == ErrorCode::InvalidArgument);
    GraphCommandList list(env.Memory());
    auto missing = BuildAnimationParameterRename(scene.Context(), IndexNone, "Fast", list);
    CHECK(!missing && missing.Error() == ErrorCode::InvalidArgument);
}

TEST(AnimationGraphMemberEdits_ParameterReadersFollow) {
    ToolsEnv env;
    REQUIRE(env.ready);
    MemberEditScene scene(env);
    TwoStateDocument& document = scene.document;
    document.AddParameter("Speed", AnimationValueType::Float);
    document.AddParameter("Style", AnimationValueType::Name);
    const Guid shallow = scene.AddReader(MainGraphId, "Animation.Parameter.Float", "Speed");
    const Guid deep = scene.AddReader(document.go.graph, "Animation.Parameter.Float", "speed");
    // 타입이 다른 노드도 같은 파라미터를 읽는다.
    const Guid wrong = scene.AddReader(MainGraphId, "Animation.Parameter.Bool", "Speed");
    const Guid apart = scene.AddReader(MainGraphId, "Animation.Parameter.Name", "Style");
    const Guid broken = scene.AddReader(MainGraphId, "Animation.Parameter.Float", "Speed");
    Array<uint8>& bytes = document.Node(broken).properties.bytes;
    // 헤더는 맞고 필드는 읽을 수 없다. 헤더까지 깨지면 문서를 열지 못한다.
    constexpr usize RecordHeaderBytes = 44;
    REQUIRE(bytes.Size() > RecordHeaderBytes);
    for (usize index = RecordHeaderBytes; index < bytes.Size(); ++index) {
        bytes[index] = 0xff;
    }

    EditScene edit(document);
    REQUIRE(edit.ready);

    GraphCommandList list(env.Memory());
    auto check = BuildAnimationParameterRename(scene.Context(), 0, " Fast ", list);
    REQUIRE(check && check.Value().IsValid());
    CHECK(list.Size() == 3);
    auto patch = edit.mutator.Execute(TestSource, edit.mutator.Revision(), list);
    REQUIRE(patch);
    CHECK(scene.NameIs(shallow, "Fast") && scene.NameIs(deep, "Fast") &&
          scene.NameIs(wrong, "Fast"));
    CHECK(scene.NameIs(apart, "Style"));
    // 배열은 부르는 쪽이 고친다.
    CHECK(document.parameters[0].name == env.N("Speed"));
    REQUIRE(edit.mutator.Undo(TestSource, patch.Value()));
    CHECK(scene.NameIs(shallow, "Speed") && scene.NameIs(deep, "speed"));
}

// 노드를 고치지 않는 경우다.
TEST(AnimationGraphMemberEdits_ParameterRenameWithoutCommands) {
    ToolsEnv env;
    REQUIRE(env.ready);
    MemberEditScene scene(env);
    scene.document.AddParameter("Speed", AnimationValueType::Float);
    scene.document.AddParameter("speed", AnimationValueType::Float);
    scene.document.AddParameter("", AnimationValueType::Float);
    scene.document.AddParameter("Style", AnimationValueType::Name);
    (void)scene.AddReader(MainGraphId, "Animation.Parameter.Float", "Speed");
    (void)scene.AddReader(MainGraphId, "Animation.Parameter.Float", "");
    (void)scene.AddReader(MainGraphId, "Animation.Parameter.Name", "Style");
    struct RenameCase {
        usize index;
        StringView name;
        NodeNameIssue issue;
    };

    const RenameCase cases[] = {
        // 이름이 겹치면 노드가 어느 것을 읽는지 알 수 없다.
        {0, "Fast", NodeNameIssue::None},   {1, "Fast", NodeNameIssue::None},
        {2, "Fast", NodeNameIssue::None},   {3, " Style ", NodeNameIssue::None},
        {3, "SPEED", NodeNameIssue::Taken}, {3, "", NodeNameIssue::Empty},
    };
    for (const RenameCase& each : cases) {
        GraphCommandList list(env.Memory());
        auto check = BuildAnimationParameterRename(scene.Context(), each.index, each.name, list);
        REQUIRE(check);
        CHECK(check.Value().issue == each.issue && list.Size() == 0);
    }
}

TEST(AnimationGraphMemberEdits_InputPoseRename) {
    ToolsEnv env;
    REQUIRE(env.ready);
    MemberEditScene scene(env);
    scene.document.AddParameter("Speed", AnimationValueType::Float);
    const Guid base = scene.AddInput("Base");
    const Guid upper = scene.AddInput("Upper");
    const Guid unnamed = scene.AddInput("");
    EditScene edit(scene.document);
    REQUIRE(edit.ready);
    CHECK(scene.CheckInput(base, "") == NodeNameIssue::Empty);
    CHECK(scene.CheckInput(base, "None") == NodeNameIssue::Reserved);
    CHECK(scene.CheckInput(base, "A/B") == NodeNameIssue::InvalidCharacter);
    CHECK(scene.CheckInput(base, "upper") == NodeNameIssue::Taken);
    CHECK(scene.CheckInput(base, "speed") == NodeNameIssue::Taken);
    CHECK(scene.CheckInput(base, "BASE") == NodeNameIssue::None);
    CHECK(scene.CheckInput(unnamed, "Lower") == NodeNameIssue::None);

    GraphCommandList list(env.Memory());
    auto same = BuildAnimationInputPoseRename(scene.Context(), MainGraphId, base, " Base ", list);
    CHECK(same && same.Value().IsValid() && list.Size() == 0);
    auto check = BuildAnimationInputPoseRename(scene.Context(), MainGraphId, base, " Legs ", list);
    REQUIRE(check && check.Value().IsValid() && list.Size() == 1);
    REQUIRE(edit.Execute(list));
    CHECK(scene.NameIs(base, "Legs") && scene.NameIs(upper, "Upper"));

    GraphCommandList unused(env.Memory());
    auto missing =
        BuildAnimationInputPoseRename(scene.Context(), InnerGraphId, base, "Any", unused);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
    auto wrong = BuildAnimationInputPoseRename(scene.Context(), MainGraphId,
                                               scene.document.machine.node, "Any", unused);
    CHECK(!wrong && wrong.Error() == ErrorCode::Unsupported);
    CHECK(unused.Size() == 0);
}

TEST(AnimationGraphMemberEdits_UniqueNames) {
    ToolsEnv env;
    REQUIRE(env.ready);
    MemberEditScene scene(env);
    StringBuilder<> name(env.Memory());
    REQUIRE(MakeAnimationMemberName(scene.Context(), "Speed", name));
    CHECK(name.View() == "Speed");
    scene.document.AddParameter("speed", AnimationValueType::Float);
    (void)scene.AddInput("Speed_1");
    REQUIRE(MakeAnimationMemberName(scene.Context(), "Speed", name));
    CHECK(name.View() == "Speed_2");

    for (const StringView base : {StringView(), StringView("None"), StringView("A/B")}) {
        auto made = MakeAnimationMemberName(scene.Context(), base, name);
        CHECK(!made && made.Error() == ErrorCode::InvalidArgument);
    }

    // 번호를 붙일 자리가 없는 이름이다.
    String longest(env.Memory());
    for (uint32 index = 0; index < AnimationMaxNameBytes; ++index) {
        REQUIRE(longest.TryAppend("a"));
    }

    CHECK(MakeAnimationMemberName(scene.Context(), longest.View(), name));
    scene.document.AddParameter(longest.View(), AnimationValueType::Float);
    auto tooLong = MakeAnimationMemberName(scene.Context(), longest.View(), name);
    CHECK(!tooLong && tooLong.Error() == ErrorCode::InvalidArgument);
}

TEST(AnimationGraphMemberEdits_NewNodes) {
    ToolsEnv env;
    REQUIRE(env.ready);
    MemberEditScene scene(env);
    struct TypeCase {
        AnimationValueType type;
        StringView key;
    };

    const TypeCase cases[] = {
        {AnimationValueType::Bool, "Animation.Parameter.Bool"},
        {AnimationValueType::Int, "Animation.Parameter.Int"},
        {AnimationValueType::Float, "Animation.Parameter.Float"},
        {AnimationValueType::Vec2, "Animation.Parameter.Vec2"},
        {AnimationValueType::Vec3, "Animation.Parameter.Vec3"},
        {AnimationValueType::Name, "Animation.Parameter.Name"},
    };
    static_assert(sizeof(cases) / sizeof(cases[0]) == AnimationValueTypeCount);
    for (const TypeCase& each : cases) {
        AnimationGraphParameter parameter;
        parameter.name = env.N("Speed");
        parameter.type = each.type;
        AnimationGraphNewNode node(env.Memory());
        REQUIRE(MakeAnimationParameterNode(scene.Context(), parameter, node));
        CHECK(node.type == env.N(each.key));
        CHECK(scene.PropertyIs(node.type, node.properties, "Speed"));
    }

    AnimationGraphParameter unknown;
    unknown.type = static_cast<AnimationValueType>(AnimationValueTypeCount);
    AnimationGraphNewNode node(env.Memory());
    auto made = MakeAnimationParameterNode(scene.Context(), unknown, node);
    CHECK(!made && made.Error() == ErrorCode::NotFound);

    scene.document.AddParameter("Input", AnimationValueType::Float);
    (void)scene.AddInput("Input_1");
    REQUIRE(MakeAnimationInputPoseNode(scene.Context(), node));
    CHECK(node.type == env.N(AnimationInputPoseNodeKey));
    CHECK(scene.PropertyIs(node.type, node.properties, "Input_2"));
}

} // namespace animation_graph_member_edit_tests

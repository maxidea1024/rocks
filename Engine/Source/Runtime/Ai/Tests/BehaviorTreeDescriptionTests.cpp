#include "BehaviorTreeRunSupport.h"

#include <Ai/BehaviorTree/Decorators/BtDecoratorTimeLimit.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorTimeLimit.h>
#include <Core/Text/StringBuilder.h>

// behavior tree가 자기 판단을 설명하는 글의 시험이다(Docs/Design/AiRuntime 15.4절).
namespace rocks::test::ai_bt_run::behavior_tree_description_tests_file {

namespace {

constexpr float LimitSeconds = 10.0f;

// 글의 줄을 차례로 본다.
struct LogicText {
    LogicText(BtWorld& world, ObjectHandle brain) noexcept : text(allocator) {
        const auto described = world.On(brain, [&](BehaviorTreeComponent& value) noexcept {
            // 앞의 글은 그대로 두고 뒤에 붙인다.
            return text.TryAppend("kept\n").IsOk() && value.DescribeLogic(text).IsOk();
        });
        if (!described || !described.Value()) {
            platform::Fatal("The behavior tree could not be described");
        }

        rest = text.View();
        CHECK(Next() == "kept");
    }

    StringView Next() noexcept {
        StringView line;
        StringView after;
        if (!rest.Split("\n", line, after, StringComparison::CaseSensitive)) {
            line = rest;
        }

        rest = after;
        return line;
    }

    // 다음 줄이 "{indent}{실행 번호}. {name} [{description}"로 시작하는지다.
    bool NextIsNode(const BehaviorTreeTemplate& tree, StringView indent, StringView name,
                    StringView description) noexcept {
        const BtRuntimeNode* const node = FindRuntimeNode(tree, name);
        if (node == nullptr) {
            return false;
        }

        StringBuilder<> expected(allocator);
        expected.AppendFormat("{}{}. {} [{}", indent, node->ExecutionIndex(), name, description);
        return Next().StartsWith(expected.View());
    }

    bool NextIsTree(const BehaviorTreeTemplate& tree) noexcept {
        StringBuilder<> expected(allocator);
        expected.AppendFormat("Behavior tree: {}", tree.AssetName());
        return Next() == expected.View();
    }

    SystemAllocator allocator;
    String text;
    StringView rest;
};

} // namespace

// 쌓인 트리마다 뿌리에서 활성 노드까지, 그 뒤에 활성 decorator와 service를 쓴다.
TEST(BehaviorTreeDescription_ListsActiveNodes) {
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    // Main: Root(selector) [Skipped, Run(→ Sub)]
    // Sub: SubRoot(sequence, service Watch) [Work(TimeLimit Limit), Later]
    const ObjectHandle main = scene.Tree(1);
    const ObjectHandle sub = scene.Tree(2);
    const ObjectHandle root = scene.Node<BtSelector>(main, "Root");
    const ObjectHandle run = scene.Node<BtTaskRunBehavior>(main, "Run");
    const ObjectHandle subRoot = scene.Node<BtSequence>(sub, "SubRoot");
    const ObjectHandle work = MakeTask(scene, sub, "Work");
    const ObjectHandle limit = scene.Node<BtDecoratorTimeLimit>(sub, "Limit");
    REQUIRE(scene.Get<BtDecoratorTimeLimit>(limit) != nullptr);
    scene.Get<BtDecoratorTimeLimit>(limit)->timeLimit.defaultValue = LimitSeconds;
    REQUIRE(scene.SetRoot(main, root) && scene.SetRoot(sub, subRoot));
    REQUIRE(scene.AddChild(root, MakeTask(scene, main, "Skipped")) && scene.AddChild(root, run));
    REQUIRE(scene.SetSubtree(run, sub));
    REQUIRE(
        scene.AddService<BtCompositeNode>(subRoot, MakeService(scene, sub, "Watch", 1.0f, 0.0f)));
    REQUIRE(scene.AddDecorator<BtTaskNode>(work, limit) && scene.AddChild(subRoot, work));
    REQUIRE(scene.AddChild(subRoot, MakeTask(scene, sub, "Later")));
    scene.control.For("Skipped").result = BtNodeResult::Failed;
    scene.control.For("Work").result = BtNodeResult::InProgress;
    const auto built = scene.Build(main);
    REQUIRE(built);
    const BehaviorTreeTemplate* mainTree = built.Value()->Template(0);
    const BehaviorTreeTemplate* subTree = built.Value()->Template(1);
    REQUIRE(mainTree != nullptr && subTree != nullptr);

    BtWorld world;
    REQUIRE(world.Start());
    const ObjectHandle brain = world.SpawnBrain();
    CHECK(LogicText(world, brain).Next().IsEmpty());
    REQUIRE(world.StartTree(brain, built.Value()));
    REQUIRE(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("Work", ai_fixture::TestEventKind::Execute) == 1;
    }));
    LogicText text(world, brain);
    CHECK(text.NextIsTree(*mainTree));
    CHECK(text.NextIsNode(*mainTree, "  ", "Root", "BtSelector]"));
    CHECK(text.NextIsNode(*mainTree, "  ", "Run", "BtTaskRunBehavior"));
    CHECK(text.NextIsTree(*subTree));
    CHECK(text.NextIsNode(*subTree, "  ", "SubRoot", "BtSequence]"));
    CHECK(text.NextIsNode(*subTree, "  ", "Work", "TestTask]"));
    // 켜진 차례다. 실행 값은 설정의 설명 뒤에 온다.
    CHECK(text.NextIsNode(*subTree, "  * ", "Watch", "TestService"));
    CHECK(text.NextIsNode(*subTree, "  * ", "Limit",
                          "BtDecoratorTimeLimit: Failed after 10.00 s], Failed in "));
    CHECK(text.rest.IsEmpty());

    world.StopTree(brain);
    CHECK(LogicText(world, brain).Next().IsEmpty());
}

} // namespace rocks::test::ai_bt_run::behavior_tree_description_tests_file

#include <Ai/Tests/BehaviorTreeRunSupport.h>

#include <Ai/BehaviorTree/Runtime/BtNodeInstance.h>

// 노드 실행 객체와 task 순회의 시험이다(Docs/Design/AiRuntime 4.7절, AID101).
namespace rocks::test::ai_bt_run {

namespace behavior_tree_node_instance_tests_file {

namespace {

// 살아 있는 수를 세는 실행 객체다.
class CountedInstance final : public BtNodeInstance {
public:
    explicit CountedInstance(int32& live) noexcept : live_(live) {
        ++live_;
    }

    ~CountedInstance() noexcept override {
        --live_;
    }

private:
    int32& live_;
};

// 본 task의 이름을 순서대로 적는다.
struct SeenTasks {
    void Add(const BtRuntimeTask& task, int32 instanceIndex) noexcept {
        CHECK(text.TryAppend(task.NodeName()));
        CHECK(text.TryAppend(instanceIndex == 0 ? "0 " : "1 "));
    }

    SystemAllocator allocator;
    String text{allocator};
};

} // namespace

// 번호는 다시 쓰지 않는다. 뺀 번호와 없는 번호는 null이다.
TEST(BtNodeInstance_KeysAreNotReused) {
    int32 live = 0;
    BtWorld world;
    REQUIRE(world.Start());
    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.On(brain, [&](BehaviorTreeComponent& value) noexcept {
        CHECK(value.AddNodeInstance({}).Error() == ErrorCode::InvalidArgument);
        BtNodeInstanceKey keys[3]{};
        for (BtNodeInstanceKey& key : keys) {
            auto made = SharedPtr<CountedInstance>::TryMake(world.allocator, live);
            CHECK(made);
            auto added = value.AddNodeInstance(made.Value());
            CHECK(added && added.Value() != InvalidBtNodeInstanceKey);
            CHECK(value.FindNodeInstance(added.Value()).Get() == made.Value().Get());
            key = added.Value();
            if (&key == &keys[1]) {
                CHECK(value.RemoveNodeInstance(key) && !value.RemoveNodeInstance(key));
            }
        }

        CHECK(live == 2);
        CHECK(keys[0] != keys[1] && keys[1] != keys[2] && keys[0] != keys[2]);
        CHECK(value.FindNodeInstance(keys[0]) && !value.FindNodeInstance(keys[1]));
        CHECK(!value.FindNodeInstance(InvalidBtNodeInstanceKey));

        // 찾은 것을 쥐고 있으면 빼도 산다.
        const SharedPtr<BtNodeInstance> held = value.FindNodeInstance(keys[0]);
        CHECK(value.RemoveNodeInstance(keys[0]) && live == 2);
    }));
    CHECK(live == 1);

    // 노드가 빼지 않은 것은 component와 함께 사라진다.
    REQUIRE(world.Current().DestroyComponent(brain));
    world.Frames(2);
    CHECK(live == 0);
}

// 쌓은 트리의 task를 실행 순번 순으로 본다. startingNode가 있으면 그 아래만 본다.
TEST(BtForEachChildTask_Order) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Main: Root(sequence) [A, Inner(selector) [B, C], Run(→ Sub), D], Sub: SubRoot(sequence) [E]
    const ObjectHandle main = scene.Tree(1);
    const ObjectHandle sub = scene.Tree(2);
    const ObjectHandle root = scene.Node<BtSequence>(main, "Root");
    const ObjectHandle inner = scene.Node<BtSelector>(main, "Inner");
    const ObjectHandle run = scene.Node<BtTaskRunBehavior>(main, "Run");
    const ObjectHandle subRoot = scene.Node<BtSequence>(sub, "SubRoot");
    REQUIRE(scene.SetRoot(main, root) && scene.SetRoot(sub, subRoot));
    REQUIRE(scene.AddChild(root, MakeTask(scene, main, "A")) && scene.AddChild(root, inner));
    REQUIRE(scene.AddChild(inner, MakeTask(scene, main, "B")));
    REQUIRE(scene.AddChild(inner, MakeTask(scene, main, "C")));
    REQUIRE(scene.AddChild(root, run) && scene.SetSubtree(run, sub));
    REQUIRE(scene.AddChild(root, MakeTask(scene, main, "D")));
    REQUIRE(scene.AddChild(subRoot, MakeTask(scene, sub, "E")));
    scene.control.For("E").result = BtNodeResult::InProgress;
    auto built = scene.Build(main);
    REQUIRE(built);

    BtWorld world;
    REQUIRE(world.Start());
    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.StartTree(brain, built.Value(), BtExecutionMode::SingleRun));
    REQUIRE(world.RunUntil([&]() noexcept { return world.ActiveTasksAre(brain, "E"); }));
    REQUIRE(world.On(brain, [](BehaviorTreeComponent& value) noexcept {
        SeenTasks all;
        value.ForEachChildTask(
            [&](const BtRuntimeTask& task, int32 instance) noexcept { all.Add(task, instance); });
        CHECK(all.text.View() == "A0 B0 C0 Run0 D0 E1 ");

        SeenTasks under;
        const BtRuntimeNode* const from = FindRuntimeNode(*value.RootTemplate(), "Inner");
        CHECK(from != nullptr);
        value.ForEachChildTask(
            [&](const BtRuntimeTask& task, int32 instance) noexcept { under.Add(task, instance); },
            static_cast<const BtRuntimeComposite*>(from));
        CHECK(under.text.View() == "B0 C0 ");
    }));
}

} // namespace behavior_tree_node_instance_tests_file

} // namespace rocks::test::ai_bt_run

#pragma once

#include <Ai/Tests/BehaviorTreeRunSupport.h>

#include <Ai/BehaviorTree/Debugger/BehaviorTreeDebugSubsystem.h>
#include <Ai/BehaviorTree/Debugger/BehaviorTreeStep.h>
#include <Ai/BehaviorTree/Debugger/BehaviorTreeStepObserver.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringBuilder.h>
#include <World/World.h>

// behavior tree 실행 기록의 시험 도우미다(Docs/Design/AiRuntime 17.7절): 단계를 듣는 World, 받은
// 단계의 목록, 단계를 한 줄 글로 바꾸기.
namespace rocks::test::ai_bt_run {

using TreeSet = SharedPtr<const BehaviorTreeTemplateSet>;

// 받은 단계를 모두 남긴다. World보다 오래 살아야 한다.
struct StepLog final : BehaviorTreeStepObserver {
    void OnBehaviorTreeStep(const BehaviorTreeComponent&,
                            const SharedPtr<const BehaviorTreeStep>& step) noexcept override {
        CHECK(steps.TryPushBack(step).IsOk());
    }

    SystemAllocator allocator;
    Array<SharedPtr<const BehaviorTreeStep>> steps{allocator};
};

inline Span<const WorldSubsystemType> StepSubsystems() noexcept {
    static const WorldSubsystemType types[] = {BehaviorTreeDebugSubsystem::Type()};
    return Span<const WorldSubsystemType>(types);
}

// BehaviorTreeDebugSubsystem이 있는 World다. 단계는 worldMemory의 것이므로 단계를 쥔 것이 모두
// worldMemory보다 먼저 사라져야 한다.
struct StepWorld : BtWorld {
    explicit StepWorld(Allocator& worldMemory) noexcept {
        memory = &worldMemory;
        game.worldSubsystems = StepSubsystems();
    }

    Result<void> Listen(BehaviorTreeStepObserver& observer) noexcept {
        auto* const debug = Current().GetSubsystem<BehaviorTreeDebugSubsystem>();
        return debug != nullptr ? debug->AddObserver(observer)
                                : Result<void>::Failure(ErrorCode::NotFound);
    }

    void StopListening(BehaviorTreeStepObserver& observer) noexcept {
        if (auto* const debug = Current().GetSubsystem<BehaviorTreeDebugSubsystem>();
            debug != nullptr) {
            debug->RemoveObserver(observer);
        }
    }

    // 받은 단계가 count개가 될 때까지 돌린다.
    bool WaitForSteps(const StepLog& log, usize count) noexcept {
        return RunUntil([&]() noexcept { return log.steps.Size() >= count; });
    }
};

inline void AppendFlow(const BehaviorTreeStepTree& tree, const BehaviorTreeStepFlow& flow,
                       StringBuilder<>& out) noexcept {
    const char* mark = "-";
    switch (flow.kind) {
    case BehaviorTreeStepFlowKind::Failed:
        break;
    case BehaviorTreeStepFlowKind::Passed:
        mark = "+";
        break;
    case BehaviorTreeStepFlowKind::Trigger:
        mark = "!";
        break;
    case BehaviorTreeStepFlowKind::DiscardedTrigger:
        mark = "?";
        break;
    }

    out.Append(" ");
    out.Append(tree.info->NodeName(flow.node));
    out.Append(mark);
}

// 트리 하나의 글이다: "뿌리>활성 +보조 | 요청! 버림? 막힘- 성공+". 활성 노드가 없으면 뿌리를 괄호로
// 싸고, 떠난 트리면 앞에 "left"를 둔다.
inline void AppendStepTree(const BehaviorTreeStepTree& tree, StringBuilder<>& out) noexcept {
    if (tree.hasLeft) {
        out.Append("left ");
    }

    if (tree.IsActive()) {
        for (usize index = tree.activePath.Size(); index > 0; --index) {
            out.Append(tree.info->NodeName(tree.activePath[index - 1]));
            if (index > 1) {
                out.Append(">");
            }
        }
    } else {
        out.Append("(");
        out.Append(tree.info->NodeName(0));
        out.Append(")");
    }

    for (const BtExecutionIndex node : tree.activeNodes) {
        out.Append(" +");
        out.Append(tree.info->NodeName(node));
    }

    if (!tree.flow.IsEmpty()) {
        out.Append(" |");
        for (const BehaviorTreeStepFlow& flow : tree.flow) {
            AppendFlow(tree, flow, out);
        }
    }
}

// index번 단계의 글이 expected인지 본다. 다르면 실제 글을 실패로 남긴다. 트리 사이는 " / "다.
inline void ExpectStep(const StepLog& log, usize index, StringView expected, int line) noexcept {
    SystemAllocator allocator;
    StringBuilder<> text(allocator);
    if (index < log.steps.Size()) {
        const BehaviorTreeStep& step = *log.steps[index];
        for (usize tree = 0; tree < step.trees.Size(); ++tree) {
            if (tree > 0) {
                text.Append(" / ");
            }

            AppendStepTree(step.trees[tree], text);
        }
    } else {
        text.Append("(no step)");
    }

    if (!(text.View() == expected)) {
        String shown(allocator);
        RecordFailure(shown.TryAssign(text.View()) ? shown.CStr() : "(out of memory)", __FILE__,
                      line);
    }
}

// 이름이 name인 노드의 실행 순번이다. 없으면 InvalidBtExecutionIndex다.
inline BtExecutionIndex StepNode(const BehaviorTreeStepTree& tree, StringView name) noexcept {
    for (usize index = 0; index < tree.info->nodes.Size(); ++index) {
        if (tree.info->nodes[index].name.View() == name) {
            return static_cast<BtExecutionIndex>(index);
        }
    }

    return InvalidBtExecutionIndex;
}

// 이름이 name인 노드의 실행 값이다. 없으면 비었다.
inline StringView StepValue(const BehaviorTreeStepTree& tree, StringView name) noexcept {
    const BtExecutionIndex node = StepNode(tree, name);
    for (const BehaviorTreeNodeValue& value : tree.values) {
        if (value.node == node) {
            return value.text.View();
        }
    }

    return {};
}

// 하위 트리를 부르는 트리다.
//   Main: Root(sequence) [First, Run(→ Sub), Last(latent)]
//   Sub: SubRoot(sequence) [A, B]
struct SubtreeScene {
    SubtreeScene() noexcept {
        main = scene.Tree(1);
        sub = scene.Tree(2);
        const ObjectHandle root = scene.Node<BtSequence>(main, "Root");
        const ObjectHandle run = scene.Node<BtTaskRunBehavior>(main, "Run");
        const ObjectHandle subRoot = scene.Node<BtSequence>(sub, "SubRoot");
        const bool wasMade =
            scene.registered && scene.SetRoot(main, root) &&
            scene.AddChild(root, MakeTask(scene, main, "First")) && scene.AddChild(root, run) &&
            scene.AddChild(root, MakeTask(scene, main, "Last")) && scene.SetSubtree(run, sub) &&
            scene.SetRoot(sub, subRoot) && scene.AddChild(subRoot, MakeTask(scene, sub, "A")) &&
            scene.AddChild(subRoot, MakeTask(scene, sub, "B"));
        scene.control.For("Last").result = BtNodeResult::InProgress;
        if (wasMade) {
            auto built = scene.Build(main);
            if (built) {
                set = Move(built.Value());
            }
        }
    }

    bool IsReady() const noexcept {
        return set.Get() != nullptr;
    }

    ai_bt_test::TreeEnv scene;
    ObjectHandle main;
    ObjectHandle sub;
    TreeSet set;
};

} // namespace rocks::test::ai_bt_run

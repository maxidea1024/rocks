#pragma once

#include "StateTreeComponentTestSupport.h"

#include <Ai/Tests/BehaviorTreeRunSupport.h>
#include <GameplayStateTree/BehaviorTree/BtStateTreeSetup.h>
#include <GameplayStateTree/BehaviorTree/BtTaskRunDynamicStateTree.generated.h>
#include <GameplayStateTree/BehaviorTree/BtTaskRunDynamicStateTree.h>
#include <GameplayStateTree/BehaviorTree/BtTaskRunStateTree.generated.h>
#include <GameplayStateTree/BehaviorTree/BtTaskRunStateTree.h>

// StateTree를 돌리는 behavior tree task의 시험 공용 도움이다(Docs/Design/StateTree 12.9절, SR6e):
// StateTree와 같은 registry에 만드는 behavior tree(BehaviorAsset)와 그것을 돌리는 장면(RunScene).
namespace rocks::gameplay_state_tree_test {

inline constexpr uint64 BehaviorId = ai_bt_test::TreeIdBase + 1;
inline constexpr uint64 SubBehaviorId = BehaviorId + 1;

// behavior tree 에셋 하나다. env는 그 StateTree의 환경이고 이것보다 오래 산다.
struct BehaviorAsset {
    BehaviorAsset(ActorTree& env, uint64 id) noexcept : env(env) {
        auto made = NewPackage(env.scene.registry, env.scene.access, asset_test::FixedId(id),
                               PackageKind::Editor);
        if (!made) {
            return;
        }

        const ObjectHandle package = made.Value().Handle();
        if (env.scene.packages.TryPushBack(Move(made.Value()))) {
            tree = asset_test::Make<BehaviorTree>(env.scene.registry,
                                                  GeneratedType<BehaviorTree>::Id(), package, "");
        }
    }

    // 이름이 name인 노드 T다. parent가 비면 뿌리, 아니면 그 마지막 자식이다.
    template <class T>
    ObjectHandle Add(ObjectHandle parent, StringView name) noexcept {
        const ObjectHandle node = env.scene.Sub<T>(tree);
        T* const data = env.Get<T>(node);
        if (data == nullptr || !data->nodeName.TryAssign(name)) {
            return {};
        }

        ObjectRegistry& registry = env.scene.registry;
        const bool added =
            parent.IsNull()
                ? asset_test::WithBorrow<BehaviorTree>(
                      registry, tree,
                      [&](BehaviorTree& value) noexcept {
                          return registry.SetReference(env.scene.access, tree, value.rootNode, node)
                              .IsOk();
                      })
                : asset_test::WithBorrow<BtCompositeNode>(
                      registry, parent, [&](BtCompositeNode& value) noexcept {
                          return registry
                              .AddReference(env.scene.access, parent, value.children, node)
                              .IsOk();
                      });
        return added ? node : ObjectHandle{};
    }

    // 시키는 대로 끝나는 task다. 기본은 끝나지 않는다.
    ObjectHandle AddProbe(ObjectHandle parent, StringView name) noexcept {
        const ObjectHandle node = Add<ai_fixture::TestTask>(parent, name);
        if (auto* const data = env.Get<ai_fixture::TestTask>(node); data != nullptr) {
            data->eventLog = &events;
            data->control = &control;
            data->notify = ai_fixture::TestNotifyTick;
            control.For(name).result = BtNodeResult::InProgress;
        }

        return node;
    }

    // stateTree(비면 없음)를 돌리는 task다.
    BtTaskRunStateTree* AddRun(ObjectHandle parent, StringView name,
                               ObjectHandle stateTree) noexcept {
        const ObjectHandle node = Add<BtTaskRunStateTree>(parent, name);
        auto* const data = env.Get<BtTaskRunStateTree>(node);
        if (data == nullptr || stateTree.IsNull()) {
            return data;
        }

        const bool set = asset_test::WithBorrow<BtTaskRunStateTree>(
            env.scene.registry, node, [&](BtTaskRunStateTree& value) noexcept {
                return env.scene.registry
                    .SetReference(env.scene.access, node, value.stateTree.asset, stateTree)
                    .IsOk();
            });
        return set ? data : nullptr;
    }

    bool AddDynamic(ObjectHandle parent, StringView name, const tags::Tag& tag) noexcept {
        auto* const data =
            env.Get<BtTaskRunDynamicStateTree>(Add<BtTaskRunDynamicStateTree>(parent, name));
        if (data == nullptr) {
            return false;
        }

        data->injectionTag = tag;
        return true;
    }

    Result<SharedPtr<const BehaviorTreeTemplateSet>> Build() noexcept {
        return BuildBehaviorTreeTemplates(env.scene.registry, env.scene.access, tree,
                                          env.scene.env.allocator);
    }

    ActorTree& env;
    ai_fixture::TestEventLog events;
    ai_fixture::TestControl control;
    ObjectHandle tree;
};

// Select(selector) [Main(sequence) [..., Next], Other]다. Main에 넣은 task가 성공하면 Next,
// 실패하면 Other에서 기다린다. 돌릴 StateTree(tree)는 Root[T] 하나이고 T의 결과로 끝난다.
struct RunScene {
    explicit RunScene(TypeId schemaType = GeneratedType<StateTreeComponentSchema>::Id()) noexcept
        : tree(schemaType), behavior(tree, BehaviorId) {
        task = tree.Get<ProbeTask>(tree.Task(tree.root, "T"));
        const ObjectHandle select = behavior.Add<BtSelector>({}, "Select");
        main = behavior.Add<BtSequence>(select, "Main");
        other = behavior.AddProbe(select, "Other");
        ready = tree.ready && task != nullptr && !main.IsNull() && !other.IsNull() &&
                EndsWithRoot(tree);
    }

    // tree의 Root가 끝나면 그 결과로 tree도 끝나게 한다.
    static bool EndsWithRoot(ActorTree& target) noexcept {
        return !target
                    .Link(target.root, StateTreeTransitionTrigger::OnStateSucceeded,
                          StateTreeTransitionType::Succeeded)
                    .IsNull() &&
               !target
                    .Link(target.root, StateTreeTransitionTrigger::OnStateFailed,
                          StateTreeTransitionType::Failed)
                    .IsNull();
    }

    // Main에 tree를 돌리는 Run을 넣는다.
    BtTaskRunStateTree* AddRun() noexcept {
        return behavior.AddRun(main, "Run", tree.tree);
    }

    // Main 끝에 Next를 넣고 World를 켜 owner(비면 새 Actor)에서 behavior tree를 시작한다.
    bool Start(ObjectHandle owner = {},
               BtExecutionMode mode = BtExecutionMode::SingleRun) noexcept {
        if (!ready || behavior.AddProbe(main, "Next").IsNull()) {
            return false;
        }

        auto made = behavior.Build();
        if (!made || (!world.engine && !world.Start())) {
            return false;
        }

        built = made.Value();
        brain = owner.IsNull() ? world.SpawnBrain() : world.AddBrain(owner);
        return Restart(mode);
    }

    bool Start(BtExecutionMode mode) noexcept {
        return Start({}, mode);
    }

    bool Restart(BtExecutionMode mode = BtExecutionMode::SingleRun) noexcept {
        return world.StartTree(brain, built, mode).IsOk();
    }

    // 활성 task가 name이 될 때까지 돌린다.
    bool Reaches(StringView name) noexcept {
        return world.RunUntil([&]() noexcept { return world.ActiveTasksAre(brain, name); });
    }

    uint32 Count(TestCall call) const noexcept {
        return tree.log.Count("T", call);
    }

    // task name이 돌릴 tree의 설명이 expected인지다.
    bool Describes(StringView name, StringView expected) noexcept {
        auto same = world.On(brain, [&](BehaviorTreeComponent& value) noexcept {
            bool matches = false;
            value.ForEachChildTask([&](const BtRuntimeTask& found, int32 instance) noexcept {
                String text(world.allocator);
                matches =
                    matches ||
                    (found.NodeName() == name &&
                     found.DescribeRuntimeValues(value, value.NodeMemory(found, instance), text)
                         .IsOk() &&
                     text.View() == expected);
            });
            return matches;
        });
        return same && same.Value();
    }

    // SetDynamicStateTree를 부른다. under가 있으면 그 이름의 composite 아래만 본다.
    bool SetDynamic(const tags::Tag& tag, SharedPtr<const BtStateTreeSetup> setup,
                    StringView under = {}) noexcept {
        auto set = world.On(brain, [&](BehaviorTreeComponent& value) noexcept {
            const BtRuntimeNode* const from =
                test::ai_bt_run::FindRuntimeNode(*value.RootTemplate(), under);
            return BtTaskRunDynamicStateTree::SetDynamicStateTree(
                value, tag, setup, static_cast<const BtRuntimeComposite*>(from));
        });
        return set && set.Value();
    }

    ActorTree tree;
    BehaviorAsset behavior;
    ProbeTask* task = nullptr;
    ObjectHandle main;
    ObjectHandle other;
    bool ready = false;
    SharedPtr<const BehaviorTreeTemplateSet> built;
    test::ai_bt_run::BtWorld world;
    ObjectHandle brain;
};

// templ을 frame마다 돌리는 묶음이다(실패하면 null).
inline SharedPtr<BtStateTreeSetup> MakeSetup(Allocator& allocator,
                                             SharedPtr<const StateTreeTemplate> templ) noexcept {
    auto made = SharedPtr<BtStateTreeSetup>::TryMake(allocator, allocator);
    if (!made || !templ) {
        return {};
    }

    made.Value()->templ = Move(templ);
    made.Value()->interval = 0.0f;
    return Move(made.Value());
}

} // namespace rocks::gameplay_state_tree_test

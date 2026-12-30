#pragma once

#include <Ai/Tests/BehaviorTreeTestSupport.h>

#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/BtTaskNode.generated.h>
#include <Ai/BehaviorTree/Composites/BtSelector.generated.h>
#include <Ai/BehaviorTree/Composites/BtSelector.h>
#include <Ai/BehaviorTree/Composites/BtSequence.generated.h>
#include <Ai/BehaviorTree/Composites/BtSequence.h>
#include <Ai/BehaviorTree/Composites/BtSimpleParallel.generated.h>
#include <Ai/BehaviorTree/Composites/BtSimpleParallel.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeAuxiliary.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeComposite.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeDecorator.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <AiTestFixtures/TestComposite.generated.h>
#include <AiTestFixtures/TestComposite.h>
#include <AiTestFixtures/TestMemoryShape.h>
#include <AiTestFixtures/TestNodeHooks.h>
#include <AiTestFixtures/TestService.generated.h>
#include <AiTestFixtures/TestService.h>
#include <AiTestFixtures/TestTask.generated.h>
#include <AiTestFixtures/TestTask.h>
#include <Core/Text/NamePool.h>
#include <Engine/Engine.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/AiMessage.h>
#include <Gameplay/Ai/BrainComponent.generated.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>

// behavior tree 실행 시험 공용 도우미다(Docs/Design/AiRuntime 4.13절·6.9절): 사건 mask,
// fixture 노드 만들기, 고정 delta로 Engine frame을 돌리는 World(BtWorld). 실행 시험 파일들이
// rocks::test::ai_bt_run 안의 파일 namespace에서 이름 그대로 쓴다.
namespace rocks::test {

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
ModuleLoader& ProcessModules() noexcept;

} // namespace rocks::test

namespace rocks::test::ai_bt_run {

inline constexpr double FrameSeconds = 1.0 / 60.0;
// 조건을 기다리는 프레임 상한이다(4초).
inline constexpr int MaxRunFrames = 240;
// 무작위 편차 시험의 seed다.
inline constexpr uint64 FirstSeed = 42;
inline constexpr uint64 OtherSeed = 7;
// 시간 비교 허용 폭(ms)이다(한 frame 남짓).
inline constexpr int32 FrameSlackMs = 20;

inline constexpr const char* StartFailedTemplate =
    "Behavior tree ({Asset}) can't be started: {Reason}";
inline constexpr const char* IncompatibleTemplate =
    "Behavior tree ({Asset}) uses blackboard ({Tree}) that isn't compatible with ({Component})";
inline constexpr const char* ReplacedTemplate = "Behavior tree ({Current}) is replaced by ({Next})";
inline constexpr const char* ForcedStopTemplate =
    "Behavior tree ({Asset}) stop was forced while tasks were aborting";
inline constexpr const char* LowerPriorityRestartTemplate =
    "Behavior tree ({Asset}) decorator ({Node}) requesting restart has lower priority than "
    "current task ({Task})";

// --- 사건 mask ---

inline constexpr uint32 ExecuteBit = ai_fixture::TestEventBit(ai_fixture::TestEventKind::Execute);
inline constexpr uint32 AbortBit = ai_fixture::TestEventBit(ai_fixture::TestEventKind::Abort);
inline constexpr uint32 FinishedBit =
    ai_fixture::TestEventBit(ai_fixture::TestEventKind::TaskFinished);
inline constexpr uint32 BecomeBit =
    ai_fixture::TestEventBit(ai_fixture::TestEventKind::BecomeRelevant);
inline constexpr uint32 CeaseBit =
    ai_fixture::TestEventBit(ai_fixture::TestEventKind::CeaseRelevant);
inline constexpr uint32 TickNodeBit = ai_fixture::TestEventBit(ai_fixture::TestEventKind::TickNode);
inline constexpr uint32 SearchBit =
    ai_fixture::TestEventBit(ai_fixture::TestEventKind::SearchStart);
inline constexpr uint32 ActivationBit =
    ai_fixture::TestEventBit(ai_fixture::TestEventKind::Activation);
inline constexpr uint32 DeactivationBit =
    ai_fixture::TestEventBit(ai_fixture::TestEventKind::Deactivation);
inline constexpr uint32 ProcessedBit =
    ai_fixture::TestEventBit(ai_fixture::TestEventKind::Processed);
inline constexpr uint32 ConditionBit =
    ai_fixture::TestEventBit(ai_fixture::TestEventKind::Condition);
inline constexpr uint32 AuxiliaryBits = BecomeBit | CeaseBit | TickNodeBit | SearchBit;

inline constexpr uint32 RelevantNotify =
    ai_fixture::TestNotifyBecomeRelevant | ai_fixture::TestNotifyCeaseRelevant;

inline int32 ResultDetail(BtNodeResult result) noexcept {
    return static_cast<int32>(result);
}

// mask 사건 줄이 기대와 같은지 본다(다르면 실제 줄을 실패로 남긴다).
inline void ExpectTrace(const ai_fixture::TestEventLog& events, uint32 mask, StringView expected,
                        int line) noexcept {
    const ai_fixture::TestEventLog::Trace trace = events.Describe(mask);
    if (events.Overflowed() || !(trace.View() == expected)) {
        RecordFailure(trace.CString(), __FILE__, line);
    }
}

// --- 트리 만들기 ---

inline ObjectHandle MakeTask(ai_bt_test::TreeEnv& scene, ObjectHandle tree, StringView name,
                             uint32 notify = 0) noexcept {
    const ObjectHandle task = scene.Node<ai_fixture::TestTask>(tree, name);
    ai_fixture::TestTask* data = scene.Get<ai_fixture::TestTask>(task);
    if (data != nullptr) {
        data->notify = notify;
    }

    return task;
}

inline ObjectHandle MakeService(ai_bt_test::TreeEnv& scene, ObjectHandle tree, StringView name,
                                float interval, float deviation, uint32 notify = 0) noexcept {
    const ObjectHandle service = scene.Node<ai_fixture::TestService>(tree, name);
    ai_fixture::TestService* data = scene.Get<ai_fixture::TestService>(service);
    if (data != nullptr) {
        data->interval = interval;
        data->randomDeviation = deviation;
        data->notify = notify;
    }

    return service;
}

inline ObjectHandle MakeDecorator(ai_bt_test::TreeEnv& scene, ObjectHandle tree, StringView name,
                                  BtFlowAbortMode mode = BtFlowAbortMode::None,
                                  uint32 notify = 0) noexcept {
    const ObjectHandle decorator = scene.Node<ai_fixture::TestDecorator>(tree, name);
    ai_fixture::TestDecorator* data = scene.Get<ai_fixture::TestDecorator>(decorator);
    if (data != nullptr) {
        data->flowAbortMode = mode;
        data->notify = notify;
    }

    return decorator;
}

inline void SetMemory(ai_bt_test::TreeEnv& scene, ObjectHandle node, uint32 bytes) noexcept {
    if (auto* task = scene.Get<ai_fixture::TestTask>(node); task != nullptr) {
        task->memorySize = bytes;
    } else if (auto* decorator = scene.Get<ai_fixture::TestDecorator>(node); decorator != nullptr) {
        decorator->memorySize = bytes;
    } else if (auto* service = scene.Get<ai_fixture::TestService>(node); service != nullptr) {
        service->memorySize = bytes;
    } else if (auto* composite = scene.Get<ai_fixture::TestComposite>(node); composite != nullptr) {
        composite->memorySize = bytes;
    }
}

// 시험 노드 이름의 실행 노드다(없으면 null).
inline const BtRuntimeNode* FindRuntimeNode(const BehaviorTreeTemplate& tree,
                                            StringView name) noexcept {
    for (usize index = 0; index < tree.NodeCount(); ++index) {
        if (tree.Node(index)->NodeName() == name) {
            return tree.Node(index);
        }
    }

    return nullptr;
}

// --- World ---

struct BtWorld {
    BtWorld() noexcept {
        game.timeStep = {FrameSeconds, 0.25, 8};
        game.defaultMap.name = "Field";
        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = FrameSeconds;
    }

    Result<void> Start() noexcept {
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(*memory, *memory, game);
        if (!madeClient) {
            return Result<void>::Failure(madeClient.Error());
        }

        client = Move(madeClient.Value());
        config.client = client.Get();
        auto madeEngine = UniquePtr<Engine>::TryMake(*memory, *memory);
        if (!madeEngine) {
            return Result<void>::Failure(madeEngine.Error());
        }

        engine = Move(madeEngine.Value());
        return engine->Initialize(config);
    }

    ~BtWorld() {
        if (engine) {
            CHECK(engine->Shutdown().IsOk());
        }

        engine.Reset();
        client.Reset();
    }

    World& Current() noexcept {
        auto world = client->WithInstance([](GameInstance& instance) noexcept {
            return reinterpret_cast<uptr>(instance.CurrentWorld());
        });
        return *reinterpret_cast<World*>(world.Value());
    }

    void Frames(int count) noexcept {
        for (int index = 0; index < count; ++index) {
            CHECK(engine->RunFrame());
        }
    }

    // done이 참이 될 때까지 frame을 돌린다(상한이면 거짓).
    template <class Predicate>
    bool RunUntil(Predicate&& done, int limit = MaxRunFrames) noexcept {
        for (int frame = 0; frame < limit; ++frame) {
            if (done()) {
                return true;
            }

            Frames(1);
        }

        return done();
    }

    // 새 Actor에 BehaviorTreeComponent를 붙인다(withBlackboard면 BlackboardComponent를 먼저).
    ObjectHandle SpawnBrain(bool withBlackboard = false) noexcept {
        auto actor = Current().SpawnActor<Actor>();
        return actor ? AddBrain(actor.Value(), withBlackboard) : ObjectHandle{};
    }

    ObjectHandle AddBrain(ObjectHandle actor, bool withBlackboard = false) noexcept {
        World& world = Current();
        if (withBlackboard && !world.AddComponent<BlackboardComponent>(actor)) {
            return {};
        }

        auto added = world.AddComponent<BehaviorTreeComponent>(actor);
        return added ? added.Value() : ObjectHandle{};
    }

    template <class Function>
    auto On(ObjectHandle brain, Function&& function) noexcept {
        return Current().With<BehaviorTreeComponent>(brain, Forward<Function>(function));
    }

    Result<void> StartTree(ObjectHandle brain, const SharedPtr<const BehaviorTreeTemplateSet>& set,
                           BtExecutionMode mode = BtExecutionMode::Looped) noexcept {
        return On(brain, [&](BehaviorTreeComponent& value) noexcept {
            return value.StartTree(set, mode);
        });
    }

    void StopTree(ObjectHandle brain, BtStopMode mode = BtStopMode::Safe) noexcept {
        CHECK(On(brain, [mode](BehaviorTreeComponent& value) noexcept { value.StopTree(mode); }));
    }

    void RestartTree(ObjectHandle brain) noexcept {
        CHECK(On(brain, [](BehaviorTreeComponent& value) noexcept { value.RestartTree(); }));
    }

    bool Started(ObjectHandle brain) noexcept {
        auto started = On(brain, [](BehaviorTreeComponent& value) noexcept {
            return value.TreeHasBeenStarted();
        });
        return started && started.Value();
    }

    bool Ticking(ObjectHandle brain) noexcept {
        auto ticking =
            On(brain, [](BehaviorTreeComponent& value) noexcept { return value.IsTickEnabled(); });
        return ticking && ticking.Value();
    }

    // 실행 중인 트리 노드 name의 memory 앞 칸 수다(없으면 Max).
    uint32 Counter(ObjectHandle brain, StringView name) noexcept {
        auto counter = On(brain, [&](BehaviorTreeComponent& value) noexcept {
            const BehaviorTreeTemplate* tree = value.RootTemplate();
            const BtRuntimeNode* node = tree != nullptr ? FindRuntimeNode(*tree, name) : nullptr;
            const int32 instance = node != nullptr ? value.FindInstanceContainingNode(*node) : -1;
            const uint8* memory = instance >= 0 ? value.NodeMemory(*node, instance) : nullptr;
            return memory != nullptr ? ai_fixture::ReadTestCounter(memory)
                                     : NumericLimits<uint32>::Max();
        });
        return counter ? counter.Value() : NumericLimits<uint32>::Max();
    }

    // 보조 노드 name이 활성 목록에 있는가.
    bool AuxActive(ObjectHandle brain, StringView name) noexcept {
        auto active = On(brain, [&](BehaviorTreeComponent& value) noexcept {
            const BehaviorTreeTemplate* tree = value.RootTemplate();
            const BtRuntimeNode* node = tree != nullptr ? FindRuntimeNode(*tree, name) : nullptr;
            return node != nullptr &&
                   (node->Kind() == BtRuntimeNodeKind::Decorator ||
                    node->Kind() == BtRuntimeNodeKind::Service) &&
                   value.IsAuxNodeActive(*static_cast<const BtRuntimeAuxiliary*>(node));
        });
        return active && active.Value();
    }

    // 실행 중인 트리 decorator name의 ConditionalFlowAbort를 부른다(찾았는가).
    bool FlowAbort(ObjectHandle brain, StringView name,
                   BtDecoratorAbortRequest request =
                       BtDecoratorAbortRequest::ConditionResultChanged) noexcept {
        auto called = On(brain, [&](BehaviorTreeComponent& value) noexcept {
            const BehaviorTreeTemplate* tree = value.RootTemplate();
            const BtRuntimeNode* node = tree != nullptr ? FindRuntimeNode(*tree, name) : nullptr;
            if (node == nullptr || node->Kind() != BtRuntimeNodeKind::Decorator) {
                return false;
            }

            static_cast<const BtRuntimeDecorator*>(node)->ConditionalFlowAbort(value, request);
            return true;
        });
        return called && called.Value();
    }

    // 실행 중인 트리 task name의 상태다(없으면 Inactive).
    BtTaskStatus Status(ObjectHandle brain, StringView name) noexcept {
        auto status = On(brain, [&](BehaviorTreeComponent& value) noexcept {
            const BehaviorTreeTemplate* tree = value.RootTemplate();
            const BtRuntimeNode* node = tree != nullptr ? FindRuntimeNode(*tree, name) : nullptr;
            return node != nullptr && node->Kind() == BtRuntimeNodeKind::Task
                       ? value.TaskStatus(*static_cast<const BtRuntimeTask*>(node))
                       : BtTaskStatus::Inactive;
        });
        return status ? status.Value() : BtTaskStatus::Inactive;
    }

    // DescribeActiveTasks가 expected와 같은가.
    bool ActiveTasksAre(ObjectHandle brain, StringView expected) noexcept {
        auto same = On(brain, [&](BehaviorTreeComponent& value) noexcept {
            String text(allocator);
            return value.DescribeActiveTasks(text).IsOk() && text.View() == expected;
        });
        return same && same.Value();
    }

    Name Intern(StringView text) noexcept {
        NamePool* names = Current().Objects().Names();
        auto interned =
            names != nullptr ? names->TryIntern(text) : Result<Name>::Failure(ErrorCode::NotReady);
        return interned ? interned.Value() : Name{};
    }

    SystemAllocator allocator;
    // Engine과 World가 쓰는 메모리다. World보다 오래 쥘 것이 있으면 Start 전에 바꾼다.
    Allocator* memory = &allocator;
    GameInstanceConfig game;
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
};

// name 노드의 TickNode 기록 시간(ms)들이다.
struct TickTimes {
    static constexpr usize Capacity = 64;

    bool operator==(const TickTimes& other) const noexcept {
        if (count != other.count) {
            return false;
        }

        for (usize index = 0; index < count; ++index) {
            if (values[index] != other.values[index]) {
                return false;
            }
        }

        return true;
    }

    int32 values[Capacity]{};
    usize count = 0;
};

inline TickTimes CollectTickTimes(const ai_fixture::TestEventLog& events,
                                  StringView name) noexcept {
    TickTimes times;
    for (usize index = 0; index < events.Count() && times.count < TickTimes::Capacity; ++index) {
        const ai_fixture::TestEventLog::Event& event = events.At(index);
        if (event.kind == ai_fixture::TestEventKind::TickNode && event.Node() == name) {
            times.values[times.count++] = event.detail;
        }
    }

    return times;
}

} // namespace rocks::test::ai_bt_run

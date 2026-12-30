#pragma once

#include <AssetRuntime/Tests/AssetTestSupport.h>

#include <Ai/AiModule.h>
#include <Ai/BehaviorTree/BehaviorTree.generated.h>
#include <Ai/BehaviorTree/BehaviorTree.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplateSet.h>
#include <Ai/BehaviorTree/BtAuxiliaryNode.generated.h>
#include <Ai/BehaviorTree/BtCompositeNode.generated.h>
#include <Ai/BehaviorTree/BtDecorator.generated.h>
#include <Ai/BehaviorTree/BtDecoratorLogic.generated.h>
#include <Ai/BehaviorTree/BtNode.generated.h>
#include <Ai/BehaviorTree/BtService.generated.h>
#include <Ai/BehaviorTree/BtTaskNode.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunBehavior.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunBehavior.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunBehaviorDynamic.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunBehaviorDynamic.h>
#include <Ai/Blackboard/BlackboardData.generated.h>
#include <Ai/Blackboard/BlackboardData.h>
#include <AiTestFixtures/TestControl.h>
#include <AiTestFixtures/TestDecorator.generated.h>
#include <AiTestFixtures/TestDecorator.h>
#include <AiTestFixtures/TestEventLog.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Meta/GeneratedType.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <string.h>

// behavior tree 시험 공용 환경이다(Docs/Design/AiRuntime 3.9절·4.13절): 로그 기록, Ai와 fixture
// 노드 타입을 등록한 에셋 환경(트리·노드·blackboard 만들기, template 묶음 짓기), 시험 노드의 호출
// 기록(TestEventLog)·조종 값(TestControl) 연결.
namespace rocks::ai_bt_test {

// 패키지 id다(FixedId 하위 값).
inline constexpr uint64 TreeIdBase = 0x6100;
inline constexpr uint64 BoardIdBase = 0x6200;
inline constexpr usize NodeNameCapacity = 64;

// --- 로그 기록 ---

class TreeLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 64;
    static constexpr usize TextBytes = 256;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (count < MaxRecords) {
            levels[count] = event.level;
            const usize bytes = event.messageTemplate.ByteCount() < TextBytes - 1
                                    ? event.messageTemplate.ByteCount()
                                    : TextBytes - 1;
            memcpy(templates[count], event.messageTemplate.Data(), bytes);
            templates[count][bytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 Count(LogLevel level, const char* text) const noexcept {
        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            if (levels[index] == level && strcmp(templates[index], text) == 0) {
                ++matches;
            }
        }

        return matches;
    }

    LogLevel levels[MaxRecords]{};
    char templates[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

// 시험 동안 Manual LogSystem에 capture를 붙여 설치한다(앞 시험이 남긴 알림은 버리는 설치로 비운다).
struct TreeLogs {
    TreeLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count(LogLevel level, const char* text) noexcept {
        (void)logs.Pump();
        return capture.Count(level, text);
    }

    SystemAllocator allocator;
    TreeLogCapture capture;
    LogSystem logs;
};

// --- 에셋 만들기 ---

// Ai와 fixture 노드 타입을 등록한 에셋 환경이다. 노드는 트리 에셋 하위 객체다. 시험 노드는 만들 때
// 생존 수(live)·호출 기록(events)·조종 값(control)을 이 환경에 잇는다.
struct TreeEnv {
    // Ai와 fixture 모듈 타입을 등록한다(BehaviorTreeTestSupport.cpp — 모듈 생성 헤더는 번역 단위만
    // include한다).
    TreeEnv() noexcept;

    Name N(StringView text) noexcept {
        auto interned = env.names.TryIntern(text);
        return interned ? interned.Value() : Name{};
    }

    // id 패키지(packageKind — 기본 에디터)와 그 대표 에셋 T를 만든다. name은 에셋의 이름이다.
    template <class T>
    ObjectHandle MakeAsset(uint64 id, StringView name = "") noexcept {
        auto made = NewPackage(registry, access, asset_test::FixedId(id), packageKind);
        if (!made) {
            return {};
        }

        const ObjectHandle package = made.Value().Handle();
        if (!packages.TryPushBack(Move(made.Value()))) {
            return {};
        }

        return asset_test::Make<T>(registry, GeneratedType<T>::Id(), package, name);
    }

    ObjectHandle Tree(uint64 id) noexcept {
        return MakeAsset<BehaviorTree>(TreeIdBase + id);
    }

    ObjectHandle Board(uint64 id) noexcept {
        return MakeAsset<BlackboardData>(BoardIdBase + id);
    }

    // 트리 하위 객체 노드 T를 만든다(이름은 트리 안에서 고유한 번호).
    template <class T>
    ObjectHandle Node(ObjectHandle tree) noexcept {
        char name[NodeNameCapacity];
        const usize length = FormatNodeName(name, ++nodeCounter);
        const ObjectHandle node =
            asset_test::Make<T>(registry, GeneratedType<T>::Id(), tree, StringView(name, length));
        T* data = Get<T>(node);
        if (data == nullptr) {
            return node;
        }

        if constexpr (requires(T& value) { value.liveCounter; }) {
            data->liveCounter = &live;
        }

        if constexpr (requires(T& value) { value.eventLog; }) {
            data->eventLog = &events;
        }

        if constexpr (requires(T& value) { value.control; }) {
            data->control = &control;
        }

        return node;
    }

    // 이름(nodeName — 호출 기록·조종 값의 열쇠)을 붙인 노드 T를 만든다.
    template <class T>
    ObjectHandle Node(ObjectHandle tree, StringView nodeName) noexcept {
        const ObjectHandle node = Node<T>(tree);
        T* data = Get<T>(node);
        if (data == nullptr || !data->nodeName.TryAssign(nodeName)) {
            return {};
        }

        return node;
    }

    static usize FormatNodeName(char (&out)[NodeNameCapacity], uint32 number) noexcept {
        const char prefix[] = "Node";
        usize length = 0;
        for (const char letter : prefix) {
            if (letter != 0) {
                out[length++] = letter;
            }
        }

        char digits[16];
        usize count = 0;
        do {
            digits[count++] = static_cast<char>('0' + number % 10);
            number /= 10;
        } while (number != 0);

        while (count != 0) {
            out[length++] = digits[--count];
        }

        return length;
    }

    template <class T>
    T* Get(ObjectHandle handle) noexcept {
        return asset_test::Pointer<T>(registry, handle);
    }

    bool SetRoot(ObjectHandle tree, ObjectHandle root) noexcept {
        return asset_test::WithBorrow<BehaviorTree>(
            registry, tree, [&](BehaviorTree& data) noexcept {
                return registry.SetReference(access, tree, data.rootNode, root).IsOk();
            });
    }

    bool SetBoard(ObjectHandle tree, ObjectHandle board) noexcept {
        return asset_test::WithBorrow<BehaviorTree>(
            registry, tree, [&](BehaviorTree& data) noexcept {
                return registry.SetReference(access, tree, data.blackboardAsset, board).IsOk();
            });
    }

    bool AddChild(ObjectHandle composite, ObjectHandle child) noexcept {
        return asset_test::WithBorrow<BtCompositeNode>(
            registry, composite, [&](BtCompositeNode& data) noexcept {
                return registry.AddReference(access, composite, data.children, child).IsOk();
            });
    }

    // owner(BtCompositeNode 또는 BtTaskNode)에 service를 더한다.
    template <class Owner>
    bool AddService(ObjectHandle owner, ObjectHandle service) noexcept {
        return asset_test::WithBorrow<Owner>(registry, owner, [&](Owner& data) noexcept {
            return registry.AddReference(access, owner, data.services, service).IsOk();
        });
    }

    // owner(BtCompositeNode 또는 BtTaskNode)로 들어가는 가지에 decorator를 더한다.
    template <class Owner>
    bool AddDecorator(ObjectHandle owner, ObjectHandle decorator) noexcept {
        return asset_test::WithBorrow<Owner>(registry, owner, [&](Owner& data) noexcept {
            return registry.AddReference(access, owner, data.decorators, decorator).IsOk();
        });
    }

    template <class Owner>
    bool AddOp(ObjectHandle owner, BtDecoratorLogicOp operation, uint16 number) noexcept {
        Owner* data = Get<Owner>(owner);
        if (data == nullptr) {
            return false;
        }

        BtDecoratorLogic op;
        op.operation = operation;
        op.number = number;
        return data->decoratorOps.TryPushBack(op).IsOk();
    }

    bool SetSubtree(ObjectHandle task, ObjectHandle subtree) noexcept {
        return asset_test::WithBorrow<BtTaskRunBehavior>(
            registry, task, [&](BtTaskRunBehavior& data) noexcept {
                return registry.SetReference(access, task, data.behaviorAsset, subtree).IsOk();
            });
    }

    bool SetDefaultSubtree(ObjectHandle task, ObjectHandle subtree) noexcept {
        return asset_test::WithBorrow<BtTaskRunBehaviorDynamic>(
            registry, task, [&](BtTaskRunBehaviorDynamic& data) noexcept {
                return registry.SetReference(access, task, data.defaultBehaviorAsset, subtree)
                    .IsOk();
            });
    }

    // decorator를 flowAbortMode로 만든다.
    ObjectHandle Decorator(ObjectHandle tree, BtFlowAbortMode mode) noexcept {
        const ObjectHandle decorator = Node<ai_fixture::TestDecorator>(tree);
        ai_fixture::TestDecorator* data = Get<ai_fixture::TestDecorator>(decorator);
        if (data == nullptr) {
            return {};
        }

        data->flowAbortMode = mode;
        return decorator;
    }

    // name·kind key를 blackboard에 더한다.
    bool AddKey(ObjectHandle board, StringView name, BlackboardKeyKind kind) noexcept {
        BlackboardData* data = Get<BlackboardData>(board);
        if (data == nullptr) {
            return false;
        }

        auto added = data->keys.TryEmplaceBack(env.allocator);
        if (!added) {
            return false;
        }

        added.Value()->entryName = N(name);
        added.Value()->keyType.kind = kind;
        return true;
    }

    Result<SharedPtr<const BehaviorTreeTemplateSet>> Build(ObjectHandle tree) noexcept {
        return BuildBehaviorTreeTemplates(registry, access, tree, env.allocator);
    }

    asset_test::AssetEnv env;
    ObjectRegistry& registry;
    ObjectAccessContext access;
    Array<RootRef<Package>> packages;
    uint32 nodeCounter = 0;
    // 살아 있는 시험 실행 노드 수다(시험 노드가 센다).
    int32 live = 0;
    // 시험 노드의 호출 기록·조종 값이다.
    ai_fixture::TestEventLog events;
    ai_fixture::TestControl control;
    // 새 패키지 종류다(쿠킹 장면 시험은 Cooked).
    PackageKind packageKind = PackageKind::Editor;
    bool registered = false;
};

inline bool Is(StringView actual, StringView expected) noexcept {
    return actual == expected;
}

} // namespace rocks::ai_bt_test

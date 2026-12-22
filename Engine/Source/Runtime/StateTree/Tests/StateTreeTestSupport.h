#pragma once

#include <AssetRuntime/Tests/AssetTestSupport.h>

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Meta/GeneratedType.h>
#include <Platform/Fatal.h>
#include <StateTree/StateTree.generated.h>
#include <StateTree/StateTree.h>
#include <StateTree/Runtime/StateTreeRuntimeCondition.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>
#include <StateTree/StateTreeCompactParameters.generated.h>
#include <StateTree/StateTreeCompiler.h>
#include <StateTree/StateTreeCondition.generated.h>
#include <StateTree/StateTreeConsideration.generated.h>
#include <StateTree/StateTreeEvaluator.generated.h>
#include <StateTree/StateTreeModule.h>
#include <StateTree/StateTreeNode.generated.h>
#include <StateTree/StateTreeSchema.generated.h>
#include <StateTree/StateTreeState.generated.h>
#include <StateTree/StateTreeState.h>
#include <StateTree/StateTreeTask.generated.h>
#include <StateTree/StateTreeTransition.generated.h>
#include <StateTree/StateTreeTransition.h>
#include <StateTreeTestFixtures/TestCondition.generated.h>
#include <StateTreeTestFixtures/TestCondition.h>
#include <StateTreeTestFixtures/TestEvaluator.generated.h>
#include <StateTreeTestFixtures/TestEvaluator.h>
#include <StateTreeTestFixtures/TestEvaluatorNoInstance.generated.h>
#include <StateTreeTestFixtures/TestEvaluatorNoInstance.h>
#include <StateTreeTestFixtures/TestSchema.generated.h>
#include <StateTreeTestFixtures/TestSchema.h>
#include <StateTreeTestFixtures/TestStrongTask.generated.h>
#include <StateTreeTestFixtures/TestStrongTask.h>
#include <StateTreeTestFixtures/TestStateTask.generated.h>
#include <StateTreeTestFixtures/TestStateTask.h>
#include <StateTreeTestFixtures/TestTaskInstanceData.generated.h>
#include <StateTreeTestFixtures/TestTaskInstanceData.h>
#include <StateTreeTestFixtures/TestTaskNoInstance.generated.h>
#include <StateTreeTestFixtures/TestTaskNoInstance.h>
#include <TestSupport/Test.h>
#include <string.h>

// StateTree 시험 공용 환경이다(Docs/Design/StateTree 3.10절): 로그 기록, 생존 수를 세고 실패를 넣는
// allocator, StateTree와 fixture 노드 타입을 등록한 에셋 환경(트리·상태·전환·노드 만들기와 잇기).
namespace rocks::state_tree_test {

// 트리 패키지 id다(FixedId 하위 값).
inline constexpr uint64 TreeIdBase = 0x5300;
inline constexpr usize ObjectNameCapacity = 32;

// --- 로그 기록 ---

class TreeLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 128;
    static constexpr usize TextBytes = 256;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (count < MaxRecords) {
            levels[count] = event.level;
            const usize bytes = event.messageTemplate.ByteCount() < TextBytes - 1
                                    ? event.messageTemplate.ByteCount()
                                    : TextBytes - 1;
            memcpy(templates[count], event.messageTemplate.Data(), bytes);
            templates[count][bytes] = 0;
            const usize messageBytes = event.message.ByteCount() < TextBytes - 1
                                           ? event.message.ByteCount()
                                           : TextBytes - 1;
            memcpy(messages[count], event.message.Data(), messageBytes);
            messages[count][messageBytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    // 서식된 본문에 fragment가 든 level 기록 수다(인자 확인 — 겹친 id의 Kind 등).
    uint32 CountContaining(LogLevel level, const char* fragment) const noexcept {
        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            if (levels[index] == level && strstr(messages[index], fragment) != nullptr) {
                ++matches;
            }
        }

        return matches;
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
    char messages[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

// 시험 동안 Manual LogSystem에 capture를 붙여 설치한다(앞 시험이 남긴 알림은 버리는 설치로 비운다).
// minimum 아래 수준은 모으지 않는다(capture 기록 수 상한 — 실패를 되풀이하는 시험은 Warning).
struct TreeLogs {
    TreeLogs() noexcept : TreeLogs(LogLevel::Debug) {
    }

    explicit TreeLogs(LogLevel minimum) noexcept : logs(allocator, MakeConfig(minimum)) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig(LogLevel minimum) noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = minimum;
        return config;
    }

    uint32 Count(LogLevel level, const char* text) noexcept {
        (void)logs.Pump();
        return capture.Count(level, text);
    }

    uint32 CountContaining(LogLevel level, const char* fragment) noexcept {
        (void)logs.Pump();
        return capture.CountContaining(level, fragment);
    }

    SystemAllocator allocator;
    TreeLogCapture capture;
    LogSystem logs;
};

// --- allocator ---

// 살아 있는 블록 수를 세고 정한 번째 할당부터 실패하는 allocator다(실패 뒤 누수 확인).
class TreeLiveAllocator final : public Allocator {
public:
    explicit TreeLiveAllocator(Allocator& inner) noexcept : inner_(inner) {
    }

    // oneBasedAttempt번째 할당부터 모두 실패한다(0이면 실패하지 않는다). 시도 수를 0으로 되돌린다.
    void FailFrom(uint64 oneBasedAttempt) noexcept {
        attempts = 0;
        failFrom_ = oneBasedAttempt;
        failOnce_ = false;
    }

    // oneBasedAttempt번째 할당 하나만 실패한다(뒤따르는 동작이 그대로 도는지 볼 때).
    void FailOnce(uint64 oneBasedAttempt) noexcept {
        FailFrom(oneBasedAttempt);
        failOnce_ = true;
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        ++attempts;
        if (failFrom_ != 0 && (failOnce_ ? attempts == failFrom_ : attempts >= failFrom_)) {
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        auto made = inner_.Allocate(bytes, alignment, tag);
        if (made && made.Value() != nullptr) {
            ++live;
        }

        return made;
    }

    Result<void> Deallocate(void* address) noexcept override {
        if (address != nullptr) {
            --live;
        }

        return inner_.Deallocate(address);
    }

    uint64 attempts = 0;
    int64 live = 0;

private:
    Allocator& inner_;
    uint64 failFrom_ = 0;
    bool failOnce_ = false;
};

// --- 에셋 만들기 ---

// StateTree와 fixture 노드 타입을 등록한 에셋 환경이다. 상태·전환·노드는 트리 에셋 하위 객체다.
// 시험 노드는 만들 때 생존 수(live)를 이 환경에 잇는다. id는 만들 때마다 새로 준다.
struct TreeScene {
    // StateTree와 fixture 모듈 타입을 등록한다(StateTreeTestSupport.cpp — 모듈 생성 헤더는 번역
    // 단위만 include한다). kind는 Tree가 만드는 패키지의 종류다.
    explicit TreeScene(PackageKind kind = PackageKind::Editor) noexcept;

    Name N(StringView text) noexcept {
        auto interned = env.names.TryIntern(text);
        return interned ? interned.Value() : Name{};
    }

    Guid NextId() noexcept {
        return Guid{0x5354000000000000ull, ++idCounter};
    }

    // id 패키지와 그 대표 StateTree 에셋을 만든다. 모든 fixture 노드를 받는 시험 스키마(이름
    // Schema)를 붙인다(Docs/Design/StateTree 6.7절).
    ObjectHandle Tree(uint64 id) noexcept {
        return Tree(id, GeneratedType<state_tree_fixture::TestSchema>::Id());
    }

    // 위와 같고 스키마 클래스가 schemaType이다(빈 값이면 스키마를 붙이지 않는다).
    ObjectHandle Tree(uint64 id, TypeId schemaType) noexcept {
        auto made = NewPackage(registry, access, asset_test::FixedId(TreeIdBase + id), packageKind);
        if (!made) {
            return {};
        }

        const ObjectHandle package = made.Value().Handle();
        if (!packages.TryPushBack(Move(made.Value()))) {
            return {};
        }

        const ObjectHandle tree =
            asset_test::Make<StateTree>(registry, GeneratedType<StateTree>::Id(), package, "");
        if (tree.IsNull() || schemaType == TypeId{}) {
            return tree;
        }

        const ObjectHandle schema =
            asset_test::Make<state_tree_fixture::TestSchema>(registry, schemaType, tree, "Schema");
        if (schema.IsNull()) {
            return {};
        }

        const bool attached =
            asset_test::WithBorrow<StateTree>(registry, tree, [&](StateTree& data) noexcept {
                return registry.SetReference(access, tree, data.schema, schema).IsOk();
            });
        return attached ? tree : ObjectHandle{};
    }

    // 트리의 시험 스키마다(TestOtherSchema도 TestSchema다).
    state_tree_fixture::TestSchema* Schema(ObjectHandle tree) noexcept {
        StateTree* data = Get<StateTree>(tree);
        return data != nullptr ? Get<state_tree_fixture::TestSchema>(data->schema.Handle())
                               : nullptr;
    }

    // 트리 하위 객체 T를 만든다(객체 이름은 트리 안에서 고유한 번호 O_N — 숫자 접미사라 큰 시험도
    // 이름 pool entry 하나만 쓴다).
    template <class T>
    ObjectHandle Sub(ObjectHandle tree) noexcept {
        char name[ObjectNameCapacity];
        const usize length = FormatObjectName(name, ++objectCounter);
        return asset_test::Make<T>(registry, GeneratedType<T>::Id(), tree,
                                   StringView(name, length));
    }

    // 이름 name·종류 type의 상태를 만든다(새 id).
    ObjectHandle State(ObjectHandle tree, StringView name,
                       StateTreeStateType type = StateTreeStateType::State) noexcept {
        const ObjectHandle state = Sub<StateTreeState>(tree);
        StateTreeState* data = Get<StateTreeState>(state);
        if (data == nullptr) {
            return {};
        }

        data->name = N(name);
        data->type = type;
        data->id = NextId();
        return state;
    }

    // 노드 T를 만든다(새 id, 이름이 있으면 name, 생존 수 칸).
    template <class T>
    ObjectHandle Node(ObjectHandle tree, StringView name = StringView()) noexcept {
        const ObjectHandle node = Sub<T>(tree);
        T* data = Get<T>(node);
        if (data == nullptr) {
            return {};
        }

        data->id = NextId();
        if (!name.IsEmpty()) {
            data->name = N(name);
        }

        // 표준 노드에는 생존 수 칸이 없다.
        if constexpr (requires { data->liveCounter; }) {
            data->liveCounter = &live;
        }

        return node;
    }

    // trigger·대상 종류의 전환을 만든다(GotoState면 target 상태 id를 대상으로 한다).
    ObjectHandle Transition(ObjectHandle tree, StateTreeTransitionTrigger trigger,
                            StateTreeTransitionType type,
                            ObjectHandle target = ObjectHandle{}) noexcept {
        const ObjectHandle transition = Sub<StateTreeTransition>(tree);
        StateTreeTransition* data = Get<StateTreeTransition>(transition);
        if (data == nullptr) {
            return {};
        }

        data->id = NextId();
        data->trigger = trigger;
        data->state.linkType = type;
        if (!target.IsNull()) {
            const StateTreeState* state = Get<StateTreeState>(target);
            if (state == nullptr) {
                return {};
            }

            data->state.id = state->id;
        }

        return transition;
    }

    // owner의 참조 배열 field에 item을 더한다(빈 handle도 넣는다).
    template <class Owner, class Item>
    bool Add(ObjectHandle owner, ObjectRefArray<Item> Owner::* field, ObjectHandle item) noexcept {
        return asset_test::WithBorrow<Owner>(registry, owner, [&](Owner& data) noexcept {
            return registry.AddReference(access, owner, data.*field, item).IsOk();
        });
    }

    bool AddRoot(ObjectHandle tree, ObjectHandle state) noexcept {
        return Add(tree, &StateTree::subTrees, state);
    }

    bool AddChild(ObjectHandle parent, ObjectHandle child) noexcept {
        return Add(parent, &StateTreeState::children, child);
    }

    bool AddTask(ObjectHandle state, ObjectHandle task) noexcept {
        return Add(state, &StateTreeState::tasks, task);
    }

    bool AddEnterCondition(ObjectHandle state, ObjectHandle condition) noexcept {
        return Add(state, &StateTreeState::enterConditions, condition);
    }

    bool AddTransition(ObjectHandle state, ObjectHandle transition) noexcept {
        return Add(state, &StateTreeState::transitions, transition);
    }

    bool AddCondition(ObjectHandle transition, ObjectHandle condition) noexcept {
        return Add(transition, &StateTreeTransition::conditions, condition);
    }

    template <class T>
    T* Get(ObjectHandle handle) noexcept {
        return asset_test::Pointer<T>(registry, handle);
    }

    Result<SharedPtr<const StateTreeTemplate>> Build(ObjectHandle tree) noexcept {
        return BuildStateTreeTemplate(registry, access, tree, env.allocator);
    }

    static usize FormatObjectName(char (&out)[ObjectNameCapacity], uint32 number) noexcept {
        usize length = 0;
        out[length++] = 'O';
        out[length++] = '_';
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

    asset_test::AssetEnv env;
    ObjectRegistry& registry;
    ObjectAccessContext access;
    Array<RootRef<Package>> packages;
    uint32 objectCounter = 0;
    uint64 idCounter = 0;
    // 살아 있는 시험 실행 노드 수다(시험 노드가 센다).
    int32 live = 0;
    bool registered = false;
    PackageKind packageKind;
};

} // namespace rocks::state_tree_test

#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <GameplayTasks/GameplayResourceSet.h>
#include <GameplayTasks/GameplayTask.h>
#include <GameplayTasks/GameplayTaskAllocator.h>
#include <GameplayTasks/GameplayTasksComponent.generated.h>
#include <GameplayTasks/GameplayTasksComponent.h>
#include <GameplayTasks/GameplayTasksModule.h>
#include <GameplayTasks/Tasks/GameplayTaskClaimResource.h>
#include <Object/NativeClass.h>
#include <Platform/Fatal.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/World.h>
#include <string.h>

// gameplay task 시험이다(Docs/Design/AiRuntime 7.10절, AI3a): 자원 집합, InitTask·owner hook, 관리
// 없는 task, 우선순위 대기열(멈춤·다시 시작·삽입 자리·취소·바로 끝남), event 반복 상한, 주장 자원
// Event, Tick task, RunGameplayTask 결과, 찾기·owner 끝내기, component 해제와 끊긴 task, 만들기
// 실패.
namespace rocks::test {

namespace gameplay_tasks_component_tests_file {

namespace {

constexpr GameplayTaskResourceId ResourceA{0};
constexpr GameplayTaskResourceId ResourceB{1};
constexpr GameplayTaskResourceId ResourceHigh{15};
constexpr GameplayTaskResourceId ResourceOutOfRange{16};
constexpr uint8 LowPriority = 10;
constexpr uint8 HighPriority = 200;
constexpr double FrameSeconds = 1.0 / 60.0;
constexpr const char* OutOfRangeTemplate =
    "Gameplay task resource id {Id} is out of range (max {Max})";
constexpr const char* QueueEventTemplate =
    "Gameplay tasks could not queue a task event ({Task}): {Error}";
constexpr const char* IterationTemplate =
    "Gameplay tasks exceeded {Max} task event iterations; the remaining events are dropped";

// Error 로그 template을 센다.
class TaskLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 32;
    static constexpr usize TextBytes = 160;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Error && count < MaxRecords) {
            const usize bytes = event.messageTemplate.ByteCount() < TextBytes - 1
                                    ? event.messageTemplate.ByteCount()
                                    : TextBytes - 1;
            memcpy(templates[count], event.messageTemplate.Data(), bytes);
            templates[count][bytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 Count(const char* text) const noexcept {
        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            if (strcmp(templates[index], text) == 0) {
                ++matches;
            }
        }

        return matches;
    }

    char templates[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

// 시험 동안 Manual LogSystem에 capture를 붙여 설치한다.
struct TaskLogs {
    TaskLogs() noexcept : logs(allocator, MakeConfig()) {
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

    uint32 Count(const char* text) noexcept {
        (void)logs.Pump();
        return capture.Count(text);
    }

    SystemAllocator allocator;
    TaskLogCapture capture;
    LogSystem logs;
    LogInstallScope installed{logs};
};

// hook 횟수를 세는 시험 task다. 설정 함수는 protected 설정을 연다.
class TestTask final : public GameplayTask {
public:
    explicit TestTask(Allocator& allocator) noexcept : GameplayTask(allocator) {
    }

    void UseTicking(bool ticking) noexcept {
        SetTickingTask(ticking);
    }

    void UsePolicy(TaskResourceOverlapPolicy policy) noexcept {
        SetResourceOverlapPolicy(policy);
    }

    void UseClaimRequired(bool claim) noexcept {
        SetClaimRequiredResources(claim);
    }

    void UseCaresAboutPriority(bool cares) noexcept {
        SetCaresAboutPriority(cares);
    }

    StringView DebugName() const noexcept override {
        return "TestTask";
    }

    int32 activations = 0;
    int32 ticks = 0;
    int32 destroyed = 0;
    int32 pauses = 0;
    int32 resumes = 0;
    bool destroyedByOwner = false;
    bool endOnActivate = false;
    bool endOnTick = false;
    // Tick에서 끝낼 다른 task다.
    GameplayTask* endOnTickOther = nullptr;

protected:
    void Activate() noexcept override {
        GameplayTask::Activate();
        ++activations;
        if (endOnActivate) {
            EndTask();
        }
    }

    void TickTask(float deltaSeconds) noexcept override {
        (void)deltaSeconds;
        ++ticks;
        if (endOnTickOther != nullptr) {
            endOnTickOther->EndTask();
        }

        if (endOnTick) {
            EndTask();
        }
    }

    void OnDestroy(bool ownerFinished) noexcept override {
        GameplayTask::OnDestroy(ownerFinished);
        ++destroyed;
        destroyedByOwner = ownerFinished;
    }

    void Pause() noexcept override {
        GameplayTask::Pause();
        ++pauses;
    }

    void Resume() noexcept override {
        GameplayTask::Resume();
        ++resumes;
    }
};

// Activate마다 새 chain task를 대기열에 넣는다(event 반복 상한 시험).
class ChainTask final : public GameplayTask {
public:
    explicit ChainTask(Allocator& allocator) noexcept : GameplayTask(allocator) {
        AddClaimedResource(ResourceA);
        SetResourceOverlapPolicy(TaskResourceOverlapPolicy::RequestCancelAndStartOnTop);
    }

    static inline int32 created = 0;
    static constexpr int32 MaxCreated = 64;

protected:
    void Activate() noexcept override {
        GameplayTask::Activate();
        if (created >= MaxCreated) {
            return;
        }

        auto next = Create<ChainTask>();
        if (!next) {
            return;
        }

        ++created;
        if (next.Value()->InitTask(GetWorld(), Owner(), Priority())) {
            next.Value()->ReadyForActivation();
        }
    }
};

// 다른 task component에서 도는 task의 owner다. owner hook을 센다(component 역할로는 쓰지 않는다 —
// hook을 덮어 기록만 한다).
class RecordingOwner final : public GameplayTasksComponent {
    ROCKS_NATIVE_TYPE(RecordingOwner, GameplayTasksComponent, 0x6b31d7e0c94f2a85ull,
                      0x1e8a5c3f70b4d926ull)

public:
    explicit RecordingOwner(Allocator& allocator) noexcept : GameplayTasksComponent(allocator) {
    }

    ObjectHandle GameplayTasksComponentFor(const GameplayTask& task) const noexcept override {
        (void)task;
        return target;
    }

    void OnGameplayTaskInitialized(GameplayTask& task) noexcept override {
        (void)task;
        ++initialized;
    }

    // component가 event lock을 쥔 동안 부른다: readyOnActivated를 실행 요청하고 그 자리 상태를
    // 남긴다.
    void OnGameplayTaskActivated(GameplayTask& task) noexcept override {
        (void)task;
        ++activated;
        if (readyOnActivated != nullptr) {
            GameplayTask* ready = readyOnActivated;
            readyOnActivated = nullptr;
            ready->ReadyForActivation();
            stateInsideLock = ready->State();
        }
    }

    void OnGameplayTaskDeactivated(GameplayTask& task) noexcept override {
        (void)task;
        ++deactivated;
    }

    ObjectHandle target;
    GameplayTask* readyOnActivated = nullptr;
    GameplayTaskState stateInsideLock = GameplayTaskState::Uninitialized;
    int32 initialized = 0;
    int32 activated = 0;
    int32 deactivated = 0;
};

struct Fixture {
    Fixture() noexcept : taskScope(taskAllocator), types(allocator), modules(types, allocator) {
        ChainTask::created = 0;
        registered =
            RegisterWorldTypes(modules).IsOk() && RegisterGameplayTasksTypes(modules).IsOk();
        if (registered) {
            auto token = RegisterNativeClass<RecordingOwner>(types);
            registered = token.IsOk();
            if (registered) {
                ownerToken = token.Value();
            }
        }

        WorldDesc desc;
        desc.name = "Tasks";
        desc.context = {0x47544b53ull, 1};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        auto created = UniquePtr<World>::TryMake(allocator, worldAllocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~Fixture() {
        world.Reset();
        if (registered) {
            CHECK(types.Unregister(ownerToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    // Actor와 그 task component, 그 component로 task를 돌리는 기록 owner를 만든다.
    bool Start() noexcept {
        if (!registered || !world || !world->Initialize()) {
            return false;
        }

        auto spawned = world->SpawnActor<Actor>();
        if (!spawned) {
            return false;
        }

        actor = spawned.Value();
        auto made = world->AddComponent<GameplayTasksComponent>(actor);
        auto recording = world->AddComponent<RecordingOwner>(actor);
        if (!made || !recording) {
            return false;
        }

        tasks = made.Value();
        owner = recording.Value();
        return world
                   ->With<RecordingOwner>(
                       owner, [&](RecordingOwner& value) noexcept { value.target = tasks; })
                   .IsOk() &&
               world->BeginPlay().IsOk();
    }

    SharedPtr<TestTask> MakeTask(uint8 priority, GameplayResourceSet claimed = {},
                                 ObjectHandle taskOwner = {}) noexcept {
        auto made = GameplayTask::Create<TestTask>();
        if (!made) {
            return SharedPtr<TestTask>();
        }

        SharedPtr<TestTask> task = Move(made.Value());
        task->AddClaimedResourceSet(claimed);
        task->AddRequiredResourceSet(claimed);
        if (!task->InitTask(*world, taskOwner.IsNull() ? tasks : taskOwner, priority)) {
            return SharedPtr<TestTask>();
        }

        return task;
    }

    template <class Function>
    void WithTasks(Function&& function) noexcept {
        CHECK(world->With<GameplayTasksComponent>(tasks, function).IsOk());
    }

    int32 OwnerCount(int32 RecordingOwner::* field) noexcept {
        auto counted = world->With<RecordingOwner>(
            owner, [&](RecordingOwner& value) noexcept { return value.*field; });
        return counted ? counted.Value() : -1;
    }

    GameplayResourceSet Claimed() noexcept {
        auto claimed =
            world->With<GameplayTasksComponent>(tasks, [](GameplayTasksComponent& value) noexcept {
                return value.CurrentlyClaimedResources();
            });
        return claimed ? claimed.Value() : GameplayResourceSet::All();
    }

    bool TickEnabled() noexcept {
        auto enabled = world->With<GameplayTasksComponent>(
            tasks, [](GameplayTasksComponent& value) noexcept { return value.IsTickEnabled(); });
        return enabled && enabled.Value();
    }

    usize QueueSize() noexcept {
        auto size =
            world->With<GameplayTasksComponent>(tasks, [](GameplayTasksComponent& value) noexcept {
                return value.PriorityQueue().Size();
            });
        return size ? size.Value() : usize{9999};
    }

    // 대기열 index의 task 주소다.
    const GameplayTask* QueueAt(usize index) noexcept {
        auto address =
            world->With<GameplayTasksComponent>(tasks, [&](GameplayTasksComponent& value) noexcept {
                return index < value.PriorityQueue().Size()
                           ? reinterpret_cast<uptr>(value.PriorityQueue()[index].Get())
                           : uptr{0};
            });
        return address ? reinterpret_cast<const GameplayTask*>(address.Value()) : nullptr;
    }

    SystemAllocator allocator;
    // World와 그 component가 쓴다(목록 넣기 실패 시험).
    NFailAllocator worldAllocator{allocator};
    // task allocator다(누수 확인 — 모든 task가 World보다 먼저 풀려야 한다).
    SystemAllocator taskAllocator;
    ScopedGameplayTaskAllocatorOverride taskScope;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken ownerToken;
    bool registered = false;
    UniquePtr<World> world;
    ObjectHandle actor;
    ObjectHandle tasks;
    ObjectHandle owner;
};

} // namespace

// 자원 집합 연산 전부, 범위 밖 번호 Error, 설명 문자열(7.2절).
TEST(GameplayResourceSet_Operations) {
    TaskLogs logs;
    GameplayResourceSet set;
    CHECK(set.IsEmpty());
    set.AddId(ResourceA).AddId(ResourceHigh);
    CHECK(set.HasId(ResourceA));
    CHECK(set.HasId(ResourceHigh));
    CHECK(!set.HasId(ResourceB));
    CHECK(set.flags == static_cast<uint16>(0x8001));

    const GameplayResourceSet other = GameplayResourceSet::Of(ResourceB).AddId(ResourceA);
    CHECK(set.Overlap(other) == GameplayResourceSet::Of(ResourceA));
    CHECK(set.Union(other).flags == static_cast<uint16>(0x8003));
    CHECK(set.Difference(other) == GameplayResourceSet::Of(ResourceHigh));
    CHECK(set.HasAnyId(other));
    CHECK(!set.HasAllIds(other));
    CHECK(set.Union(other).HasAllIds(other));
    CHECK(GameplayResourceSet::All().HasAllIds(set));

    GameplayResourceSet removed = set;
    removed.RemoveId(ResourceHigh);
    CHECK(removed == GameplayResourceSet::Of(ResourceA));
    removed.AddSet(other).RemoveSet(GameplayResourceSet::Of(ResourceA));
    CHECK(removed == GameplayResourceSet::Of(ResourceB));
    removed.Clear();
    CHECK(removed.IsEmpty());

    // 범위 밖 번호는 Error 뒤 무시한다.
    GameplayResourceSet ignored;
    ignored.AddId(ResourceOutOfRange);
    CHECK(ignored.IsEmpty());
    CHECK(!ignored.HasId(ResourceOutOfRange));
    CHECK(logs.Count(OutOfRangeTemplate) == 2);

    SystemAllocator allocator;
    String text(allocator);
    REQUIRE(GameplayResourceSet().DescribeTo(text));
    CHECK(text.View() == StringView("-"));
    String both(allocator);
    REQUIRE(set.DescribeTo(both));
    CHECK(both.View() == StringView("0,15"));
}

// InitTask: owner interface가 없으면 InvalidArgument, Actor를 task component owner로 바꾸기, 필요
// 자원의 주장 복사(끔 포함), owner 초기화 hook, component 번호(7.4절).
TEST(GameplayTask_InitTask) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;

    auto made = GameplayTask::Create<TestTask>();
    REQUIRE(made);
    SharedPtr<TestTask> task = Move(made.Value());
    CHECK(task->State() == GameplayTaskState::Uninitialized);
    CHECK(task->InitTask(world, fixture.actor, LowPriority).Error() == ErrorCode::InvalidArgument);
    CHECK(task->InitTask(world, {}, LowPriority).Error() == ErrorCode::InvalidArgument);
    CHECK(task->State() == GameplayTaskState::Uninitialized);
    CHECK(GameplayTask::ConvertToTaskOwner(world, fixture.actor) == fixture.tasks);
    CHECK(GameplayTask::ConvertToTaskOwner(world, fixture.owner) == fixture.owner);

    task->AddRequiredResource(ResourceA);
    REQUIRE(task->InitTask(world, fixture.owner, LowPriority));
    CHECK(task->State() == GameplayTaskState::AwaitingActivation);
    CHECK(task->ClaimedResources() == GameplayResourceSet::Of(ResourceA));
    CHECK(task->TasksComponent() == fixture.tasks);
    CHECK(!task->IsOwnedByTasksComponent());
    CHECK(task->Priority() == LowPriority);
    CHECK(task->Id() == 1);
    CHECK(task->OwnerActor() == fixture.actor);
    CHECK(fixture.OwnerCount(&RecordingOwner::initialized) == 1);

    auto second = GameplayTask::Create<TestTask>();
    REQUIRE(second);
    second.Value()->UseClaimRequired(false);
    second.Value()->AddRequiredResource(ResourceB);
    REQUIRE(second.Value()->InitTask(world, fixture.tasks, HighPriority));
    CHECK(second.Value()->ClaimedResources().IsEmpty());
    CHECK(second.Value()->IsOwnedByTasksComponent());
    CHECK(second.Value()->Id() == 2);
    fixture.WithTasks([&](GameplayTasksComponent& component) noexcept {
        CHECK(component.FindTask(2) == nullptr);
    });
}

// 관리 없는 task는 바로 Active, owner hook, EndTask 두 번, TaskOwnerEnded는 owner 비활성 hook을
// 부르지 않는다(7.4·7.5절).
TEST(GameplayTask_UnmanagedRunsImmediately) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    SharedPtr<TestTask> task = fixture.MakeTask(LowPriority, {}, fixture.owner);
    REQUIRE(task);
    CHECK(!task->RequiresPriorityOrResourceManagement());
    task->ReadyForActivation();
    CHECK(task->IsActive());
    CHECK(task->activations == 1);
    CHECK(fixture.OwnerCount(&RecordingOwner::activated) == 1);
    CHECK(fixture.QueueSize() == 0);
    fixture.WithTasks([&](GameplayTasksComponent& component) noexcept {
        CHECK(component.KnownTasks().Size() == 1);
        CHECK(component.FindTask(task->Id()) == task);
    });

    task->EndTask();
    CHECK(task->IsFinished());
    CHECK(task->destroyed == 1);
    CHECK(!task->destroyedByOwner);
    CHECK(fixture.OwnerCount(&RecordingOwner::deactivated) == 1);
    task->EndTask();
    CHECK(task->destroyed == 1);
    fixture.WithTasks([&](GameplayTasksComponent& component) noexcept {
        CHECK(component.KnownTasks().Size() == 0);
    });

    SharedPtr<TestTask> ended = fixture.MakeTask(LowPriority, {}, fixture.owner);
    REQUIRE(ended);
    ended->ReadyForActivation();
    ended->TaskOwnerEnded();
    CHECK(ended->IsFinished());
    CHECK(ended->HasOwnerFinished());
    CHECK(ended->destroyedByOwner);
    CHECK(fixture.OwnerCount(&RecordingOwner::deactivated) == 1);
}

// 부모가 끝나면 나중에 맡은 자식부터 함께 끝나고, 손자도 끝난다. 끝난 까닭도 부모와 같다.
TEST(GameplayTask_ChildrenEndWithTheirParent) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const auto make = [&]() noexcept {
        SharedPtr<TestTask> task = fixture.MakeTask(LowPriority, {}, fixture.owner);
        if (!task) {
            platform::Fatal("Test task could not be made");
        }

        task->ReadyForActivation();
        return task;
    };
    for (const bool byOwner : {false, true}) {
        const SharedPtr<TestTask> parent = make();
        const SharedPtr<TestTask> child = make();
        const SharedPtr<TestTask> grandchild = make();
        const SharedPtr<TestTask> finished = make();
        REQUIRE(parent->AddChildTask(child) && child->AddChildTask(grandchild));
        CHECK(parent->AddChildTask({}).Error() == ErrorCode::InvalidArgument);
        CHECK(parent->AddChildTask(parent).Error() == ErrorCode::InvalidArgument);
        // 자식이 먼저 끝나도 부모는 돈다.
        REQUIRE(parent->AddChildTask(finished));
        finished->EndTask();
        CHECK(parent->IsActive() && parent->AddChildTask(finished));
        if (byOwner) {
            parent->TaskOwnerEnded();
        } else {
            parent->EndTask();
        }

        CHECK(child->IsFinished() && grandchild->IsFinished());
        CHECK(child->destroyed == 1 && grandchild->destroyed == 1 && finished->destroyed == 1);
        CHECK(child->destroyedByOwner == byOwner && grandchild->destroyedByOwner == byOwner);
        // 끝난 부모는 더 맡지 않는다.
        const SharedPtr<TestTask> late = make();
        CHECK(parent->AddChildTask(late).Error() == ErrorCode::NotReady && late->IsActive());
        late->EndTask();
    }

    // 컴포넌트를 찾지 못해 돌지 못한 부모도 자식을 끝낸다.
    auto detached = GameplayTask::Create<TestTask>();
    REQUIRE(detached);
    const SharedPtr<TestTask> child = make();
    REQUIRE(detached.Value()->AddChildTask(child));
    detached.Value()->EndTask();
    CHECK(child->IsFinished());
}

// 높은 우선순위 task가 같은 자원의 낮은 task를 멈추고 끝나면 다시 시작한다. 다른 자원은 함께
// Active다. 주장 자원 Event가 새로·풀린 집합을 알린다(7.5절).
TEST(GameplayTasksComponent_PriorityPausesLowerTask) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    GameplayResourceSet lastClaimed;
    GameplayResourceSet lastReleased;
    int32 events = 0;
    fixture.WithTasks([&](GameplayTasksComponent& component) noexcept {
        CHECK(component.claimedResourcesChanged
                  .TryAddLambda(
                      [&](GameplayResourceSet claimed, GameplayResourceSet released) noexcept {
                          lastClaimed = claimed;
                          lastReleased = released;
                          ++events;
                      })
                  .IsOk());
    });

    SharedPtr<TestTask> low =
        fixture.MakeTask(LowPriority, GameplayResourceSet::Of(ResourceA), fixture.owner);
    SharedPtr<TestTask> other = fixture.MakeTask(LowPriority, GameplayResourceSet::Of(ResourceB));
    SharedPtr<TestTask> high = fixture.MakeTask(HighPriority, GameplayResourceSet::Of(ResourceA));
    REQUIRE(low);
    REQUIRE(other);
    REQUIRE(high);

    low->ReadyForActivation();
    CHECK(low->IsActive());
    CHECK(events == 1);
    CHECK(lastClaimed == GameplayResourceSet::Of(ResourceA));
    CHECK(lastReleased.IsEmpty());
    other->ReadyForActivation();
    CHECK(other->IsActive());
    CHECK(fixture.Claimed() == GameplayResourceSet::Of(ResourceA).AddId(ResourceB));

    high->ReadyForActivation();
    CHECK(high->IsActive());
    CHECK(low->IsPaused());
    CHECK(low->pauses == 1);
    CHECK(other->IsActive());
    CHECK(fixture.OwnerCount(&RecordingOwner::deactivated) == 1);
    CHECK(fixture.QueueAt(0) == high.Get());

    high->EndTask();
    CHECK(low->IsActive());
    CHECK(low->resumes == 1);
    CHECK(fixture.OwnerCount(&RecordingOwner::activated) == 2);
    CHECK(fixture.QueueSize() == 2);

    low->EndTask();
    other->EndTask();
    CHECK(fixture.Claimed().IsEmpty());
    CHECK(lastReleased == GameplayResourceSet::Of(ResourceB));
    CHECK(fixture.QueueSize() == 0);
}

// 삽입 자리: StartOnTop은 같은 우선순위 앞, StartAtEnd는 그 뒤. RequestCancel…은 같거나 낮은
// 우선순위의 겹치는 task를 취소하고 높은 task는 두다. Activate에서 바로 끝나는 task(7.5절).
TEST(GameplayTasksComponent_InsertionAndCancel) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    SharedPtr<TestTask> first = fixture.MakeTask(LowPriority, GameplayResourceSet::Of(ResourceA));
    SharedPtr<TestTask> top = fixture.MakeTask(LowPriority, GameplayResourceSet::Of(ResourceA));
    auto endMade = GameplayTask::Create<TestTask>();
    REQUIRE(first);
    REQUIRE(top);
    REQUIRE(endMade);
    SharedPtr<TestTask> atEnd = Move(endMade.Value());
    atEnd->UsePolicy(TaskResourceOverlapPolicy::StartAtEnd);
    atEnd->AddClaimedResource(ResourceA);
    atEnd->AddRequiredResource(ResourceA);
    REQUIRE(atEnd->InitTask(*fixture.world, fixture.tasks, LowPriority));

    first->ReadyForActivation();
    top->ReadyForActivation();
    atEnd->ReadyForActivation();
    REQUIRE(fixture.QueueSize() == 3);
    CHECK(fixture.QueueAt(0) == top.Get());
    CHECK(fixture.QueueAt(1) == first.Get());
    CHECK(fixture.QueueAt(2) == atEnd.Get());
    CHECK(top->IsActive());
    CHECK(first->State() == GameplayTaskState::Paused);
    CHECK(atEnd->State() == GameplayTaskState::AwaitingActivation);

    SharedPtr<TestTask> high = fixture.MakeTask(HighPriority, GameplayResourceSet::Of(ResourceB));
    REQUIRE(high);
    high->ReadyForActivation();
    auto cancelMade = GameplayTask::Create<TestTask>();
    REQUIRE(cancelMade);
    SharedPtr<TestTask> cancel = Move(cancelMade.Value());
    cancel->UsePolicy(TaskResourceOverlapPolicy::RequestCancelAndStartOnTop);
    cancel->AddClaimedResource(ResourceA);
    cancel->AddClaimedResource(ResourceB);
    REQUIRE(cancel->InitTask(*fixture.world, fixture.tasks, LowPriority));
    cancel->ReadyForActivation();
    CHECK(first->IsFinished());
    CHECK(top->IsFinished());
    CHECK(atEnd->IsFinished());
    CHECK(high->IsActive());
    CHECK(fixture.QueueSize() == 2);
    CHECK(fixture.QueueAt(0) == high.Get());

    auto instantMade = GameplayTask::Create<TestTask>();
    REQUIRE(instantMade);
    SharedPtr<TestTask> instant = Move(instantMade.Value());
    instant->endOnActivate = true;
    instant->UseCaresAboutPriority(true);
    REQUIRE(instant->InitTask(*fixture.world, fixture.tasks, HighPriority));
    instant->ReadyForActivation();
    CHECK(instant->IsFinished());
    CHECK(instant->activations == 1);
    CHECK(fixture.QueueSize() == 2);
    fixture.WithTasks([&](GameplayTasksComponent& component) noexcept {
        CHECK(component.FindTask(instant->Id()) == nullptr);
    });

    high->EndTask();
    cancel->EndTask();
}

// 활성화가 새 task를 계속 넣으면 event 반복 상한에서 Error 뒤 남은 event를 버린다(7.5절).
TEST(GameplayTasksComponent_EventIterationLimit) {
    TaskLogs logs;
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto made = GameplayTask::Create<ChainTask>();
    REQUIRE(made);
    REQUIRE(made.Value()->InitTask(*fixture.world, fixture.tasks, LowPriority));
    made.Value()->ReadyForActivation();
    CHECK(logs.Count(IterationTemplate) == 1);
    CHECK(ChainTask::created == static_cast<int32>(GameplayTasksComponent::MaxTaskEventIterations));
}

// Tick task가 있을 때만 Tick이 켜지고, Tick 중 다른 task를 끝내도 된다(7.5절).
TEST(GameplayTasksComponent_TickingTasks) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    CHECK(!fixture.TickEnabled());
    auto firstMade = GameplayTask::Create<TestTask>();
    auto secondMade = GameplayTask::Create<TestTask>();
    REQUIRE(firstMade);
    REQUIRE(secondMade);
    SharedPtr<TestTask> first = Move(firstMade.Value());
    SharedPtr<TestTask> second = Move(secondMade.Value());
    first->UseTicking(true);
    second->UseTicking(true);
    REQUIRE(first->InitTask(*fixture.world, fixture.tasks, LowPriority));
    REQUIRE(second->InitTask(*fixture.world, fixture.tasks, LowPriority));
    first->ReadyForActivation();
    second->ReadyForActivation();
    CHECK(fixture.TickEnabled());

    REQUIRE(fixture.world->Tick(FrameSeconds));
    CHECK(first->ticks == 1);
    CHECK(second->ticks == 1);

    first->endOnTickOther = second.Get();
    REQUIRE(fixture.world->Tick(FrameSeconds));
    CHECK(second->IsFinished());
    CHECK(first->ticks == 2);
    first->endOnTickOther = nullptr;
    first->endOnTick = true;
    REQUIRE(fixture.world->Tick(FrameSeconds));
    CHECK(first->IsFinished());
    CHECK(!fixture.TickEnabled());
    REQUIRE(fixture.world->Tick(FrameSeconds));
    CHECK(first->ticks == 3);
}

// RunGameplayTask 결과 표(7.5절).
TEST(GameplayTasksComponent_RunGameplayTask) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const GameplayResourceSet none;
    const GameplayResourceSet a = GameplayResourceSet::Of(ResourceA);
    CHECK(GameplayTasksComponent::RunGameplayTask(world, fixture.tasks, SharedPtr<GameplayTask>(),
                                                  LowPriority, none,
                                                  none) == GameplayTaskRunResult::Error);

    auto failed = GameplayTask::Create<TestTask>();
    REQUIRE(failed);
    CHECK(GameplayTasksComponent::RunGameplayTask(world, fixture.actor, failed.Value(), LowPriority,
                                                  none, none) == GameplayTaskRunResult::Failed);

    auto highMade = GameplayTask::Create<TestTask>();
    REQUIRE(highMade);
    SharedPtr<TestTask> high = Move(highMade.Value());
    CHECK(GameplayTasksComponent::RunGameplayTask(world, fixture.tasks, high, HighPriority, a, a) ==
          GameplayTaskRunResult::SuccessActive);
    CHECK(high->Priority() == HighPriority);
    CHECK(high->ClaimedResources() == a);

    auto lowMade = GameplayTask::Create<TestTask>();
    REQUIRE(lowMade);
    SharedPtr<TestTask> low = Move(lowMade.Value());
    CHECK(GameplayTasksComponent::RunGameplayTask(world, fixture.tasks, low, LowPriority, a, a) ==
          GameplayTaskRunResult::SuccessPaused);
    CHECK(GameplayTasksComponent::RunGameplayTask(world, fixture.tasks, high, HighPriority, none,
                                                  none) == GameplayTaskRunResult::SuccessActive);
    CHECK(GameplayTasksComponent::RunGameplayTask(world, fixture.owner, high, HighPriority, none,
                                                  none) == GameplayTaskRunResult::Error);

    auto instantMade = GameplayTask::Create<TestTask>();
    REQUIRE(instantMade);
    instantMade.Value()->endOnActivate = true;
    CHECK(GameplayTasksComponent::RunGameplayTask(world, fixture.tasks, instantMade.Value(),
                                                  LowPriority, none,
                                                  none) == GameplayTaskRunResult::SuccessActive);
    CHECK(instantMade.Value()->IsFinished());

    high->EndTask();
    CHECK(low->IsActive());
    CHECK(GameplayTasksComponent::RunGameplayTask(world, fixture.tasks, low, LowPriority, none,
                                                  none) == GameplayTaskRunResult::SuccessActive);
    low->EndTask();
}

// 찾기와 owner 끝내기: 이름·번호·owner로 찾고, owner의 관리 task를 끝내면 owner 비활성 hook 없이
// 끝난다(7.5절).
TEST(GameplayTasksComponent_FindAndEndOwned) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    SystemAllocator nameAllocator;
    NamePool names(nameAllocator);
    REQUIRE(names.Initialize());
    auto instance = names.TryIntern("Claim");
    REQUIRE(instance);

    SharedPtr<TestTask> owned =
        fixture.MakeTask(LowPriority, GameplayResourceSet::Of(ResourceA), fixture.owner);
    SharedPtr<TestTask> mine = fixture.MakeTask(LowPriority, GameplayResourceSet::Of(ResourceB));
    REQUIRE(owned);
    REQUIRE(mine);
    owned->SetInstanceName(instance.Value());
    owned->ReadyForActivation();
    mine->ReadyForActivation();

    fixture.WithTasks([&](GameplayTasksComponent& component) noexcept {
        CHECK(component.FindResourceConsumingTaskByName(instance.Value()) == owned);
        CHECK(component.FindTask(mine->Id()) == mine);
        CHECK(component.FindTask(InvalidGameplayTaskId) == nullptr);
        Array<SharedPtr<GameplayTask>> found(fixture.allocator);
        auto any = component.FindAllResourceConsumingTasksOwnedBy(fixture.owner, found);
        REQUIRE(any);
        CHECK(any.Value());
        CHECK(found.Size() == 1);
        CHECK(found[0] == owned);
        component.EndAllResourceConsumingTasksOwnedBy(fixture.owner);
    });
    CHECK(owned->IsFinished());
    CHECK(owned->HasOwnerFinished());
    CHECK(fixture.OwnerCount(&RecordingOwner::deactivated) == 0);
    CHECK(mine->IsActive());
    CHECK(fixture.QueueSize() == 1);

    String description(fixture.allocator);
    REQUIRE(owned->DescribeTo(description, &names));
    CHECK(StringView(description.View()).StartsWith("TestTask:Claim Pri:10 Owner:"));
    CHECK(StringView(description.View()).EndsWith(" Res:0"));
    mine->EndTask();
    REQUIRE(names.Shutdown());
}

// component 해제가 남은 task를 owner 끝으로 끝내고 끊는다. 끊긴 task의 ReadyForActivation·
// EndTask는 상태만 바꾼다(7.5절 수명).
TEST(GameplayTasksComponent_UnregisterEndsAndDetaches) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    SharedPtr<TestTask> active = fixture.MakeTask(LowPriority, GameplayResourceSet::Of(ResourceA));
    SharedPtr<TestTask> waiting = fixture.MakeTask(LowPriority, GameplayResourceSet::Of(ResourceA));
    SharedPtr<TestTask> finished = fixture.MakeTask(LowPriority);
    SharedPtr<TestTask> idle = fixture.MakeTask(LowPriority);
    REQUIRE(active);
    REQUIRE(waiting);
    REQUIRE(finished);
    REQUIRE(idle);
    active->ReadyForActivation();
    finished->ReadyForActivation();
    finished->EndTask();

    REQUIRE(fixture.world->DestroyComponent(fixture.tasks));
    REQUIRE(fixture.world->Tick(FrameSeconds));
    CHECK(active->IsFinished());
    CHECK(active->HasOwnerFinished());
    CHECK(active->destroyedByOwner);
    CHECK(idle->IsFinished());
    CHECK(!active->HasWorld());
    CHECK(!finished->HasWorld());
    CHECK(!idle->HasWorld());
    CHECK(finished->destroyed == 1);
    CHECK(!finished->HasOwnerFinished());

    // 대기열에 넣기 전 task도 owner 끝으로 끝났다. 끊긴 뒤 부르기는 아무것도 바꾸지 않는다.
    CHECK(waiting->IsFinished());
    CHECK(waiting->destroyedByOwner);
    CHECK(waiting->destroyed == 1);
    waiting->ReadyForActivation();
    waiting->EndTask();
    CHECK(waiting->IsFinished());
    CHECK(waiting->destroyed == 1);
    CHECK(waiting->activations == 0);
}

// owner hook이 event lock 안에서 실행 요청한 task는 lock을 풀 때 처리한다(UE FEventLock).
TEST(GameplayTasksComponent_ReadyInsideEventLock) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    SharedPtr<TestTask> trigger = fixture.MakeTask(LowPriority, {}, fixture.owner);
    SharedPtr<TestTask> queued = fixture.MakeTask(LowPriority, GameplayResourceSet::Of(ResourceA));
    REQUIRE(trigger);
    REQUIRE(queued);
    REQUIRE(fixture.world->With<RecordingOwner>(fixture.owner, [&](RecordingOwner& value) noexcept {
        value.readyOnActivated = queued.Get();
    }));

    trigger->ReadyForActivation();
    CHECK(trigger->IsActive());
    auto inside = fixture.world->With<RecordingOwner>(
        fixture.owner, [](RecordingOwner& value) noexcept { return value.stateInsideLock; });
    REQUIRE(inside);
    CHECK(inside.Value() == GameplayTaskState::AwaitingActivation);
    CHECK(queued->IsActive());
    CHECK(fixture.QueueSize() == 1);
    trigger->EndTask();
    queued->EndTask();
}

// 대기열 event 넣기 실패는 Error 뒤 그 task를 끝낸다(7.10절 할당 실패).
TEST(GameplayTasksComponent_QueueEventFailureEndsTask) {
    TaskLogs logs;
    Fixture fixture;
    REQUIRE(fixture.Start());
    SharedPtr<TestTask> task = fixture.MakeTask(LowPriority, GameplayResourceSet::Of(ResourceA));
    REQUIRE(task);
    // 첫 할당이 event 배열 늘리기다(빈 component — 그 앞에 할당이 없다).
    fixture.worldAllocator.FailOnAttempt(1);
    task->ReadyForActivation();
    fixture.worldAllocator.DisableFailure();
    CHECK(task->IsFinished());
    CHECK(task->activations == 0);
    CHECK(task->destroyed == 1);
    CHECK(logs.Count(QueueEventTemplate) == 1);
    CHECK(fixture.QueueSize() == 0);
    CHECK(fixture.Claimed().IsEmpty());
}

// 만들기 실패는 그 오류이고, 주장 task는 빈 자원·범위 밖 자원을 거부한다(7.4·7.6절).
TEST(GameplayTask_CreateFailureAndClaimResource) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    SystemAllocator backing;
    NFailAllocator failing(backing);
    {
        ScopedGameplayTaskAllocatorOverride scope(failing);
        failing.FailOnAttempt(1);
        CHECK(GameplayTask::Create<TestTask>().Error() == ErrorCode::OutOfMemory);
        failing.DisableFailure();
    }

    World& world = *fixture.world;
    CHECK(GameplayTaskClaimResource::ClaimResources(world, fixture.tasks, {}, HighPriority, Name())
              .Error() == ErrorCode::InvalidArgument);
    CHECK(GameplayTaskClaimResource::ClaimResource(world, fixture.tasks, ResourceOutOfRange,
                                                   HighPriority, Name())
              .Error() == ErrorCode::InvalidArgument);
    auto claim = GameplayTaskClaimResource::ClaimResource(world, fixture.tasks, ResourceA,
                                                          HighPriority, Name());
    REQUIRE(claim);
    CHECK(claim.Value()->ClaimedResources() == GameplayResourceSet::Of(ResourceA));
    CHECK(claim.Value()->RequiredResources().IsEmpty());
    claim.Value()->ReadyForActivation();
    CHECK(claim.Value()->IsActive());
    CHECK(fixture.Claimed() == GameplayResourceSet::Of(ResourceA));
    claim.Value()->ExternalCancel();
    CHECK(claim.Value()->IsFinished());
    CHECK(fixture.Claimed().IsEmpty());
    CHECK(backing.Stats().liveAllocations == 0);
}

} // namespace gameplay_tasks_component_tests_file

} // namespace rocks::test

#pragma once

#include <AssetRuntime/Tests/AssetTestSupport.h>

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <WorldConditions/WorldCondition.generated.h>
#include <WorldConditions/WorldConditionContext.h>
#include <WorldConditions/WorldConditionQuery.generated.h>
#include <WorldConditions/WorldConditionQuery.h>
#include <WorldConditions/WorldConditionState.h>
#include <WorldConditions/WorldConditionTemplate.h>
#include <WorldConditionsTestFixtures/TestConditionOwner.generated.h>
#include <WorldConditionsTestFixtures/TestConditionOwner.h>
#include <WorldConditionsTestFixtures/TestConditionProbe.h>
#include <WorldConditionsTestFixtures/TestConditionSchema.generated.h>
#include <WorldConditionsTestFixtures/TestConditionSchema.h>
#include <WorldConditionsTestFixtures/TestWorldCondition.generated.h>
#include <WorldConditionsTestFixtures/TestWorldCondition.h>
#include <string.h>

// WorldConditions 시험 공용 환경이다(Docs/Design/SmartObject 2.7절): 로그 기록, 실패를 넣는
// allocator, 식을 가진 객체와 조건 만들기.
namespace rocks::world_condition_test {

// 서식된 본문을 모은다.
class ConditionLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 32;
    static constexpr usize TextBytes = 256;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (count < MaxRecords) {
            const usize bytes = event.message.ByteCount() < TextBytes - 1
                                    ? event.message.ByteCount()
                                    : TextBytes - 1;
            levels[count] = event.level;
            memcpy(messages[count], event.message.Data(), bytes);
            messages[count][bytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    LogLevel levels[MaxRecords]{};
    char messages[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

// 시험 동안 Manual LogSystem에 capture를 붙인다. Warning 이상만 모은다.
struct ConditionLogs {
    ConditionLogs() noexcept : logs(allocator, MakeConfig()), installed(StartedLogs()) {
    }

    // 앞 시험이 남긴 알림을 비우고 logs를 시작한다. 설치하기 전에 시작해야 버린 기록이 없다.
    LogSystem& StartedLogs() noexcept {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }

        return logs;
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Warning;
        return config;
    }

    // 지금까지 모인 기록 수다.
    uint32 Total() noexcept {
        (void)logs.Pump();
        return capture.count;
    }

    // fragment가 든 level 기록 수다.
    uint32 Count(LogLevel level, StringView fragment) noexcept {
        (void)logs.Pump();
        uint32 matches = 0;
        for (uint32 index = 0; index < capture.count; ++index) {
            if (capture.levels[index] == level &&
                StringView(capture.messages[index]).Contains(fragment)) {
                ++matches;
            }
        }

        return matches;
    }

    SystemAllocator allocator;
    ConditionLogCapture capture;
    LogSystem logs;
    LogInstallScope installed;
};

// 살아 있는 블록 수를 세고 정한 번째 할당부터 실패하는 allocator다.
class ConditionAllocator final : public Allocator {
public:
    explicit ConditionAllocator(Allocator& inner) noexcept : inner_(inner) {
    }

    // oneBasedAttempt번째부터 실패한다(0이면 실패하지 않는다). 시도 수를 0으로 되돌린다.
    void FailFrom(uint64 oneBasedAttempt) noexcept {
        attempts = 0;
        failFrom_ = oneBasedAttempt;
        failOnce_ = false;
    }

    // oneBasedAttempt번째 한 번만 실패한다. 실패 뒤에도 이어 가는 잘못을 찾는다.
    void FailOnlyAt(uint64 oneBasedAttempt) noexcept {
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

// 식 하나를 가진 객체(TestConditionOwner)와 스키마다. 조건은 그 객체의 하위 객체다.
struct ConditionScene {
    static constexpr uint64 PackageId = 0x57434f00;
    static constexpr usize MaxProbes = 8;

    // 모듈 타입을 등록한다(WorldConditionTestSupport.cpp).
    ConditionScene() noexcept;

    bool Ready() const noexcept {
        return registered && Schema() != nullptr && Owner() != nullptr;
    }

    template <class T>
    T* Get(ObjectHandle handle) const noexcept {
        return asset_test::Pointer<T>(registry, handle);
    }

    world_condition_fixture::TestConditionSchema* Schema() const noexcept {
        return Get<world_condition_fixture::TestConditionSchema>(schema.Handle());
    }

    world_condition_fixture::TestConditionOwner* Owner() const noexcept {
        return Get<world_condition_fixture::TestConditionOwner>(owner.Handle());
    }

    // T 조건을 만들어 식 뒤에 붙인다. T에 probe가 있으면 잇는다.
    template <class T>
    T* AddCondition(world_condition_fixture::TestConditionProbe* probe) noexcept {
        char name[] = "Condition_000";
        const uint32 number = ++conditionCounter;
        name[10] = static_cast<char>('0' + number / 100 % 10);
        name[11] = static_cast<char>('0' + number / 10 % 10);
        name[12] = static_cast<char>('0' + number % 10);
        const ObjectHandle made = asset_test::Make<T>(registry, TypeIdOf<T>(), owner.Handle(),
                                                      StringView(name, sizeof(name) - 1));
        T* const condition = Get<T>(made);
        if (condition == nullptr || !AddReference(made)) {
            return nullptr;
        }

        condition->probe = probe;
        return condition;
    }

    // probe를 새로 만들어 시험 조건 하나를 붙인다.
    world_condition_fixture::TestWorldCondition* Add() noexcept {
        if (!probes.TryEmplaceBack(env.allocator)) {
            return nullptr;
        }

        world_condition_fixture::TestConditionProbe& probe = probes[probes.Size() - 1];
        probe.sequence = &sequence;
        return AddCondition<world_condition_fixture::TestWorldCondition>(&probe);
    }

    // 식에 참조를 더한다(빈 handle도 넣는다).
    bool AddReference(ObjectHandle condition) noexcept {
        return asset_test::WithBorrow<world_condition_fixture::TestConditionOwner>(
            registry, owner.Handle(),
            [&](world_condition_fixture::TestConditionOwner& data) noexcept {
                return registry
                    .AddReference(access, owner.Handle(), data.query.conditions, condition)
                    .IsOk();
            });
    }

    // 식을 비운다.
    bool Clear() noexcept;

    Result<SharedPtr<const WorldConditionContextLayout>> MakeLayout() noexcept {
        return WorldConditionContextLayout::Make(env.types, *Schema(), "Test", counting);
    }

    Result<SharedPtr<const WorldConditionTemplate>>
    Build(const SharedPtr<const WorldConditionContextLayout>& layout) noexcept {
        return BuildWorldConditionTemplate(registry, access, Owner()->query, *Schema(), layout,
                                           "Test", counting);
    }

    asset_test::AssetEnv env;
    ObjectRegistry& registry;
    ObjectAccessContext access;
    // 실행 사본과 상태가 쓰는 allocator다.
    ConditionAllocator counting;
    // probe 주소가 바뀌지 않도록 미리 자리를 잡는다.
    Array<world_condition_fixture::TestConditionProbe> probes;
    // schema와 owner의 패키지다(에셋 Registry는 패키지 밖의 객체를 만들지 않는다).
    RootRef<Package> package;
    RootRef<Object> schema;
    RootRef<Object> owner;
    uint32 conditionCounter = 0;
    uint32 sequence = 0;
    bool registered = false;
};

} // namespace rocks::world_condition_test

#include <TestSupport/Test.h>

#include <Core/Memory/SystemAllocator.h>
#include <Engine/Engine.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/NFailAllocator.h>
#include <World/Actor.generated.h>

// 엔진이 소유하는 GC scheduler와 전체 수집 요청의 시험이다(GC 설계 17.4절 —
// Docs/Design/GarbageCollectionScale.ko.md).
using namespace rocks;
namespace engine_gc_tests_file {

// 엔진이 GC scheduler를 만들어 World에 빌려주고, 종료 때 World를 모두 파괴한 뒤 끝낸다. 엔진의
// 전체 수집 요청은 World의 요청이 된다(주기 간격이 아주 긴 FullCollection World도 요청으로는
// 수집한다).
TEST(Engine_OwnsGcSchedulerAndLendsItToWorlds) {
    SystemAllocator allocator;
    {
        EngineConfig config;
        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = 1.0 / 60.0;
        config.gcWorkers = 2;
        Engine engine(allocator);
        REQUIRE(engine.Initialize(config));
        REQUIRE(engine.GcScheduler() != nullptr);
        WorldCreateDesc desc;
        desc.name = "Gc";
        desc.gcSchedule.mode = WorldGcMode::FullCollection;
        desc.gcSchedule.fullCollectionIntervalSeconds = 1.0e9;
        // 회수 예산은 객체 수로 둔다(시간 예산은 선점에 따라 프레임 수가 달라진다).
        desc.gcSchedule.reclaimBudget = GcBudget{GcBudget::DefaultMaxObjects, 0};
        auto created = engine.CreateWorld(desc);
        REQUIRE(created);
        World& world = *created.Value();
        CHECK(world.GcScheduler() == engine.GcScheduler());
        auto actor = world.SpawnActor<Actor>();
        REQUIRE(actor);
        REQUIRE(world.DestroyActor(actor.Value()));
        REQUIRE(engine.RunFrame());
        REQUIRE(engine.RunFrame());
        // 간격이 지나지 않았으므로 아직 남아 있다.
        CHECK(world.Objects().InspectLifecycle(world.Access(), actor.Value()));
        engine.RequestFullCollection();
        REQUIRE(engine.RunFrame());
        REQUIRE(engine.RunFrame());
        CHECK(!world.Objects().InspectLifecycle(world.Access(), actor.Value()));
        REQUIRE(engine.Shutdown());
        CHECK(engine.GcScheduler() == nullptr);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// gcWorkers가 상한(64)을 넘으면 초기화가 InvalidArgument로 실패한다(조용히 자르지 않는다).
TEST(Engine_GcWorkersAboveLimitFailsInitialize) {
    SystemAllocator allocator;
    {
        EngineConfig config;
        config.modules = &test::ProcessModules();
        config.gcWorkers = EngineConfig::MaxGcWorkers + 1;
        Engine engine(allocator);
        CHECK(engine.Initialize(config).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// gcWorkers 0이면 scheduler를 만들지 않고 World는 직렬 표식이다.
TEST(Engine_GcWorkersZeroMeansSerialMarking) {
    SystemAllocator allocator;
    {
        EngineConfig config;
        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = 1.0 / 60.0;
        config.gcWorkers = 0;
        Engine engine(allocator);
        REQUIRE(engine.Initialize(config));
        CHECK(engine.GcScheduler() == nullptr);
        WorldCreateDesc desc;
        desc.name = "Serial";
        auto created = engine.CreateWorld(desc);
        REQUIRE(created);
        CHECK(created.Value()->GcScheduler() == nullptr);
        REQUIRE(engine.Shutdown());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 엔진의 scheduler는 worker마다 기록 넷을 잡아 두고 다시 쓴다. 프레임마다 나누는 쪽(GC 표식,
// 네트워크 송신)이 그때마다 할당하지 않게 한다.
TEST(Engine_GcSchedulerReusesItsRecords) {
    constexpr uint32 Workers = 2;
    SystemAllocator allocator;
    {
        test::NFailAllocator counted(allocator);
        EngineConfig config;
        config.modules = &test::ProcessModules();
        config.gcWorkers = Workers;
        Engine engine(counted);
        REQUIRE(engine.Initialize(config));
        REQUIRE(engine.GcScheduler() != nullptr);
        for (uint32 round = 0; round < 3; ++round) {
            WorkerTaskEvent events[Workers * 4];
            const uint64 before = counted.Attempts();
            for (WorkerTaskEvent& event : events) {
                auto made = engine.GcScheduler()->TryCreateEvent();
                REQUIRE(made);
                event = Move(made.Value());
            }

            CHECK(counted.Attempts() == before);
            for (WorkerTaskEvent& event : events) {
                CHECK(event.TryTrigger());
            }
        }

        REQUIRE(engine.Shutdown());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}
} // namespace engine_gc_tests_file

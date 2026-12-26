// 편집 메시의 비동기 충돌 시험이다(Docs/Design/DynamicMesh 4.6·6.5절). 작업의 취소와 실패는
// 기반의 시험(ProceduralMeshAsyncCollisionTests)이 확인한다.
#include "DynamicMeshCollisionTestSupport.h"

#include <Platform/Thread.h>
#include <RuntimeCollisionCookSubsystem.h>

using namespace dynamic_mesh_collision_test;

namespace dynamic_mesh_async_collision_tests_file {

struct AsyncBench {
    AsyncBench() noexcept
        : scheduler(allocator), started(scheduler.Start({.workerCount = 1}).IsOk()),
          type(RuntimeCollisionCookSubsystem::Type()),
          bench(Span<const WorldSubsystemType>(&type, 1), &scheduler) {
        ready = started && bench.ready && bench.UseTriangles() && bench.EditMesh(&BuildSlab);
        if (ready) {
            bench.Set([](DynamicMeshComponent& mesh) noexcept { mesh.SetUseAsyncCooking(true); });
        }
    }

    ~AsyncBench() {
        bench.world.Reset();
        if (started) {
            CHECK(scheduler.Shutdown());
        }
    }

    bool IsPending() noexcept {
        bool pending = false;
        bench.Set(
            [&](DynamicMeshComponent& mesh) noexcept { pending = mesh.IsCollisionPending(); });
        return pending;
    }

    bool Raise(double height) noexcept {
        return bench.EditMesh([&](DynamicMesh& mesh) noexcept { return RaiseAll(mesh, height); })
            .IsOk();
    }

    bool Remove(uint32 triangle) noexcept {
        return bench
            .EditMesh([&](DynamicMesh& mesh) noexcept {
                CHECK(mesh.RemoveTriangle(triangle) == MeshEditStatus::Ok);
                return Result<void>::Success();
            })
            .IsOk();
    }

    // 보낸 작업이 끝나기를 기다린다. 결과는 다음 갱신이 넣는다.
    void Wait() noexcept {
        while (scheduler.Stats().inFlight != 0) {
            platform::YieldThread();
        }
    }

    SystemAllocator allocator;
    WorkerScheduler scheduler;
    bool started = false;
    WorldSubsystemType type;
    CollisionBench bench;
    bool ready = false;
};

// 만드는 동안 고친 것은, 위치만 고쳤어도 끝난 뒤 지금 메시로 다시 만든다.
TEST(DynamicMeshAsyncCollision_EditsWhileCookingAreCaughtUp) {
    AsyncBench async;
    REQUIRE(async.ready && !async.IsPending());
    CollisionBench& bench = async.bench;
    REQUIRE(async.Remove(1) && async.IsPending());
    // 앞 형상으로 부딪친다. 지운 삼각형은 번호가 없다.
    CHECK(bench.TriangleAt(1) == -1 && bench.TriangleAt(0) == 0);
    REQUIRE(bench.Step(1));
    async.Wait();
    REQUIRE(async.Raise(30.0) && async.IsPending());
    CHECK(bench.HitsAt(20.0, 20.0, SlabHeight));

    // 끝난 작업이 들어가고, 고친 위치의 작업이 다시 간다.
    REQUIRE(bench.Step(1) && async.IsPending());
    CHECK(bench.TriangleAt(1) == -2 && bench.HitsAt(20.0, 20.0, SlabHeight));
    async.Wait();
    REQUIRE(bench.Step(1) && !async.IsPending());
    CHECK(bench.HitsAt(20.0, 20.0, 30.0) && bench.TriangleAt(3) == 3);

    // 기다리는 것이 없으면 위치는 바로 들어간다.
    REQUIRE(async.Raise(35.0));
    CHECK(!async.IsPending() && bench.HitsAt(20.0, 20.0, 35.0));
}

// 미루는 동안에는 작업도 부탁하지 않는다. 미루기 전에 부탁한 것은 들어간다.
TEST(DynamicMeshAsyncCollision_HoldsBeforeCooking) {
    AsyncBench async;
    REQUIRE(async.ready);
    CollisionBench& bench = async.bench;
    REQUIRE(async.Remove(1) && bench.Step(1));
    bench.Set([](DynamicMeshComponent& mesh) noexcept { mesh.HoldCollisionUpdates(true); });
    REQUIRE(async.Remove(2));
    async.Wait();
    REQUIRE(bench.Step(1) && !async.IsPending());
    // 처음 작업은 첫 편집의 메시로 만들었다.
    CHECK(bench.TriangleAt(1) == -2 && bench.TriangleAt(2) == -1);

    bench.Set([](DynamicMeshComponent& mesh) noexcept { mesh.UpdateCollision(); });
    CHECK(async.IsPending());
    bench.Set([](DynamicMeshComponent& mesh) noexcept { mesh.BuildPendingCollision(); });
    CHECK(!async.IsPending() && bench.TriangleAt(2) == -2 && bench.TriangleAt(3) == 3);
}

} // namespace dynamic_mesh_async_collision_tests_file

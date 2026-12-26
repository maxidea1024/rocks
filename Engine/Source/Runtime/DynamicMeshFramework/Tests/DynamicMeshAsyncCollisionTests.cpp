// 편집 메시의 비동기 충돌 시험이다(Docs/Design/DynamicMesh 4.6·6.5절). 작업의 취소와 실패는
// 기반의 시험(ProceduralMeshAsyncCollisionTests)이 확인한다.
#include "DynamicMeshCollisionTestSupport.h"

#include <Platform/Thread.h>
#include <ProceduralMesh/Private/RuntimeCollisionCookSubsystem.h>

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

// 미루기 시작할 때 아직 시작하지 않은 것은 함께 미룬다. 도는 작업은 앞서 부탁한 메시로 끝난다.
TEST(DynamicMeshAsyncCollision_HoldingTakesBackWaitingWork) {
    AsyncBench async;
    REQUIRE(async.ready);
    CollisionBench& bench = async.bench;
    const auto hold = [&](bool held) noexcept {
        bench.Set([&](DynamicMeshComponent& mesh) noexcept { mesh.HoldCollisionUpdates(held); });
    };
    REQUIRE(async.Remove(1) && async.IsPending());
    hold(true);
    CHECK(!async.IsPending());
    REQUIRE(bench.Step(1) && !async.IsPending());
    CHECK(bench.TriangleAt(1) == -1 && bench.TriangleAt(0) == 0);
    hold(false);
    REQUIRE(async.IsPending() && bench.Step(1));

    // 도는 동안 바꾼 것은 끝난 뒤의 작업을 기다린다. 그것도 거둔다.
    REQUIRE(async.Remove(2));
    hold(true);
    REQUIRE(async.Remove(3));
    async.Wait();
    REQUIRE(bench.Step(1) && !async.IsPending());
    CHECK(bench.TriangleAt(1) == -2 && bench.TriangleAt(2) == -1 && bench.TriangleAt(3) == -1);
    hold(false);
    CHECK(async.IsPending());
    bench.Set([](DynamicMeshComponent& mesh) noexcept { mesh.BuildPendingCollision(); });
    CHECK(bench.TriangleAt(2) == -2 && bench.TriangleAt(3) == -2 && bench.TriangleAt(0) == 0);
}

// 만들지 못한 형상은 메시를 다시 바꾸지 않아도 UpdateCollision이 다시 만들어 본다.
TEST(DynamicMeshAsyncCollision_UpdateRetriesAFailedShape) {
    AsyncBench async;
    REQUIRE(async.ready);
    CollisionBench& bench = async.bench;
    detail::RuntimeCollisionCookTestHooks hooks;
    hooks.failCook = ErrorCode::OutOfMemory;
    detail::SetCookHooksForTesting(&hooks);
    const bool sent = async.Remove(1) && bench.Step(1);
    detail::SetCookHooksForTesting(nullptr);
    async.Wait();
    REQUIRE(sent && bench.Step(1));
    CHECK(!async.IsPending() && bench.TriangleAt(1) == -1);

    bench.Set([](DynamicMeshComponent& mesh) noexcept { mesh.UpdateCollision(); });
    REQUIRE(async.IsPending() && bench.Step(1));
    async.Wait();
    REQUIRE(bench.Step(1) && !async.IsPending());
    CHECK(bench.TriangleAt(1) == -2 && bench.TriangleAt(0) == 0);
    // 다 맞았으면 아무 일도 하지 않는다.
    bench.Set([](DynamicMeshComponent& mesh) noexcept { mesh.UpdateCollision(); });
    CHECK(!async.IsPending());
}

} // namespace dynamic_mesh_async_collision_tests_file

// 편집 메시의 비동기 충돌 시험이다(Docs/Design/DynamicMesh 4.6·6.5절). 작업의 취소와 실패는
// 기반의 시험(ProceduralMeshAsyncCollisionTests)이 확인한다.
#include "DynamicMeshCollisionTestSupport.h"

#include <Platform/Thread.h>
#include <ProceduralMesh/Private/RuntimeCollisionCookSubsystem.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>

namespace dynamic_mesh_async_collision_tests_file {

using namespace dynamic_mesh_collision_test;

struct AsyncBench {
    explicit AsyncBench(bool hitUvs = false) noexcept
        : scheduler(allocator), started(scheduler.Start({.workerCount = 1}).IsOk()),
          type(RuntimeCollisionCookSubsystem::Type()),
          bench(Span<const WorldSubsystemType>(&type, 1), &scheduler, hitUvs) {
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

    // 법선만 바꾼다. 충돌하는 면은 그대로다.
    bool TurnNormals(float x) noexcept {
        return bench
            .EditMesh([&](DynamicMesh& mesh) noexcept {
                MeshAttributes& attributes = mesh.Attributes();
                if (attributes.Normals() == nullptr &&
                    (!attributes.EnableNormals() || !attributes.Normals()->CreatePerVertex())) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                for (const uint32 element : attributes.Normals()->Elements()) {
                    CHECK(attributes.Normals()->SetValue(element, Vec3(x, 0.0f, 1.0f)) ==
                          MeshEditStatus::Ok);
                }

                return Result<void>::Success();
            })
            .IsOk();
    }

    bool UseMaterial(uint32 triangle, uint32 material) noexcept {
        return bench
            .EditMesh([&](DynamicMesh& mesh) noexcept {
                MeshAttributes& attributes = mesh.Attributes();
                if (attributes.MaterialIds() == nullptr && !attributes.EnableMaterialIds()) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                CHECK(attributes.MaterialIds()->Set(triangle, material) == MeshEditStatus::Ok);
                return Result<void>::Success();
            })
            .IsOk();
    }

    void Hold(bool held) noexcept {
        bench.Set([&](DynamicMeshComponent& mesh) noexcept { mesh.HoldCollisionUpdates(held); });
    }

    void Defer(bool enabled) noexcept {
        bench.Set(
            [&](DynamicMeshComponent& mesh) noexcept { mesh.SetDeferCollisionUpdates(enabled); });
    }

    void Update() noexcept {
        bench.Set([](DynamicMeshComponent& mesh) noexcept { mesh.UpdateCollision(); });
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

// 매 프레임 법선이나 색을 바꾸는 메시가 작업을 끝없이 보내지 않는다. 면의 머티리얼을 바꾼 것은
// 끝난 형상과 다르므로 다시 만든다.
TEST(DynamicMeshAsyncCollision_AttributeEditsDoNotCookAgain) {
    AsyncBench async;
    REQUIRE(async.ready && async.TurnNormals(0.1f) && !async.IsPending());
    CollisionBench& bench = async.bench;
    // 시작하지 않은 작업과 도는 작업을 만나는 편집이다.
    REQUIRE(async.Remove(1) && async.TurnNormals(0.2f) && bench.Step(1));
    REQUIRE(async.TurnNormals(0.3f) && async.IsPending());
    async.Wait();
    REQUIRE(bench.Step(1));
    CHECK(!async.IsPending() && bench.TriangleAt(1) == -2 && bench.TriangleAt(0) == 0);

    REQUIRE(async.Remove(2) && bench.Step(1) && async.UseMaterial(3, 1));
    async.Wait();
    REQUIRE(bench.Step(1));
    CHECK(async.IsPending() && bench.TriangleAt(2) == -2);
    async.Wait();
    REQUIRE(bench.Step(1));
    CHECK(!async.IsPending() && bench.TriangleAt(3) == 3);
}

// 작업이 도는 동안 고친 UV는 끝난 형상과 다르므로 한 번 더 만든다. 그 뒤의 색 편집은 아니다.
TEST(DynamicMeshAsyncCollision_UvEditsAreCaughtUp) {
    AsyncBench async(true);
    REQUIRE(async.ready);
    CollisionBench& bench = async.bench;
    const auto setUvs = [&](float scale) noexcept {
        return bench.EditMesh([&](DynamicMesh& mesh) noexcept { return SetSlabUvs(mesh, scale); })
            .IsOk();
    };
    REQUIRE(setUvs(1.0f) && async.IsPending() && bench.Step(1) && setUvs(2.0f));
    async.Wait();
    REQUIRE(bench.Step(1));
    // 앞 UV로 부딪치는 동안 새 형상을 만든다.
    CHECK(async.IsPending() && bench.HasSlabUvs(1.0f));
    REQUIRE(async.TurnNormals(0.1f));
    async.Wait();
    REQUIRE(bench.Step(1));
    CHECK(!async.IsPending() && bench.HasSlabUvs(2.0f));
    REQUIRE(async.TurnNormals(0.2f));
    CHECK(!async.IsPending());
}

// UV를 빼면 메모리가 줄므로, 만들지 못한 형상을 다시 만들어 본다.
TEST(DynamicMeshAsyncCollision_DisablingUvsRetriesAFailedShape) {
    AsyncBench async(true);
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

    bench.Set([](DynamicMeshComponent& mesh) noexcept { mesh.SetDisableUvHitResults(true); });
    REQUIRE(async.IsPending() && bench.Step(1));
    async.Wait();
    REQUIRE(bench.Step(1) && !async.IsPending());
    CHECK(bench.TriangleAt(1) == -2 && bench.TriangleAt(0) == 0);
}

TEST(DynamicMeshAsyncCollision_AttributeEditsDoNotRetryAFailedShape) {
    AsyncBench async;
    REQUIRE(async.ready && async.TurnNormals(0.1f));
    CollisionBench& bench = async.bench;
    detail::RuntimeCollisionCookTestHooks hooks;
    hooks.failCook = ErrorCode::OutOfMemory;
    detail::SetCookHooksForTesting(&hooks);
    // 도는 동안 바꾼 것도 실패를 되풀이하지 않는다.
    const bool sent = async.Remove(1) && bench.Step(1) && async.TurnNormals(0.2f);
    detail::SetCookHooksForTesting(nullptr);
    async.Wait();
    REQUIRE(sent && bench.Step(1) && !async.IsPending());
    REQUIRE(async.TurnNormals(0.3f));
    CHECK(!async.IsPending() && bench.TriangleAt(1) == -1);

    // 모양을 바꾸면 다시 만든다.
    REQUIRE(async.Raise(20.0) && async.IsPending() && bench.Step(1));
    async.Wait();
    REQUIRE(bench.Step(1));
    CHECK(!async.IsPending() && bench.TriangleAt(1) == -2 && bench.HitsAt(20.0, 20.0, 20.0));
}

// 이미 미루는 중에 다른 미루기를 켜도 UpdateCollision으로 부탁한 작업은 남는다.
TEST(DynamicMeshAsyncCollision_SecondHoldKeepsRequestedWork) {
    AsyncBench async;
    REQUIRE(async.ready);
    CollisionBench& bench = async.bench;
    async.Defer(true);
    REQUIRE(async.Remove(1) && !async.IsPending());
    async.Update();
    async.Hold(true);
    CHECK(async.IsPending());
    async.Hold(false);
    REQUIRE(async.IsPending() && bench.Step(1));
    async.Wait();
    REQUIRE(bench.Step(1));
    CHECK(!async.IsPending() && bench.TriangleAt(1) == -2);

    async.Defer(false);
    async.Hold(true);
    REQUIRE(async.Remove(2) && !async.IsPending());
    async.Update();
    async.Defer(true);
    REQUIRE(async.IsPending() && bench.Step(1));
    async.Wait();
    REQUIRE(bench.Step(1));
    CHECK(!async.IsPending() && bench.TriangleAt(2) == -2);
}

// 끝난 형상이 낸 겹침 이벤트에서 미루기 시작하면, 도는 동안 바꾼 것도 함께 미룬다.
TEST(DynamicMeshAsyncCollision_OverlapHandlersCanHold) {
    AsyncBench async;
    REQUIRE(async.ready);
    CollisionBench& bench = async.bench;
    // 겹침은 단순 형상으로 찾는다.
    bench.Set([](DynamicMeshComponent& mesh) noexcept { mesh.SetComplexAsSimpleCollision(false); });
    REQUIRE(bench.Step(1));
    async.Wait();
    REQUIRE(bench.Step(1) && !async.IsPending());

    auto actor = bench.world->SpawnActor<Actor>();
    REQUIRE(actor);
    auto trigger = bench.world->AddComponent<BoxComponent>(actor.Value());
    REQUIRE(trigger);
    uint32 overlaps = 0;
    REQUIRE(bench.world->With<BoxComponent>(
        trigger.Value(), [&](BoxComponent& box) noexcept -> Result<void> {
            if (auto sized = box.SetBoxExtent(Vec3d(500.0, 500.0, 500.0)); !sized) {
                return sized;
            }

            if (auto set = box.SetCollisionResponseToAllChannels(CollisionResponse::Overlap);
                !set) {
                return set;
            }

            auto bound = box.componentOverlapBegan.TryAddLambda(
                [&](WeakObjectRef<PrimitiveComponent>, WeakObjectRef<Actor>,
                    WeakObjectRef<PrimitiveComponent> other, bool, const HitResult&) noexcept {
                    if (other.Handle() == bench.component && overlaps++ == 0) {
                        async.Hold(true);
                    }
                });
            return bound ? Result<void>::Success() : Result<void>::Failure(bound.Error());
        }));
    REQUIRE(bench.Step(1) && overlaps == 0);

    const auto useBox = [&](double top) noexcept {
        DynamicMeshSimpleCollision shapes(bench.allocator);
        CollisionBox box;
        box.center = Vec3d(SlabCell, 50.0, top - 10.0);
        box.size = Vec3d(400.0, 400.0, 20.0);
        return shapes.boxes.TryPushBack(box) &&
               bench.Edit([&](DynamicMeshComponent& mesh) noexcept {
                   return mesh.SetSimpleCollision(shapes);
               });
    };
    REQUIRE(useBox(70.0) && bench.Step(1) && useBox(90.0));
    async.Wait();
    REQUIRE(bench.Step(1));
    CHECK(overlaps == 1 && !async.IsPending() && bench.HitsAt(20.0, 20.0, 70.0));
    async.Hold(false);
    REQUIRE(async.IsPending() && bench.Step(1));
    async.Wait();
    REQUIRE(bench.Step(1));
    CHECK(!async.IsPending() && bench.HitsAt(20.0, 20.0, 90.0));
}

} // namespace dynamic_mesh_async_collision_tests_file

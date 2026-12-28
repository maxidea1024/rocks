// 절차 메시 컴포넌트의 비동기 충돌 시험이다(Docs/Design/DynamicMesh 4.6·4.8절).
#include "../Private/RuntimeCollisionCookSubsystem.h"
#include "../Private/RuntimeCollisionCookTestHooks.h"
#include "ProceduralMeshComponentTestSupport.h"

#include <Base/Compiler.h>
#include <Collision/BodyMaterial.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Object/SoftObjectRef.h>
#include <Platform/Atomics.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <ProceduralMesh/ProceduralMeshSlicing.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>

namespace procedural_mesh_async_collision_tests_file {

using namespace procedural_mesh_component_test_support;

constexpr uint32 MaxGateEntries = 1024;
constexpr double Side = 40.0;
constexpr float ConvexHalf = 20.0f;

// 작업 스레드가 형상을 만들기 전에 시험이 풀 때까지 세운다. 작업 스레드가 하나일 때 쓴다.
class CookGate {
public:
    CookGate() noexcept : entered_(0, MaxGateEntries), released_(0, MaxGateEntries) {
    }

    static void Pass(void* gate) noexcept {
        static_cast<CookGate*>(gate)->PassOne();
    }

    // 다음 작업이 들어올 때까지 기다린다.
    bool WaitEntered() noexcept {
        return entered_.Wait() == platform::WaitResult::Signaled;
    }

    void ReleaseOne() noexcept {
        CHECK(released_.Release());
    }

    // 세운 것을 풀고 더 세우지 않는다.
    void Open() noexcept {
        platform::AtomicStore(&open_, 1u);
        (void)released_.Release();
    }

    // 지금까지 들어온 작업 수다.
    uint32 Entries() const noexcept {
        return platform::AtomicLoad(&entries_);
    }

private:
    void PassOne() noexcept {
        (void)platform::AtomicFetchAdd(&entries_, 1u);
        (void)entered_.Release();
        if (platform::AtomicLoad(&open_) == 0u) {
            (void)released_.Wait();
        }
    }

    platform::Semaphore entered_;
    platform::Semaphore released_;
    uint32 entries_ = 0;
    uint32 open_ = 0;
};

class HooksScope {
public:
    explicit HooksScope(const detail::RuntimeCollisionCookTestHooks& hooks) noexcept {
        detail::SetCookHooksForTesting(&hooks);
    }

    ~HooksScope() {
        detail::SetCookHooksForTesting(nullptr);
    }

    HooksScope(const HooksScope&) = delete;
    HooksScope& operator=(const HooksScope&) = delete;
};

// 작업 스레드 하나다.
struct Worker {
    Worker() noexcept : scheduler(allocator) {
        started = scheduler.Start({.workerCount = 1}).IsOk();
    }

    ~Worker() {
        if (started) {
            CHECK(scheduler.Shutdown());
        }
    }

    SystemAllocator allocator;
    WorkerScheduler scheduler;
    bool started = false;
};

enum class Gated : uint8 {
    No,
    Yes
};

// 비동기 충돌을 켠 컴포넌트 하나와 작업 스레드 하나다.
//
// 사용 예:
//   AsyncBench async(Gated::Yes);
//   REQUIRE(async.ready);
//   REQUIRE(async.bench.CreateQuad(0, Quad(0.0f, 10.0f)));
//   REQUIRE(async.StartCook());   // 작업이 돌고 있다
//   REQUIRE(async.FinishCook());  // 결과가 들어갔다
struct AsyncBench {
    explicit AsyncBench(Gated gated = Gated::No, WorldKind kind = WorldKind::Game) noexcept
        : hooksScope(hooks), type(RuntimeCollisionCookSubsystem::Type()),
          bench(kind, Span<const WorldSubsystemType>(&type, 1), &worker.scheduler) {
        if (gated == Gated::Yes) {
            hooks.beforeCook = &CookGate::Pass;
            hooks.context = &gate;
        }

        ready = worker.started && bench.ready;
        if (ready) {
            SetAsync(true);
        }
    }

    ~AsyncBench() {
        // World가 도는 작업을 기다리기 전에 푼다.
        gate.Open();
    }

    void SetAsync(bool enabled) noexcept {
        CHECK(bench.Edit([&](ProceduralMeshComponent& mesh) noexcept {
            mesh.SetUseAsyncCooking(enabled);
            return Result<void>::Success();
        }));
    }

    bool IsPending() noexcept {
        return bench.Of(
            [](ProceduralMeshComponent& mesh) noexcept { return mesh.IsCollisionPending(); });
    }

    // 보낸 작업이 모두 끝날 때까지 기다린다.
    void WaitForWorker() noexcept {
        while (worker.scheduler.Stats().inFlight != 0) {
            platform::YieldThread();
        }
    }

    // 기다리는 작업을 보내고 작업 스레드가 시작할 때까지 기다린다(Gated::Yes).
    bool StartCook() noexcept {
        return bench.Step(1) && gate.WaitEntered();
    }

    // 도는 작업을 끝내고 결과를 적용한다(Gated::Yes). 다시 만들 것이 있으면 그 작업도 보낸다.
    bool FinishCook() noexcept {
        gate.ReleaseOne();
        WaitForWorker();
        return bench.Step(1);
    }

    // 기다리는 작업을 보내고 끝내고 적용한다(Gated::No).
    bool Cook() noexcept {
        if (!bench.Step(1)) {
            return false;
        }

        WaitForWorker();
        return bench.Step(1);
    }

    CookGate gate;
    detail::RuntimeCollisionCookTestHooks hooks;
    HooksScope hooksScope;
    Worker worker;
    WorldSubsystemType type;
    MeshBench bench;
    bool ready = false;
};

int32 SectionAt(MeshBench& bench, double x) noexcept {
    HitResult hit;
    if (!bench.Trace(x, Side, hit, ComplexQuery())) {
        return -2;
    }

    return bench.Of([&](ProceduralMeshComponent& mesh) noexcept {
        return mesh.SectionFromCollisionFace(hit.faceIndex);
    });
}

TEST(ProceduralMeshAsyncCollision_FirstShapeArrivesLater) {
    AsyncBench async(Gated::Yes);
    REQUIRE(async.ready);
    REQUIRE(async.bench.CreateQuad(0, Quad(0.0f, 10.0f)));
    CHECK(async.IsPending());
    CHECK(!HasBody(async.bench));
    REQUIRE(async.StartCook());
    CHECK(async.IsPending());
    CHECK(!HasBody(async.bench));
    CHECK(async.bench.Of([](ProceduralMeshComponent& mesh) noexcept {
        return mesh.SectionFromCollisionFace(0);
    }) == -1);
    REQUIRE(async.FinishCook());
    CHECK(!async.IsPending());
    CHECK(async.bench.HitsAt(50.0, Side, 10.0));
    CHECK(async.gate.Entries() == 1);
}

// 만드는 동안 앞 형상으로 부딪치고, 삼각형 번호도 앞 형상의 구간을 가리킨다.
TEST(ProceduralMeshAsyncCollision_OldShapeStaysUntilTheNewOne) {
    AsyncBench async(Gated::Yes);
    REQUIRE(async.ready);
    async.SetAsync(false);
    REQUIRE(async.bench.CreateQuad(1, Quad(200.0f, 5.0f)));
    async.SetAsync(true);
    // 한 프레임에 여러 번 바꿔도 작업은 하나다.
    REQUIRE(async.bench.CreateQuad(0, Quad(0.0f, 10.0f)));
    REQUIRE(async.bench.CreateQuad(2, Quad(400.0f, 30.0f)));
    REQUIRE(async.bench.MoveQuad(1, Quad(200.0f, 20.0f)));
    REQUIRE(async.StartCook());
    CHECK(async.bench.Misses(50.0, Side));
    CHECK(async.bench.HitsAt(250.0, Side, 5.0));
    CHECK(SectionAt(async.bench, 250.0) == 1);

    REQUIRE(async.FinishCook());
    CHECK(!async.IsPending());
    CHECK(async.bench.HitsAt(50.0, Side, 10.0));
    CHECK(async.bench.HitsAt(250.0, Side, 20.0));
    CHECK(async.bench.HitsAt(450.0, Side, 30.0));
    CHECK(SectionAt(async.bench, 50.0) == 0);
    CHECK(SectionAt(async.bench, 250.0) == 1);
    CHECK(SectionAt(async.bench, 450.0) == 2);
    CHECK(async.gate.Entries() == 1);
}

// 도는 동안 바꾸면 그 결과를 쓴 뒤 지금 값으로 다시 만든다.
TEST(ProceduralMeshAsyncCollision_EditsWhileRunningCookAgain) {
    AsyncBench async(Gated::Yes);
    REQUIRE(async.ready);
    REQUIRE(async.bench.CreateQuad(0, Quad(0.0f, 10.0f)));
    REQUIRE(async.StartCook());
    REQUIRE(async.bench.CreateQuad(0, Quad(0.0f, 20.0f)));
    REQUIRE(async.bench.CreateQuad(0, Quad(0.0f, 30.0f)));
    REQUIRE(async.FinishCook());
    CHECK(async.IsPending());
    CHECK(async.bench.HitsAt(50.0, Side, 10.0));

    // 앞 결과를 넣은 갱신이 다음 작업을 보냈다.
    REQUIRE(async.gate.WaitEntered());
    REQUIRE(async.FinishCook());
    CHECK(!async.IsPending());
    CHECK(async.bench.HitsAt(50.0, Side, 30.0));
    CHECK(async.gate.Entries() == 2);
}

TEST(ProceduralMeshAsyncCollision_VertexUpdatesFollowTheCook) {
    AsyncBench async(Gated::Yes);
    REQUIRE(async.ready);
    REQUIRE(async.bench.CreateQuad(0, Quad(0.0f, 10.0f)));
    REQUIRE(async.StartCook());
    REQUIRE(async.bench.MoveQuad(0, Quad(0.0f, 30.0f)));
    REQUIRE(async.FinishCook());
    CHECK(!async.IsPending());
    CHECK(async.bench.HitsAt(50.0, Side, 30.0));

    // 기다리는 것이 없으면 위치는 바로 간다.
    REQUIRE(async.bench.MoveQuad(0, Quad(0.0f, 45.0f)));
    CHECK(!async.IsPending());
    CHECK(async.bench.HitsAt(50.0, Side, 45.0));
    CHECK(async.gate.Entries() == 1);
}

TEST(ProceduralMeshAsyncCollision_TurningOffBuildsAtOnce) {
    AsyncBench async(Gated::Yes);
    REQUIRE(async.ready);
    REQUIRE(async.bench.CreateQuad(0, Quad(0.0f, 10.0f)));
    REQUIRE(async.StartCook());
    async.SetAsync(false);
    CHECK(!async.IsPending());
    CHECK(async.bench.HitsAt(50.0, Side, 10.0));
    REQUIRE(async.bench.CreateQuad(0, Quad(0.0f, 40.0f)));
    // 늦게 끝난 작업이 새 형상을 덮지 않는다.
    REQUIRE(async.FinishCook());
    CHECK(async.bench.HitsAt(50.0, Side, 40.0));

    // 껐다 켠 뒤 보낸 작업도 버린 작업과 섞이지 않는다.
    async.SetAsync(true);
    REQUIRE(async.bench.CreateQuad(0, Quad(0.0f, 50.0f)));
    REQUIRE(async.StartCook());
    REQUIRE(async.FinishCook());
    CHECK(async.bench.HitsAt(50.0, Side, 50.0));
}

// 보낸 뒤에 배율을 바꿔도 지금 배율의 형상이 된다.
TEST(ProceduralMeshAsyncCollision_ScaleChangeWhileRunning) {
    constexpr double Scale = 2.0;
    AsyncBench async(Gated::Yes);
    REQUIRE(async.ready);
    REQUIRE(async.bench.CreateQuad(0, Quad(200.0f, 10.0f)));
    REQUIRE(AddBoxConvex(async.bench, ConvexHalf));
    REQUIRE(async.bench.Edit([](ProceduralMeshComponent& mesh) noexcept {
        mesh.SetUseComplexAsSimpleCollision(false);
        return Result<void>::Success();
    }));
    REQUIRE(async.StartCook());
    REQUIRE(async.bench.Edit([](ProceduralMeshComponent& mesh) noexcept {
        return mesh.SetRelativeTransform(
            Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d(Scale, Scale, Scale)));
    }));
    REQUIRE(async.FinishCook());
    CHECK(async.bench.HitsAt(500.0, Side, Scale * 10.0, ComplexQuery()));
    CHECK(async.bench.HitsAt(0.0, 0.0, Scale * ConvexHalf));
}

TEST(ProceduralMeshAsyncCollision_DestroyedWhileRunning) {
    LogCounts logs;
    AsyncBench async(Gated::Yes);
    REQUIRE(logs.ready && async.ready);
    REQUIRE(async.bench.CreateQuad(0, Quad(0.0f, 10.0f)));
    REQUIRE(async.StartCook());
    const uint32 before = logs.Warnings();
    REQUIRE(async.bench.world->DestroyComponent(async.bench.component));
    REQUIRE(async.FinishCook());
    CHECK(async.bench.Misses(50.0, Side));
    CHECK(logs.Warnings() == before);
    CHECK(logs.Errors() == 0);
}

// World를 닫을 때 작업 하나는 돌고 하나는 스케줄러에서 기다린다.
TEST(ProceduralMeshAsyncCollision_WorldClosesWithCooksInFlight) {
    AsyncBench async(Gated::Yes);
    REQUIRE(async.ready);
    REQUIRE(async.bench.CreateQuad(0, Quad(0.0f, 10.0f)));
    async.bench.component = async.bench.Add();
    REQUIRE(!async.bench.component.IsNull());
    async.SetAsync(true);
    REQUIRE(async.bench.CreateQuad(0, Quad(200.0f, 10.0f)));
    REQUIRE(async.StartCook());
    CHECK(async.worker.scheduler.Stats().inFlight == 2);
    async.gate.Open();
    CHECK(async.bench.world->Shutdown());
    async.bench.world.Reset();
    CHECK(async.worker.scheduler.Stats().inFlight == 0);
}

// World를 닫으면 스케줄러에서 기다리던 작업은 돌지 않는다. 도는 작업은 나머지가 모두 거둬진 뒤에야
// 끝난다.
TEST(ProceduralMeshAsyncCollision_ClosingRevokesWaitingCooks) {
    struct LastCook {
        static void WaitUntilAlone(void* self) noexcept {
            auto& cook = *static_cast<LastCook*>(self);
            (void)platform::AtomicFetchAdd(&cook.entries, 1u);
            (void)cook.closing.Wait();
            while (cook.scheduler->Stats().inFlight > 1) {
                platform::YieldThread();
            }
        }

        WorkerScheduler* scheduler = nullptr;
        platform::Semaphore closing{0, MaxGateEntries};
        uint32 entries = 0;
    };

    constexpr uint32 MeshCount = 3;
    LastCook last;
    AsyncBench async;
    REQUIRE(async.ready);
    last.scheduler = &async.worker.scheduler;
    async.hooks.beforeCook = &LastCook::WaitUntilAlone;
    async.hooks.context = &last;
    REQUIRE(async.bench.CreateQuad(0, Quad(0.0f, 10.0f)));
    for (uint32 index = 1; index < MeshCount; ++index) {
        async.bench.component = async.bench.Add();
        REQUIRE(!async.bench.component.IsNull());
        async.SetAsync(true);
        REQUIRE(async.bench.CreateQuad(0, Quad(200.0f * static_cast<float>(index), 10.0f)));
    }

    REQUIRE(async.bench.Step(1));
    CHECK(async.worker.scheduler.Stats().inFlight == MeshCount);
    CHECK(last.closing.Release());
    CHECK(async.bench.world->Shutdown());
    async.bench.world.Reset();
    CHECK(async.worker.scheduler.Stats().inFlight == 0);
    CHECK(platform::AtomicLoad(&last.entries) <= 1);
}

// 없앤 컴포넌트의 작업은 차례를 기다리지 않고 바로 거둔다.
TEST(ProceduralMeshAsyncCollision_DestroyRevokesAWaitingCook) {
    AsyncBench async(Gated::Yes);
    REQUIRE(async.ready);
    REQUIRE(async.bench.CreateQuad(0, Quad(0.0f, 10.0f)));
    REQUIRE(async.StartCook());
    const ObjectHandle first = async.bench.component;
    async.bench.component = async.bench.Add();
    REQUIRE(!async.bench.component.IsNull());
    async.SetAsync(true);
    REQUIRE(async.bench.CreateQuad(0, Quad(200.0f, 10.0f)));
    REQUIRE(async.bench.Step(1));
    CHECK(async.worker.scheduler.Stats().inFlight == 2);
    REQUIRE(async.bench.world->DestroyComponent(async.bench.component) &&
            async.bench.world->Settle());
    REQUIRE(async.worker.scheduler.Stats().inFlight == 1);

    async.bench.component = first;
    REQUIRE(async.FinishCook());
    CHECK(async.bench.HitsAt(50.0, Side, 10.0));
    CHECK(async.gate.Entries() == 1);
}

// 작업 스레드가 형상을 만드는 동안에도 물리 스텝은 돈다.
TEST(ProceduralMeshAsyncCollision_BodiesKeepFallingWhileCooking) {
    constexpr int FallSteps = 30;
    AsyncBench async(Gated::Yes);
    REQUIRE(async.ready);
    async.SetAsync(false);
    REQUIRE(AddBoxConvex(async.bench, ConvexHalf));
    REQUIRE(async.bench.Edit([](ProceduralMeshComponent& mesh) noexcept {
        mesh.SetSimulatePhysics(true);
        return Result<void>::Success();
    }));
    const ObjectHandle falling = async.bench.component;
    async.bench.component = async.bench.Add();
    REQUIRE(!async.bench.component.IsNull());
    async.SetAsync(true);
    REQUIRE(async.bench.CreateQuad(0, Quad(500.0f, 10.0f)));
    REQUIRE(async.StartCook());
    REQUIRE(async.bench.Step(FallSteps));
    CHECK(async.IsPending());
    async.bench.component = falling;
    CHECK(async.bench.Of([](ProceduralMeshComponent& mesh) noexcept {
        return mesh.WorldLocation().z;
    }) < -50.0);
}

// 자른 두 조각은 바로 충돌한다. 자르기 전 형상이 남아 새 조각과 겹치지 않는다.
TEST(ProceduralMeshAsyncCollision_SlicesBuildAtOnce) {
    AsyncBench async(Gated::Yes);
    REQUIRE(async.ready);
    REQUIRE(async.bench.CreateQuad(0, Quad(0.0f, 10.0f)));
    REQUIRE(async.StartCook());
    REQUIRE(async.FinishCook());

    ProceduralMeshSliceOptions options;
    options.createOtherHalf = true;
    auto sliced = SliceProceduralMesh(*async.bench.world, async.bench.component, Vec3d(50, 0, 0),
                                      Vec3d(1, 0, 0), options);
    REQUIRE(sliced && !sliced.Value().IsNull());
    CHECK(!async.IsPending());
    CHECK(async.bench.HitsAt(75.0, Side, 10.0));
    CHECK(async.bench.Misses(25.0, Side));
    async.bench.component = sliced.Value();
    CHECK(!async.IsPending());
    CHECK(async.bench.HitsAt(25.0, Side, 10.0));
    CHECK(async.bench.Misses(75.0, Side));
    CHECK(async.bench.Of(
        [](ProceduralMeshComponent& mesh) noexcept { return mesh.UsesAsyncCooking(); }));
    REQUIRE(async.bench.Step(2));
    CHECK(async.gate.Entries() == 1);
}

// 구간을 지우고 새 형상을 기다리는 동안 재질을 바꿔도, 아직 남은 삼각형은 제 구간의 재질을 쓴다.
TEST(ProceduralMeshAsyncCollision_OldTrianglesKeepTheirMaterials) {
    constexpr uint8 Ice = 3;
    constexpr uint8 Mud = 4;
    AsyncBench async(Gated::Yes);
    MeshBench& bench = async.bench;
    REQUIRE(async.ready);
    async.SetAsync(false);
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 10.0f)));
    REQUIRE(bench.CreateQuad(1, Quad(200.0f, 10.0f)));
    const auto setSurface = [&](int32 slot, uint8 surface) noexcept {
        const AssetId asset{Guid{0x50f, static_cast<uint64>(slot) + 1}};
        SoftObjectRef<MaterialBase> material(bench.allocator);
        BodyMaterial body;
        body.surfaceType = surface;
        CHECK(material.TryAssign(asset, {}));
        CHECK(bench.Edit([&](ProceduralMeshComponent& mesh) noexcept {
            auto set = mesh.SetMaterial(slot, material);
            return set ? mesh.ApplyOverrideMaterialPhysics(slot, asset, &body) : Move(set);
        }));
    };
    setSurface(1, Ice);
    async.SetAsync(true);
    REQUIRE(bench.Edit(
        [](ProceduralMeshComponent& mesh) noexcept { return mesh.ClearAllMeshSections(); }));
    REQUIRE(async.StartCook());
    setSurface(0, Mud);

    QueryParams params = ComplexQuery();
    params.returnPhysicalMaterial = true;
    HitResult hit;
    REQUIRE(bench.Trace(50.0, Side, hit, params));
    CHECK(hit.surfaceType == Mud);
    REQUIRE(bench.Trace(250.0, Side, hit, params));
    CHECK(hit.surfaceType == Ice);
    REQUIRE(async.FinishCook());
    CHECK(!HasBody(bench));
}

// 용접된 자식을 고쳐도 끝난 작업의 형상이 루트의 body에 들어간다.
TEST(ProceduralMeshAsyncCollision_WeldedChildFollowsTheCook) {
    AsyncBench async(Gated::Yes);
    MeshBench& bench = async.bench;
    REQUIRE(async.ready);
    async.SetAsync(false);
    REQUIRE(AddBoxConvex(bench, ConvexHalf));
    REQUIRE(bench.CreateQuad(0, Quad(200.0f, 10.0f)));
    auto rootActor = bench.world->SpawnActor<Actor>();
    REQUIRE(rootActor);
    auto root = bench.world->AddComponent<BoxComponent>(rootActor.Value());
    REQUIRE(root);
    REQUIRE(bench.world->With<BoxComponent>(root.Value(), [](BoxComponent& box) noexcept {
        box.SetSimulatePhysics(true);
        box.SetEnableGravity(false);
        return Result<void>::Success();
    }));
    AttachmentRules rules;
    rules.weldSimulatedBodies = true;
    REQUIRE(bench.Edit([&](ProceduralMeshComponent& mesh) noexcept {
        return mesh.AttachTo(root.Value(), rules);
    }));
    REQUIRE(bench.Of([](ProceduralMeshComponent& mesh) noexcept { return mesh.IsWelded(); }));
    async.SetAsync(true);

    REQUIRE(bench.MoveQuad(0, Quad(200.0f, 30.0f)));
    CHECK(async.IsPending());
    CHECK(bench.HitsAt(250.0, Side, 10.0, ComplexQuery()));
    REQUIRE(async.StartCook());
    REQUIRE(async.FinishCook());
    CHECK(!async.IsPending());
    CHECK(bench.HitsAt(250.0, Side, 30.0, ComplexQuery()));
}

// 한 번에 보내는 수를 넘은 컴포넌트는 다음 갱신에 차례가 온다.
TEST(ProceduralMeshAsyncCollision_ManyComponentsTakeTurns) {
    constexpr uint32 MeshCount = 6;
    constexpr uint32 CooksAtOnce = 4;
    constexpr double Spacing = 200.0;
    AsyncBench async(Gated::Yes);
    REQUIRE(async.ready);
    ObjectHandle meshes[MeshCount];
    for (uint32 index = 0; index < MeshCount; ++index) {
        async.bench.component = async.bench.Add();
        REQUIRE(!async.bench.component.IsNull());
        async.SetAsync(true);
        REQUIRE(async.bench.CreateQuad(0, Quad(static_cast<float>(Spacing * index), 10.0f)));
        meshes[index] = async.bench.component;
    }

    REQUIRE(async.StartCook());
    CHECK(async.worker.scheduler.Stats().inFlight == CooksAtOnce);
    async.gate.Open();
    async.WaitForWorker();
    REQUIRE(async.bench.Step(1));
    async.WaitForWorker();
    REQUIRE(async.bench.Step(1));
    CHECK(async.gate.Entries() == MeshCount);
    for (uint32 index = 0; index < MeshCount; ++index) {
        async.bench.component = meshes[index];
        CHECK(!async.IsPending());
        CHECK(async.bench.HitsAt(Spacing * index + 50.0, Side, 10.0));
    }
}

TEST(ProceduralMeshAsyncCollision_BuildsAtOnceWithoutAWorker) {
    const WorldSubsystemType type = RuntimeCollisionCookSubsystem::Type();
    const auto buildsAtOnce = [](MeshBench& bench) noexcept {
        CHECK(bench.Edit([](ProceduralMeshComponent& mesh) noexcept {
            mesh.SetUseAsyncCooking(true);
            return Result<void>::Success();
        }));
        CHECK(bench.CreateQuad(0, Quad(0.0f, 10.0f)));
        return HasBody(bench) && bench.Of([](ProceduralMeshComponent& mesh) noexcept {
            return !mesh.IsCollisionPending();
        });
    };

    MeshBench noScheduler(WorldKind::Game, Span<const WorldSubsystemType>(&type, 1));
    REQUIRE(noScheduler.ready);
    CHECK(buildsAtOnce(noScheduler));

    MeshBench noSubsystem;
    REQUIRE(noSubsystem.ready);
    CHECK(buildsAtOnce(noSubsystem));

    AsyncBench editor(Gated::No, WorldKind::Editor);
    REQUIRE(editor.ready);
    CHECK(buildsAtOnce(editor.bench));
}

TEST(ProceduralMeshAsyncCollision_FailedCookKeepsThePreviousShape) {
    LogCounts logs;
    AsyncBench async;
    REQUIRE(logs.ready && async.ready);
    REQUIRE(async.bench.CreateQuad(0, Quad(0.0f, 10.0f)));
    REQUIRE(async.Cook());
    CHECK(async.bench.HitsAt(50.0, Side, 10.0));

    const uint32 before = logs.Warnings();
    async.hooks.failCook = ErrorCode::OutOfMemory;
    REQUIRE(async.bench.CreateQuad(1, Quad(200.0f, 20.0f)));
    REQUIRE(async.Cook());
    CHECK(!async.IsPending());
    CHECK(async.bench.HitsAt(50.0, Side, 10.0));
    CHECK(async.bench.Misses(250.0, Side));
    CHECK(logs.Warnings() == before + 1);

    // body의 삼각형이 지금 구간과 다르므로 위치만 바꿔도 다시 만든다. 되풀이해 알리지 않는다.
    REQUIRE(async.bench.MoveQuad(0, Quad(0.0f, 30.0f)));
    CHECK(async.IsPending());
    REQUIRE(async.Cook());
    CHECK(async.bench.HitsAt(50.0, Side, 10.0));
    CHECK(logs.Warnings() == before + 1);

    async.hooks.failCook = ErrorCode::None;
    REQUIRE(async.bench.MoveQuad(0, Quad(0.0f, 40.0f)));
    REQUIRE(async.Cook());
    CHECK(async.bench.HitsAt(50.0, Side, 40.0));
    CHECK(async.bench.HitsAt(250.0, Side, 20.0));
    CHECK(logs.Warnings() == before + 1);

    async.hooks.failCook = ErrorCode::OutOfMemory;
    REQUIRE(async.bench.CreateQuad(1, Quad(200.0f, 50.0f)));
    REQUIRE(async.Cook());
    CHECK(logs.Warnings() == before + 2);
}

TEST(ProceduralMeshAsyncCollision_FailedFirstCookHasNoCollision) {
    AsyncBench async;
    REQUIRE(async.ready);
    async.hooks.failCook = ErrorCode::OutOfMemory;
    REQUIRE(async.bench.CreateQuad(0, Quad(0.0f, 10.0f)));
    REQUIRE(async.Cook());
    CHECK(!async.IsPending());
    CHECK(!HasBody(async.bench));

    async.hooks.failCook = ErrorCode::None;
    REQUIRE(async.bench.MoveQuad(0, Quad(0.0f, 20.0f)));
    REQUIRE(async.Cook());
    CHECK(async.bench.HitsAt(50.0, Side, 20.0));
}

TEST(ProceduralMeshAsyncCollision_SubmitFailures) {
    LogCounts logs;
    AsyncBench async;
    REQUIRE(logs.ready && async.ready);
    REQUIRE(async.bench.CreateQuad(0, Quad(0.0f, 10.0f)));
    const uint32 before = logs.Warnings();
    // 스케줄러가 가득 찼으면 다음 갱신에 다시 보낸다.
    async.hooks.failSubmit = ErrorCode::CapacityExceeded;
    REQUIRE(async.bench.Step(2));
    CHECK(async.IsPending());
    CHECK(!HasBody(async.bench));
    CHECK(logs.Warnings() == before);

    // 다른 실패면 게임 스레드에서 만들고 한 번 알린다.
    async.hooks.failSubmit = ErrorCode::OutOfMemory;
    REQUIRE(async.bench.Step(1));
    CHECK(!async.IsPending());
    CHECK(async.bench.HitsAt(50.0, Side, 10.0));
    CHECK(logs.Warnings() == before + 1);
    REQUIRE(async.bench.CreateQuad(0, Quad(0.0f, 20.0f)));
    REQUIRE(async.bench.Step(1));
    CHECK(async.bench.HitsAt(50.0, Side, 20.0));
    CHECK(logs.Warnings() == before + 1);

    async.hooks.failSubmit = ErrorCode::None;
    REQUIRE(async.bench.CreateQuad(0, Quad(0.0f, 30.0f)));
    REQUIRE(async.Cook());
    CHECK(async.bench.HitsAt(50.0, Side, 30.0));
}

TEST(ProceduralMeshAsyncCollision_PausedWorldStillCooks) {
    AsyncBench async;
    REQUIRE(async.ready);
    async.bench.world->SetPaused(true);
    REQUIRE(async.bench.CreateQuad(0, Quad(0.0f, 10.0f)));
    REQUIRE(async.Cook());
    CHECK(async.bench.HitsAt(50.0, Side, 10.0));
}

// 마지막 충돌 구간을 비우면 작업이 끝난 뒤 body가 사라진다.
TEST(ProceduralMeshAsyncCollision_ClearingRemovesTheBody) {
    AsyncBench async;
    REQUIRE(async.ready);
    REQUIRE(async.bench.CreateQuad(0, Quad(0.0f, 10.0f)));
    REQUIRE(async.Cook());
    REQUIRE(async.bench.Edit(
        [](ProceduralMeshComponent& mesh) noexcept { return mesh.ClearAllMeshSections(); }));
    CHECK(HasBody(async.bench));
    REQUIRE(async.Cook());
    CHECK(!async.IsPending());
    CHECK(!HasBody(async.bench));
}

#if ROCKS_WITH_EDITOR_DATA
// 되돌리기는 바로 만들고 돌던 작업의 결과를 버린다.
TEST(ProceduralMeshAsyncCollision_UndoBuildsAtOnce) {
    AsyncBench async(Gated::Yes);
    MeshBench& bench = async.bench;
    REQUIRE(async.ready);
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 10.0f)));
    REQUIRE(async.StartCook());
    REQUIRE(async.FinishCook());
    PropertyPathBuffer path;
    auto lease = bench.types.Acquire(ObjectTypeIdOf<ProceduralMeshComponent>());
    REQUIRE(lease && ParsePropertyPath(lease.Value(), "sections", path));
    const Guid fields[] = {path.View().steps[0].fieldId};
    DetachedValue before(bench.world->Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(bench.world->Objects(), bench.world->Access(), bench.component,
                             fields[0], before));

    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 70.0f)));
    REQUIRE(async.StartCook());
    DetachedValue* const boxes[] = {&before};
    const UndoTarget targets[] = {
        {bench.component, Span<const Guid>(fields), Span<DetachedValue* const>(boxes)}};
    REQUIRE(
        ApplyUndo(bench.world->Objects(), bench.world->Access(), Span<const UndoTarget>(targets)));
    CHECK(!async.IsPending());
    REQUIRE(async.FinishCook());
    CHECK(bench.HitsAt(50.0, Side, 10.0));
}

// 도는 동안 옵션을 되돌려 끄면 기다리지 않고 바로 만든다.
TEST(ProceduralMeshAsyncCollision_UndoOfTheOptionWhileCooking) {
    AsyncBench async(Gated::Yes);
    MeshBench& bench = async.bench;
    REQUIRE(async.ready);
    async.SetAsync(false);
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 10.0f)));
    PropertyPathBuffer path;
    {
        auto lease = bench.types.Acquire(ObjectTypeIdOf<ProceduralMeshComponent>());
        REQUIRE(lease && ParsePropertyPath(lease.Value(), "useAsyncCooking", path));
    }

    const Guid fields[] = {path.View().steps[0].fieldId};
    DetachedValue before(bench.world->Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(bench.world->Objects(), bench.world->Access(), bench.component,
                             fields[0], before));
    async.SetAsync(true);
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 70.0f)) && async.StartCook());
    CHECK(bench.HitsAt(50.0, Side, 10.0));
    DetachedValue* const boxes[] = {&before};
    const UndoTarget targets[] = {
        {bench.component, Span<const Guid>(fields), Span<DetachedValue* const>(boxes)}};
    REQUIRE(
        ApplyUndo(bench.world->Objects(), bench.world->Access(), Span<const UndoTarget>(targets)));
    // World가 다음 갱신에서 편집 효과를 적용한다. 작업은 아직 멈춰 있다.
    REQUIRE(bench.Step(1));
    CHECK(!async.IsPending() && bench.HitsAt(50.0, Side, 70.0));
    REQUIRE(async.FinishCook());
    CHECK(!async.IsPending() && bench.HitsAt(50.0, Side, 70.0));
}

// 옵션을 켠 알림을 받은 코드가 구간을 되돌려도 그 편집의 충돌과 경계를 다시 만든다.
TEST(ProceduralMeshAsyncCollision_UndoInsideTheOptionNotice) {
    AsyncBench async;
    MeshBench& bench = async.bench;
    REQUIRE(async.ready);
    async.SetAsync(false);
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 10.0f)));
    PropertyPathBuffer sections;
    PropertyPathBuffer option;
    auto lease = bench.types.Acquire(ObjectTypeIdOf<ProceduralMeshComponent>());
    REQUIRE(lease && ParsePropertyPath(lease.Value(), "sections", sections));
    REQUIRE(ParsePropertyPath(lease.Value(), "useAsyncCooking", option));
    const Guid fields[] = {sections.View().steps[0].fieldId};
    DetachedValue before(bench.world->Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(bench.world->Objects(), bench.world->Access(), bench.component,
                             fields[0], before));
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 70.0f)));

    bool undone = false;
    auto subscribed = bench.world->Objects().TrySubscribe(
        bench.world->Access(), bench.component, NotifyTarget{option.View().steps[0].fieldId},
        FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept {
            DetachedValue* const boxes[] = {&before};
            const UndoTarget targets[] = {
                {bench.component, Span<const Guid>(fields), Span<DetachedValue* const>(boxes)}};
            undone = ApplyUndo(bench.world->Objects(), bench.world->Access(),
                               Span<const UndoTarget>(targets))
                         .IsOk();
        }));
    REQUIRE(subscribed);
    async.SetAsync(true);
    CHECK(undone);
    REQUIRE(bench.world->Objects().Unsubscribe(bench.world->Access(), subscribed.Value()));
    REQUIRE(bench.Step(1));
    CHECK(bench.HitsAt(50.0, Side, 10.0));
}
#endif

} // namespace procedural_mesh_async_collision_tests_file

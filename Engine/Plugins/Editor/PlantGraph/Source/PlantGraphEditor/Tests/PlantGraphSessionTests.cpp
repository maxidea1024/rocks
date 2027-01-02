// 편집기의 계산을 맡는 세션의 시험이다(Docs/Design/Foliage 21.12절).
#include "../../PlantGraphTools/Tests/PlantNodeTestSupport.h"

#include <PlantGraph/Nodes/PlantGrowerNodeSettings.generated.h>
#include <PlantGraphEditor/Private/Session/PlantGraphSession.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>

namespace rocks::test::plant_graph_session_file {

namespace {

using namespace rocks::plant;
using namespace plant_graph_tools;
using Change = PlantGraphSession::Change;

// 문서 하나를 보는 세션이다. 닫은 문은 계산을 시작하기 전에 세운다.
struct SessionBench {
    explicit SessionBench(bool starts = true) noexcept : document(env), session(env.allocator) {
        grower = document.Add("Plant.Grower");
        SetCycles(2);
        shown = grower;
        if (starts) {
            Start();
        }
    }

    ~SessionBench() noexcept {
        gate.Signal();
        session.Stop();
    }

    void Start() noexcept {
        REQUIRE(env.isReady && document.isReady);
        REQUIRE(session.Start(
            PlantGraphSession::MakePlan::CreateLambda(
                [this](PlantGraphPlan& plan, Array<PlantGraphProblem>& problems) noexcept {
                    ++planCount;
                    return shown == Guid{}
                               ? Result<void>::Success()
                               : plan.Build(env.nodes, env.objects, env.objects.OwnerAccess(),
                                            document.document, Span<const Guid>(&shown, 1),
                                            problems, &meshes);
                }),
            PlantComputeLane::BeforeRun::CreateLambda([this](uint64) noexcept {
                CHECK(reached.Release());
                CHECK(gate.Wait() == platform::WaitResult::Signaled);
            })));
    }

    void SetCycles(int32 cycles) noexcept {
        SetPlantSettings<PlantGrowerNodeSettings>(document, grower,
                                                  [&](PlantGrowerNodeSettings& settings) noexcept {
                                                      settings.grower.growthCycles = cycles;
                                                  });
    }

    // 계산이 시작할 때까지 기다린다.
    void WaitForRun() noexcept {
        REQUIRE(reached.Wait(60000) == platform::WaitResult::Signaled);
    }

    // 계산이 끝나 상태가 정해질 때까지 프레임을 돌린다. 보이는 결과가 바뀐 수를 돌려준다.
    uint32 Settle() noexcept {
        uint32 changes = 0;
        for (uint32 frame = 0; frame < 60000 && session.NeedsUpdate(); ++frame) {
            changes += session.Update() ? 1 : 0;
            if (session.NeedsUpdate()) {
                platform::SleepFor(1);
            }
        }

        CHECK(!session.NeedsUpdate());
        return changes;
    }

    usize ShownPoints() const noexcept {
        return session.Shown() != nullptr ? session.Shown()->draft.counts.points : 0;
    }

    PlantToolsEnv env;
    SquareMeshes meshes;
    PlantTestDocument document;
    Guid grower;
    Guid shown;
    uint32 planCount = 0;
    platform::ManualResetEvent gate{true};
    platform::Semaphore reached{0, 1000};
    PlantGraphSession session;
};

} // namespace

TEST(PlantGraphSession_ComputesOnceForManyChanges) {
    SessionBench bench;
    CHECK(bench.session.State() == PlantSessionState::Empty && bench.session.NeedsUpdate());
    bench.session.Invalidate(Change::Settled);
    bench.session.Invalidate(Change::Dragging);
    CHECK(!bench.session.Update());
    CHECK(bench.session.State() == PlantSessionState::Computing);
    CHECK(bench.Settle() == 1);
    CHECK(bench.session.State() == PlantSessionState::Current && bench.planCount == 1);
    REQUIRE(bench.session.Shown() != nullptr);
    CHECK(bench.session.Shown()->computedSteps == 1 && bench.ShownPoints() > 2);
    CHECK(!bench.session.Shown()->draft.trunks.IsEmpty());

    // 결과를 바꾸지 않는 변경은 계산하지 않는다.
    (void)bench.document.Add("Plant.Grower");
    const PlantComputeOutcome* const before = bench.session.Shown();
    bench.session.Invalidate(Change::Settled);
    CHECK(bench.Settle() == 0 && bench.planCount == 2);
    CHECK(bench.session.Shown() == before);
    CHECK(bench.session.State() == PlantSessionState::Current);
}

TEST(PlantGraphSession_FinishesWhileDraggingAndThenTakesTheNewest) {
    SessionBench bench(false);
    bench.gate.Reset();
    bench.Start();
    (void)bench.session.Update();
    bench.WaitForRun();
    // 끄는 값이 여러 번 바뀐다.
    for (int32 cycles = 3; cycles < 6; ++cycles) {
        bench.SetCycles(cycles);
        bench.session.Invalidate(Change::Dragging);
        CHECK(!bench.session.Update());
    }

    CHECK(bench.planCount == 1);
    bench.gate.Signal();
    // 첫 값의 결과와 마지막 값의 결과가 보인다.
    CHECK(bench.Settle() == 2);
    CHECK(bench.planCount == 2);
    const usize points = bench.ShownPoints();

    bench.SetCycles(2);
    bench.session.Invalidate(Change::Settled);
    CHECK(bench.Settle() == 1);
    CHECK(bench.ShownPoints() < points);
    // 기억한 결과를 썼다.
    CHECK(bench.session.Shown()->computedSteps == 0);
}

TEST(PlantGraphSession_CancelsWhenAChangeIsSettled) {
    SessionBench bench(false);
    bench.gate.Reset();
    bench.Start();
    (void)bench.session.Update();
    bench.WaitForRun();
    bench.SetCycles(4);
    bench.session.Invalidate(Change::Settled);
    CHECK(!bench.session.Update() && bench.planCount == 2);
    bench.gate.Signal();
    // 첫 계산은 보이지 않는다.
    CHECK(bench.Settle() == 1);
    CHECK(bench.session.State() == PlantSessionState::Current);
    CHECK(bench.session.Shown()->computedSteps == 1);
}

TEST(PlantGraphSession_StaysStoppedUntilTheNextChange) {
    SessionBench bench;
    CHECK(bench.Settle() == 1);
    const PlantComputeOutcome* const before = bench.session.Shown();
    bench.WaitForRun();
    // 도는 것이 없으면 멈출 것도 없다.
    bench.session.Interrupt();
    CHECK(bench.session.State() == PlantSessionState::Current);

    bench.gate.Reset();
    bench.SetCycles(5);
    bench.session.Invalidate(Change::Settled);
    (void)bench.session.Update();
    bench.WaitForRun();
    bench.session.Interrupt();
    CHECK(bench.session.State() == PlantSessionState::Stopped && !bench.session.NeedsUpdate());
    bench.gate.Signal();
    CHECK(!bench.session.Update() && bench.session.Shown() == before);
    bench.session.Invalidate(Change::Settled);
    CHECK(bench.Settle() == 1);
    CHECK(bench.session.State() == PlantSessionState::Current);
}

TEST(PlantGraphSession_KeepsTheLastResultWhenItFails) {
    SessionBench bench;
    CHECK(bench.Settle() == 1);
    const PlantComputeOutcome* const before = bench.session.Shown();
    // 잇지 않은 Mesh Builder다.
    bench.shown = bench.document.Add("Plant.MeshBuilder");
    bench.session.Invalidate(Change::Settled);
    CHECK(bench.Settle() == 0);
    CHECK(bench.session.State() == PlantSessionState::Failed && bench.session.Shown() == before);
    REQUIRE(bench.session.Problems().Size() == 1);
    CHECK(bench.session.Problems()[0].kind == PlantGraphProblemKind::MissingInput);
    CHECK(bench.session.Problems()[0].node == bench.shown);

    // 고치면 같은 결과도 다시 보인다.
    bench.shown = bench.grower;
    bench.session.Invalidate(Change::Settled);
    CHECK(bench.Settle() == 1);
    CHECK(bench.session.State() == PlantSessionState::Current);
    CHECK(bench.session.Problems().IsEmpty());

    bench.shown = Guid{};
    bench.session.Invalidate(Change::Settled);
    CHECK(bench.Settle() == 0);
    CHECK(bench.session.State() == PlantSessionState::Empty && bench.session.Shown() == nullptr);
}

TEST(PlantGraphSession_RegeneratesFromTheStart) {
    SessionBench bench;
    CHECK(bench.Settle() == 1);
    bench.session.Regenerate();
    CHECK(bench.Settle() == 1);
    CHECK(bench.session.Shown()->computedSteps == 1);
}

// 내보내기는 도는 계산을 마친 뒤, 기다리는 계산보다 먼저 스레드를 빌리고 기억한 결과를 쓴다.
TEST(PlantGraphSession_LendsItsThreadAndResults) {
    SessionBench bench(false);
    CHECK(
        bench.session.Lend(PlantComputeLane::Task::CreateLambda([](PlantGraphRunner&) noexcept {}))
            .Error() == ErrorCode::NotReady);
    bench.gate.Reset();
    bench.Start();
    (void)bench.session.Update();
    bench.WaitForRun();
    PlantGraphPlan plan(bench.env.allocator);
    Array<PlantGraphProblem> problems(bench.env.allocator);
    REQUIRE(plan.Build(bench.env.nodes, bench.env.objects, bench.env.objects.OwnerAccess(),
                       bench.document.document, Span<const Guid>(&bench.shown, 1), problems,
                       &bench.meshes));
    PlantGraphRunner::Output output(bench.env.allocator);
    bool isDone = false;
    REQUIRE(bench.session.Lend(
        PlantComputeLane::Task::CreateLambda([&](PlantGraphRunner& runner) noexcept {
            isDone = static_cast<bool>(runner.Run(plan, {}, output));
        })));
    CHECK(bench.session.IsLent());
    CHECK(
        bench.session.Lend(PlantComputeLane::Task::CreateLambda([](PlantGraphRunner&) noexcept {}))
            .Error() == ErrorCode::Busy);
    bench.gate.Signal();
    for (uint32 wait = 0; wait < 60000 && bench.session.IsLent(); ++wait) {
        platform::SleepFor(1);
    }

    REQUIRE(!bench.session.IsLent());
    CHECK(isDone && output.computedSteps == 0);
    CHECK(bench.Settle() == 1);
}

TEST(PlantGraphSession_StopsWhileItComputes) {
    SessionBench bench(false);
    bench.gate.Reset();
    bench.Start();
    (void)bench.session.Update();
    bench.WaitForRun();
    bench.SetCycles(3);
    bench.session.Invalidate(Change::Settled);
    (void)bench.session.Update();
    bench.gate.Signal();
    bench.session.Stop();
    CHECK(!bench.session.NeedsUpdate() && !bench.session.Update());
    CHECK(bench.session.Shown() == nullptr);
    bench.session.Stop();
}

} // namespace rocks::test::plant_graph_session_file

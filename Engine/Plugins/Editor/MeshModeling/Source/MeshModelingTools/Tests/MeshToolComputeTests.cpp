#include <Core/Function.h>
#include <Core/Memory/SystemAllocator.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMesh/MeshPrimitives.h>
#include <MeshModelingTools/MeshToolCompute.h>
#include <MeshOperations/MeshOperationStop.h>
#include <Platform/Sync.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 도구의 백그라운드 계산 시험이다(Docs/Design/MeshModeling 2.7절). 순서는 잠들기 없이 gate로
// 정한다.
namespace mesh_tool_compute_tests_file {

using namespace rocks;
using namespace rocks::editor;
using PollResult = MeshToolCompute::PollResult;

namespace {

// 계산 하나를 멈춰 두는 문이다.
struct Gate {
    platform::ManualResetEvent entered;
    platform::ManualResetEvent open;
    bool sawStop = false;
};

// 정점 0을 x로 옮긴다. gate가 있으면 들어왔다고 알리고 열릴 때까지 기다린다.
class MoveOperation final : public MeshOperation {
public:
    MoveOperation(double x, Gate* gate, ErrorCode error) noexcept
        : x_(x), gate_(gate), error_(error) {
    }

    Result<void> Run(DynamicMesh& mesh, const MeshOperationStop& stop) noexcept override {
        if (gate_ != nullptr) {
            gate_->entered.Signal();
            (void)gate_->open.Wait();
            gate_->sawStop = stop.IsRequested();
        }

        if (error_ != ErrorCode::None) {
            return Result<void>::Failure(error_);
        }

        return mesh.SetPosition(0, {x_, 0.0, 0.0}) == MeshEditStatus::Ok
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

private:
    double x_;
    Gate* gate_;
    ErrorCode error_;
};

struct Fixture {
    bool Start() noexcept {
        return BuildCubeMesh(input, 10.0) && scheduler.Start({.workerCount = 1});
    }

    Result<void> Run(double x, Gate* gate = nullptr, ErrorCode error = ErrorCode::None) noexcept {
        auto made = UniquePtr<MoveOperation>::TryMake(allocator, x, gate, error);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        UniquePtr<MeshOperation> operation = Move(made.Value());
        return compute.Start(scheduler, Move(operation), input);
    }

    // 도는 계산이 끝날 때까지 기다린 뒤 받는다. worker가 하나라 뒤에 넣은 빈 작업이 끝나면 앞의
    // 것도 끝났다.
    PollResult WaitAndPoll() noexcept {
        auto body = Function<void(WorkerTaskContext&)>::TryCreate(
            allocator, [](WorkerTaskContext&) noexcept {});
        if (body) {
            auto marker = scheduler.Submit(Move(body.Value()));
            if (marker) {
                (void)marker.Value().Wait();
            }
        }

        return compute.Poll(result);
    }

    SystemAllocator allocator;
    WorkerScheduler scheduler{allocator};
    DynamicMesh input{allocator};
    DynamicMesh result{allocator};
    MeshToolCompute compute{allocator};
};

TEST(MeshToolCompute_GivesTheResultOnce) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const double before = fixture.input.Position(0).x;
    CHECK(!fixture.compute.IsRunning());
    CHECK(fixture.compute.Poll(fixture.result) == PollResult::None);

    REQUIRE(fixture.Run(77.0));
    CHECK(fixture.compute.IsRunning());
    REQUIRE(fixture.WaitAndPoll() == PollResult::Ready);
    CHECK(fixture.result.Position(0).x == 77.0);
    CHECK(fixture.input.Position(0).x == before);
    CHECK(!fixture.compute.IsRunning());
    CHECK(fixture.compute.Poll(fixture.result) == PollResult::None);
}

TEST(MeshToolCompute_RestartDropsTheOldResult) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    Gate gate;
    REQUIRE(fixture.Run(1.0, &gate));
    REQUIRE(gate.entered.Wait() == platform::WaitResult::Signaled);

    // 첫 계산이 도는 동안 다시 시작한다. 기다리지 않는다.
    REQUIRE(fixture.Run(2.0));
    CHECK(fixture.compute.Poll(fixture.result) == PollResult::None);
    gate.open.Signal();
    REQUIRE(fixture.WaitAndPoll() == PollResult::Ready);
    CHECK(gate.sawStop);
    CHECK(fixture.result.Position(0).x == 2.0);
    CHECK(fixture.compute.Poll(fixture.result) == PollResult::None);
}

TEST(MeshToolCompute_CancelGivesNoResult) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    Gate gate;
    REQUIRE(fixture.Run(1.0, &gate));
    REQUIRE(gate.entered.Wait() == platform::WaitResult::Signaled);
    fixture.compute.Cancel();
    CHECK(!fixture.compute.IsRunning());
    gate.open.Signal();
    CHECK(fixture.WaitAndPoll() == PollResult::None);
    CHECK(gate.sawStop);
}

TEST(MeshToolCompute_ReportsTheError) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.Run(1.0, nullptr, ErrorCode::CapacityExceeded));
    REQUIRE(fixture.WaitAndPoll() == PollResult::Failed);
    CHECK(fixture.compute.LastError() == ErrorCode::CapacityExceeded);
    CHECK(!fixture.compute.IsRunning());

    // 실패한 뒤에도 다시 돈다.
    REQUIRE(fixture.Run(3.0));
    REQUIRE(fixture.WaitAndPoll() == PollResult::Ready);
    CHECK(fixture.result.Position(0).x == 3.0);
}

TEST(MeshToolCompute_RefusesWhatItCannotRun) {
    Fixture fixture;
    REQUIRE(BuildCubeMesh(fixture.input, 10.0));
    auto empty =
        fixture.compute.Start(fixture.scheduler, UniquePtr<MeshOperation>{}, fixture.input);
    REQUIRE(!empty);
    CHECK(empty.Error() == ErrorCode::InvalidArgument);

    // 시작하지 않은 scheduler다.
    CHECK(!fixture.Run(1.0));
    CHECK(!fixture.compute.IsRunning());
}

} // namespace

} // namespace mesh_tool_compute_tests_file

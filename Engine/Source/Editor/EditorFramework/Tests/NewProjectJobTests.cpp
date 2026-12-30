#include "../../EditorBackend/Tests/FakeProjectBuildProcess.h"
#include "../Private/Projects/NewProjectJob.h"

#include <Base/InitializerList.h>

#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/Path.h>
#include <TestSupport/Test.h>

// 새 프로젝트 만들기 시험이다(Docs/Design/RocksStrata 43.4.3절 6 STD390): 명령의 차례와 인자,
// 실패한 단계, 취소, 도는 채로 부수기, 시작하지 못한 도구, 출력 상한.
namespace new_project_job_tests_file {

using namespace rocks;
using namespace rocks::editor;
using project_build_test::FakeBuildProcess;

namespace {

// 프로젝트 파일을 만드는 단계는 Windows에만 있다.
constexpr bool HasFilesStep = ROCKS_PLATFORM_WINDOWS;
constexpr usize StepCount = HasFilesStep ? 3 : 2;

StringView Location() noexcept {
    return Path::HostStyle() == PathStyle::Windows ? "C:/Games" : "/games";
}

NewProjectJobRequest Request() noexcept {
    return {.tool = "Sdk/Tool",
            .sdkRoot = "Sdk",
            .templateDirectory = "Sdk/Templates/Game/Foundation",
            .name = "Harbor",
            .location = Location(),
            .configuration = "Development"};
}

bool HasArgument(const FakeBuildProcess& process, StringView text) noexcept {
    for (usize index = 0; index < process.argumentCount; ++index) {
        if (process.argumentViews[index] == text) {
            return true;
        }
    }

    return false;
}

// 만들기 도구와 알림 횟수를 묶는다. 작업은 커서 힙에 둔다.
struct Bench {
    Bench() noexcept {
        process.resetOnStart = true;
        auto made = UniquePtr<NewProjectJob>::TryMake(allocator, allocator, process);
        CHECK(made);
        if (made) {
            job = Move(made.Value());
            usize* const count = &created;
            job->SetOnCreated(
                Delegate<void(StringView)>::CreateLambda([count](StringView path) noexcept {
                    CHECK(path.EndsWith("/Harbor/Harbor.rocksproject"));
                    ++*count;
                }));
        }
    }

    // 만들기 도구가 성공으로 끝난다. 프로젝트 파일 단계도 넘기고 빌드에 선다.
    void FinishCreating() noexcept {
        process.Exit(0);
        job->Tick();
        if (HasFilesStep) {
            CHECK(job->State() == NewProjectJobState::GeneratingFiles);
            process.Exit(0);
            job->Tick();
        }
    }

    SystemAllocator allocator;
    FakeBuildProcess process;
    usize created = 0;
    UniquePtr<NewProjectJob> job;
};

} // namespace

TEST(NewProjectJob_CreatesThenBuildsTheEditorTarget) {
    Bench bench;
    REQUIRE(bench.job);
    NewProjectJob& job = *bench.job;
    CHECK(job.State() == NewProjectJobState::Idle);
    REQUIRE(job.Start(Request()));
    CHECK(job.State() == NewProjectJobState::Creating);
    CHECK(job.Start(Request()).Error() == ErrorCode::Busy);
    CHECK(bench.process.Tool() == "Sdk/Tool");
    CHECK(HasArgument(bench.process, "new-project"));
    CHECK(HasArgument(bench.process, "Sdk/Templates/Game/Foundation"));
    CHECK(HasArgument(bench.process, "Harbor"));
    CHECK(HasArgument(bench.process, Location()));
    bench.process.Push("Created the project\n");
    job.Tick();
    CHECK(job.LastLine() == "Created the project");
    CHECK(bench.created == 0);

    bench.process.Exit(0);
    job.Tick();
    CHECK(bench.created == 1);
    CHECK(job.IsCreated());
    if (HasFilesStep) {
        CHECK(job.State() == NewProjectJobState::GeneratingFiles);
        CHECK(job.IsRunning());
        CHECK(HasArgument(bench.process, "projectfiles"));
        CHECK(bench.process.argumentViews[4].EndsWith("/Harbor"));
        bench.process.Exit(0);
        job.Tick();
    }

    CHECK(job.State() == NewProjectJobState::Building);
    CHECK(bench.process.starts == StepCount);
    CHECK(HasArgument(bench.process, "game"));
    CHECK(HasArgument(bench.process, "HarborEditor"));
    CHECK(HasArgument(bench.process, "Development"));

    bench.process.Exit(0);
    job.Tick();
    CHECK(job.State() == NewProjectJobState::Succeeded);
    CHECK(!job.IsRunning());
    CHECK(bench.created == 1);
}

TEST(NewProjectJob_ReportsTheFailedStep) {
    Bench bench;
    REQUIRE(bench.job);
    NewProjectJob& job = *bench.job;
    // 만들기가 실패하면 프로젝트가 없고 빌드하지 않는다.
    REQUIRE(job.Start(Request()));
    bench.process.Push("ROCKS-BUILD: the destination is not empty\n");
    bench.process.Exit(1);
    job.Tick();
    CHECK(job.State() == NewProjectJobState::Failed);
    CHECK(!job.FailureText().IsEmpty());
    CHECK(job.Output() == "ROCKS-BUILD: the destination is not empty\n");
    CHECK(!job.IsCreated());
    CHECK(bench.created == 0);
    CHECK(bench.process.starts == 1);

    // 다시 시작하면 앞 출력을 버린다. 빌드가 실패해도 프로젝트는 남는다.
    REQUIRE(job.Start(Request()));
    CHECK(job.Output().IsEmpty());
    CHECK(job.FailureText().IsEmpty());
    bench.FinishCreating();
    bench.process.Push("error C2065\n");
    bench.process.Exit(1);
    job.Tick();
    CHECK(job.State() == NewProjectJobState::Failed);
    CHECK(job.IsCreated());
    CHECK(bench.created == 1);
    CHECK(job.LastLine() == "error C2065");
    CHECK(bench.process.starts == 1 + StepCount);

    // 프로젝트 파일을 만들지 못해도 프로젝트는 남고, 빌드하지 않는다.
    if (HasFilesStep) {
        REQUIRE(job.Start(Request()));
        bench.process.Exit(0);
        job.Tick();
        bench.process.Push("error: no compiler\n");
        bench.process.Exit(1);
        job.Tick();
        CHECK(job.State() == NewProjectJobState::Failed);
        CHECK(job.IsCreated());
        CHECK(!job.FailureText().IsEmpty());
        CHECK(job.LastLine() == "error: no compiler");
        CHECK(bench.process.starts == 1 + StepCount + 2);
    }
}

TEST(NewProjectJob_CancelsAnyStep) {
    Bench bench;
    REQUIRE(bench.job);
    NewProjectJob& job = *bench.job;
    job.Cancel();
    CHECK(bench.process.stopRequests == 0);
    REQUIRE(job.Start(Request()));
    job.Cancel();
    job.Cancel();
    CHECK(bench.process.stopRequests == 1);
    CHECK(job.IsCancelRequested());
    CHECK(job.IsRunning());
    bench.process.Exit(project_build_test::StopExitCode);
    job.Tick();
    CHECK(job.State() == NewProjectJobState::Cancelled);
    CHECK(bench.created == 0);

    // 취소보다 빨리 끝난 만들기는 프로젝트를 남기고 빌드하지 않는다.
    REQUIRE(job.Start(Request()));
    job.Cancel();
    bench.process.Exit(0);
    job.Tick();
    CHECK(job.State() == NewProjectJobState::Cancelled);
    CHECK(bench.created == 1);
    CHECK(bench.process.starts == 2);

    // 프로젝트 파일을 만들다가 취소한다.
    if (HasFilesStep) {
        for (const uint32 code : {project_build_test::StopExitCode, uint32{0}}) {
            REQUIRE(job.Start(Request()));
            bench.process.Exit(0);
            job.Tick();
            REQUIRE(job.State() == NewProjectJobState::GeneratingFiles);
            const usize starts = bench.process.starts;
            job.Cancel();
            bench.process.Exit(code);
            job.Tick();
            CHECK(job.State() == NewProjectJobState::Cancelled);
            CHECK(job.IsCreated());
            CHECK(bench.process.starts == starts);
        }
    }

    // 빌드를 취소한다.
    REQUIRE(job.Start(Request()));
    bench.FinishCreating();
    REQUIRE(job.State() == NewProjectJobState::Building);
    const usize made = bench.created;
    job.Cancel();
    bench.process.Exit(project_build_test::StopExitCode);
    job.Tick();
    CHECK(job.State() == NewProjectJobState::Cancelled);
    CHECK(job.IsCreated());
    CHECK(bench.created == made);

    // 빌드가 취소를 보기 전에 끝나도 취소다. 창을 그만두라고 한 뒤에 프로젝트로 바꾸지 않는다.
    REQUIRE(job.Start(Request()));
    bench.FinishCreating();
    job.Cancel();
    bench.process.Exit(0);
    job.Tick();
    CHECK(job.State() == NewProjectJobState::Cancelled);
}

TEST(NewProjectJob_DestroyingWaitsForTheTool) {
    // 곧 멈추는 도구다. 만들기를 마치지 못했으므로 알리지 않는다.
    Bench stopped;
    REQUIRE(stopped.job);
    REQUIRE(stopped.job->Start(Request()));
    stopped.process.exitAfterWaits = 2;
    stopped.job.Reset();
    CHECK(stopped.process.stopRequests == 1);
    CHECK(stopped.process.waits == 2);
    CHECK(stopped.created == 0);

    // 취소를 보기 전에 다 만든 프로젝트는 알린다.
    Bench finished;
    REQUIRE(finished.job);
    REQUIRE(finished.job->Start(Request()));
    finished.process.Exit(0);
    finished.job.Reset();
    CHECK(finished.created == 1);

    // 멈추지 않는 도구는 정한 시간만 기다린다.
    Bench stuck;
    REQUIRE(stuck.job);
    REQUIRE(stuck.job->Start(Request()));
    stuck.job.Reset();
    CHECK(stuck.process.waitedMilliseconds == NewProjectJob::ShutdownWaitMilliseconds);
    CHECK(stuck.created == 0);
}

TEST(NewProjectJob_ReportsAToolThatDoesNotStart) {
    Bench bench;
    REQUIRE(bench.job);
    NewProjectJob& job = *bench.job;
    NewProjectJobRequest missing = Request();
    missing.location = {};
    CHECK(job.Start(missing).Error() == ErrorCode::InvalidArgument);
    CHECK(job.State() == NewProjectJobState::Idle);
    bench.process.startStatus = {.code = platform::FileCode::NotFound, .nativeError = 2};
    CHECK(!job.Start(Request()));
    CHECK(job.State() == NewProjectJobState::Failed);
    CHECK(!job.FailureText().IsEmpty());
    // 틀린 다음 시작에 앞의 까닭이 남지 않는다.
    CHECK(job.Start(missing).Error() == ErrorCode::InvalidArgument);
    CHECK(job.State() == NewProjectJobState::Idle);
    CHECK(job.FailureText().IsEmpty());
}

TEST(NewProjectJob_KeepsTheEndOfALongOutput) {
    Bench bench;
    REQUIRE(bench.job);
    NewProjectJob& job = *bench.job;
    constexpr StringView Line = "0123456789012345678901234567890123456789012345678901234567890\n";
    REQUIRE(job.Start(Request()));
    // 상한의 두 배를 넘긴다. 가짜 도구의 칸을 다시 쓰며 넣는다.
    const usize lines = NewProjectJob::MaxOutputBytes * 2 / Line.ByteCount();
    for (usize index = 0; index < lines; ++index) {
        bench.process.ResetRun();
        bench.process.Push(Line);
        job.Tick();
    }

    bench.process.ResetRun();
    bench.process.Push("last\n");
    job.Tick();
    CHECK(job.Output().ByteCount() <= NewProjectJob::MaxOutputBytes);
    CHECK(job.Output().ByteCount() > NewProjectJob::MaxOutputBytes / 2);
    // 줄 처음에서 시작한다.
    CHECK(job.Output().StartsWith(Line));
    CHECK(job.LastLine() == "last");
    bench.process.Exit(1);
    job.Tick();
}

} // namespace new_project_job_tests_file

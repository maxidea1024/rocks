#include "NetJobWorkers.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <NetBase/NetJobRunner.h>
#include <NetBase/NetMemory.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/FloatingPointEnvironment.h>
#include <Platform/Process.h>
#include <Platform/Thread.h>
#include <Task/TaskLane.h>
#include <TestSupport/HostFailure.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/ProcessProbe.h>
#include <TestSupport/Test.h>
#include <string.h>

namespace rocks::test {

bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;

} // namespace rocks::test

namespace rocks::net::test {
namespace net_job_runner_tests_file {
namespace {

constexpr usize MostJobs = 100;

// 0은 번호 순, 1은 섞은 순서, 2는 다른 스레드, 3은 worker가 없는 Parallel이다.
constexpr uint32 OrderedModes = 4;

void SetMode(NetJobRunner& runner, uint32 mode) noexcept {
    if (mode == 0) {
        runner.SetSerial();
    } else if (mode == 1) {
        runner.SetShuffled(5, 4);
    } else if (mode == 2) {
        runner.SetElsewhere();
    } else {
        runner.SetParallel();
    }
}

struct Recorded {
    uint32 calls[MostJobs] = {};
    usize order[MostJobs] = {};
    usize count = 0;
    uint32 largestWorker = 0;
    bool isWrapped = true;
};

Recorded Record(NetJobRunner& runner, usize count) noexcept {
    Recorded recorded;
    const Allocator* expected = &NetAllocator();
    runner.Run(count, [&](usize index, uint32 worker) noexcept {
        NetJobRunner::RequireWorker(worker, "the body was given another number");
        ++recorded.calls[index];
        recorded.order[recorded.count++] = index;
        recorded.largestWorker = worker > recorded.largestWorker ? worker : recorded.largestWorker;
        recorded.isWrapped = recorded.isWrapped && NetJobRunner::IsInJob() &&
                             CurrentTaskLane() == TaskLane::Worker && &NetAllocator() == expected;
    });
    return recorded;
}

constexpr char ClaimProbe[] = "net-job-claim";
constexpr int ScenarioArgument = 3;

// 한 Run의 본문 둘이 같은 것을 쓴다.
int RunClaimProbe(int argc, const char* const* argv) noexcept {
    rocks::test::PrepareFatalTestProcess();
    if (argc <= ScenarioArgument) {
        return 0;
    }

    NetJobRunner runner;
    if (strcmp(argv[ScenarioArgument], "shuffled") == 0) {
        runner.SetShuffled(1, 4);
    }

    NetJobClaim claim;
    runner.Run(2, [&](usize, uint32) noexcept { claim.Take("two jobs wrote the claimed thing"); });
    return 0;
}

const bool ClaimProbeRegistered = rocks::test::RegisterProcessProbe(ClaimProbe, &RunClaimProbe);

void CheckClaimIsFatal(const char* scenario) {
    if (!rocks::test::ProcessSpawnExpected()) {
        return;
    }

    REQUIRE(ClaimProbeRegistered);
    char executable[4096];
    usize executableBytes = 0;
    REQUIRE(platform::GetExecutablePath(executable, sizeof(executable), executableBytes));
    constexpr char ProbeSwitch[] = "--process-probe";
    const platform::ProcessArgument arguments[] = {{ProbeSwitch, sizeof(ProbeSwitch) - 1},
                                                   {ClaimProbe, sizeof(ClaimProbe) - 1},
                                                   {scenario, strlen(scenario)}};
    platform::ProcessStartInfo info;
    info.executable = executable;
    info.executableBytes = executableBytes;
    info.arguments = arguments;
    info.argumentCount = sizeof(arguments) / sizeof(arguments[0]);
    info.output = platform::ProcessStreamMode::Null;
    info.error = platform::ProcessStreamMode::Pipe;
    char error[4096] = {};
    platform::ProcessRunOptions options;
    options.error = error;
    options.errorCapacity = sizeof(error) - 1;
    const platform::ProcessRunResult run = platform::RunProcess(info, options);
    REQUIRE((run.status && !run.timedOut));
    CHECK((run.exit.kind != platform::ProcessExitKind::Exited || run.exit.code != 0));
    CHECK(strstr(error, "two jobs wrote the claimed thing") != nullptr);
}

} // namespace

TEST(NetJobRunner_EveryModeRunsEachJobOnce) {
    SystemAllocator system;
    ::rocks::test::NFailAllocator replaced(system);
    const ScopedNetAllocatorOverride scope(replaced);
    for (uint32 mode = 0; mode < OrderedModes; ++mode) {
        NetJobRunner runner;
        SetMode(runner, mode);
        for (usize count = 0; count <= MostJobs; ++count) {
            const Recorded recorded = Record(runner, count);
            CHECK((recorded.count == count && recorded.isWrapped));
            CHECK(recorded.largestWorker < runner.WorkerCount());
            CHECK(runner.LastTimes().workers == (count != 0 ? 1 : 0));
            // 혼자 돌면 일한 시간이 곧 지난 시간이다.
            CHECK(runner.LastTimes().elapsedNs == runner.LastTimes().workNs);
            for (usize index = 0; index < count; ++index) {
                CHECK(recorded.calls[index] == 1);
                CHECK((mode == 1 || recorded.order[index] == index));
            }
        }

        CHECK((!NetJobRunner::IsInJob() && CurrentTaskLane() == TaskLane::None));
        CHECK(replaced.Attempts() == 0);
    }
}

TEST(NetJobRunner_ShufflingChangesTheOrderButRepeats) {
    NetJobRunner first;
    NetJobRunner second;
    first.SetShuffled(9, 8);
    second.SetShuffled(9, 8);
    bool isReversed = false; // 앞뒤로 붙은 둘이 거꾸로 도는 때가 있다
    bool changes = false;
    usize previous[MostJobs] = {};
    for (uint32 round = 0; round < 20; ++round) {
        const Recorded left = Record(first, MostJobs);
        const Recorded right = Record(second, MostJobs);
        usize place[MostJobs] = {};
        for (usize at = 0; at < MostJobs; ++at) {
            CHECK(left.order[at] == right.order[at]);
            place[left.order[at]] = at;
            changes = changes || (round != 0 && previous[at] != left.order[at]);
            previous[at] = left.order[at];
        }

        isReversed = isReversed || place[1] < place[0];
        CHECK(left.largestWorker != 0);
    }

    CHECK((isReversed && changes));
}

// worker가 몇이든 모든 번호가 한 번씩 돌고, 같은 worker 번호로 둘이 함께 돌지 않는다. 본문의 문맥은
// 어느 스레드에서나 같고, 실행기는 할당하지 않는다.
TEST(NetJobRunner_ParallelKeepsEveryPromiseOfTheOtherModes) {
    constexpr usize Jobs = 2'000;
    SystemAllocator system;
    ::rocks::test::NFailAllocator replaced(system);
    const ScopedNetAllocatorOverride scope(replaced);
    for (uint32 count : {1u, 4u, 8u, 64u}) {
        NetJobWorkers workers(count);
        NetJobRunner runner;
        runner.SetWorkers(&workers.scheduler);
        const uint32 most = count < 64 ? count + 1 : 64; // 부른 스레드도 함께 돈다
        CHECK(runner.WorkerCount() == most);
        for (uint32 round = 0; round < 50; ++round) {
            uint32 calls[Jobs] = {};
            uint32 inside[NetJobRunner::MaxWorkers] = {};
            uint32 wrong = 0;
            const usize jobs = round % 2 == 0 ? Jobs : round;
            runner.Run(jobs, [&](usize index, uint32 worker) noexcept {
                NetJobRunner::RequireWorker(worker, "the body was given another number");
                const bool isAlone = platform::AtomicFetchAdd(&inside[worker], 1u) == 0;
                const bool isRight = isAlone && worker < most && NetJobRunner::IsInJob() &&
                                     CurrentTaskLane() == TaskLane::Worker &&
                                     &NetAllocator() == &replaced;
                platform::AtomicFetchAdd(&wrong, isRight ? 0u : 1u);
                platform::AtomicFetchAdd(&calls[index], 1u);
                platform::AtomicFetchSub(&inside[worker], 1u);
            });
            CHECK(wrong == 0);
            CHECK((runner.LastTimes().workers >= 1 && runner.LastTimes().workers <= most));
            for (usize index = 0; index < Jobs; ++index) {
                CHECK(calls[index] == (index < jobs ? 1 : 0));
            }
        }

        CHECK((!NetJobRunner::IsInJob() && replaced.Attempts() == 0));
    }
}

// 본문 여럿이 정말 함께 돈다. 저마다 다른 번호와 다른 스레드이고, 일한 시간은 모두 더한 것이다.
TEST(NetJobRunner_ParallelBodiesRunTogether) {
    constexpr uint32 Workers = 3;
    constexpr uint32 Together = Workers + 1;
    NetJobWorkers workers(Workers);
    NetJobRunner runner;
    runner.SetWorkers(&workers.scheduler);
    NetJobMeeting meeting(Together);
    uint64 threads[Together] = {};
    uint32 numbers[Together] = {};
    uint32 missed = 0;
    uint64 begins[Together] = {};
    uint64 ends[Together] = {};
    const uint64 beforeNs = platform::MonotonicNanoseconds();
    runner.Run(Together, [&](usize index, uint32 worker) noexcept {
        begins[index] = platform::MonotonicNanoseconds();
        threads[index] = platform::CurrentThreadId();
        numbers[index] = worker;
        platform::AtomicFetchAdd(&missed, meeting.Join() ? 0u : 1u);
        do {
            ends[index] = platform::MonotonicNanoseconds();
        } while (ends[index] == begins[index]);
    });
    const uint64 wholeNs = platform::MonotonicNanoseconds() - beforeNs;
    CHECK(missed == 0);
    CHECK((runner.LastTimes().workers == Together && runner.LastTimes().workNs != 0));
    // 지난 시간은 첫 본문의 시작부터 마지막 본문의 끝까지를 덮는다.
    uint64 firstNs = begins[0];
    uint64 lastNs = ends[0];
    for (uint32 at = 1; at < Together; ++at) {
        firstNs = begins[at] < firstNs ? begins[at] : firstNs;
        lastNs = ends[at] > lastNs ? ends[at] : lastNs;
    }

    CHECK((runner.LastTimes().elapsedNs >= lastNs - firstNs &&
           runner.LastTimes().elapsedNs <= wholeNs));
    for (uint32 at = 0; at < Together; ++at) {
        for (uint32 before = 0; before < at; ++before) {
            CHECK((threads[at] != threads[before] && numbers[at] != numbers[before]));
        }
    }
}

// worker가 모두 다른 일에 잡혀 있어도, scheduler가 끝났어도 부른 스레드가 끝까지 한다.
TEST(NetJobRunner_ParallelNeverWaitsForAWorker) {
    NetJobWorkers workers(4);
    NetJobRunner runner;
    runner.SetWorkers(&workers.scheduler);
    const uint64 caller = platform::CurrentThreadId();
    const auto runsAlone = [&]() noexcept {
        uint32 calls = 0;
        bool isHere = true;
        runner.Run(MostJobs, [&](usize, uint32 worker) noexcept {
            ++calls;
            isHere = isHere && worker == 0 && platform::CurrentThreadId() == caller;
        });
        return isHere && calls == MostJobs && runner.LastTimes().workers == 1;
    };
    {
        const NetBusyWorkers busy(workers.scheduler);
        CHECK(runsAlone());
        CHECK(workers.scheduler.Stats().inFlight == 4); // 거둔 것이 남지 않았다
    }

    CHECK(workers.scheduler.Shutdown());
    CHECK((runner.WorkerCount() == 5 && runsAlone()));
    runner.SetWorkers(nullptr);
    CHECK((runner.WorkerCount() == 1 && runsAlone()));
}

// 다른 방식을 쓰는 동안 준 worker는 쓰이지 않고, Parallel로 돌아오면 쓰인다.
TEST(NetJobRunner_WorkersOnlyMatterToParallel) {
    NetJobWorkers workers(4);
    NetJobRunner runner;
    runner.SetSerial();
    runner.SetWorkers(&workers.scheduler);
    CHECK((runner.Mode() == NetJobMode::Serial && runner.WorkerCount() == 1));
    runner.SetShuffled(1, 7);
    CHECK(runner.WorkerCount() == 7);
    runner.SetElsewhere();
    CHECK(runner.WorkerCount() == 1);
    runner.SetParallel();
    CHECK(runner.WorkerCount() == 5);
}

// 누가 스레드의 부동소수점 환경을 바꿔 놓았어도 본문은 정한 환경에서 돌고, 끝나면 바꿔 놓은 대로
// 돌려준다. 고친 것은 센다.
TEST(NetJobRunner_BodiesRunInTheExpectedFloatingPointEnvironment) {
    NetJobWorkers workers(3);
    const uint64 usual = platform::detail::ReadFloatingPointControl();
    const uint64 bits[] = {platform::detail::FlushToZeroBit(),
                           platform::detail::RoundTowardZeroBits()};
    for (uint32 mode = 0; mode <= OrderedModes; ++mode) {
        NetJobRunner runner;
        SetMode(runner, mode);
        if (mode == OrderedModes) {
            runner.SetWorkers(&workers.scheduler);
        }

        for (const uint64 changed : bits) {
            for (const bool isChanged : {false, true}) {
                if (isChanged) {
                    platform::detail::WriteFloatingPointControl(usual | changed);
                }

                uint32 wrong = 0;
                runner.Run(MostJobs, [&](usize, uint32) noexcept {
                    platform::AtomicFetchAdd(
                        &wrong, platform::IsDeterministicFloatingPointEnvironment() ? 0u : 1u);
                });
                const bool isKept =
                    platform::IsDeterministicFloatingPointEnvironment() != isChanged;
                platform::detail::WriteFloatingPointControl(usual);
                CHECK((wrong == 0 && isKept));
                // 다른 스레드 하나가 도는 방식에서는 부른 스레드의 환경이 쓰이지 않는다. 함께 도는
                // 방식에서는 부른 스레드가 하나도 맡지 못할 수 있다.
                const uint32 repaired = runner.LastTimes().repaired;
                CHECK((isChanged || repaired == 0));
                CHECK((!isChanged || mode == 2 || mode == OrderedModes || repaired == 1));
            }
        }
    }
}

// 한 본문은 몇 번이든, 다음 Run의 다른 본문도 쓸 수 있다. 한 Run의 두 본문이 쓰면 함께 돌지
// 않았어도 드러난다.
TEST(NetJobRunner_ClaimsBelongToOneJobOfARun) {
    NetJobRunner runner;
    NetJobClaim claims[MostJobs];
    claims[0].Take("not in a job");
    for (uint32 round = 0; round < 3; ++round) {
        runner.Run(MostJobs, [&](usize index, uint32) noexcept {
            claims[(index + round) % MostJobs].Take("two jobs used one claim");
            claims[(index + round) % MostJobs].Take("two jobs used one claim");
        });
    }

    CheckClaimIsFatal("ordered");
    CheckClaimIsFatal("shuffled");
}

} // namespace net_job_runner_tests_file
} // namespace rocks::net::test

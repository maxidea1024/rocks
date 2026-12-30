#include <NetBase/NetJobRunner.h>
#include <TestSupport/Test.h>

#include <Core/Memory/SystemAllocator.h>
#include <NetBase/NetMemory.h>
#include <Task/TaskLane.h>
#include <TestSupport/NFailAllocator.h>

namespace rocks::net::test {
namespace net_job_runner_tests_file {
namespace {

constexpr usize MostJobs = 100;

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

} // namespace

TEST(NetJobRunner_EveryModeRunsEachJobOnce) {
    SystemAllocator system;
    ::rocks::test::NFailAllocator replaced(system);
    const ScopedNetAllocatorOverride scope(replaced);
    for (uint32 mode = 0; mode < 3; ++mode) {
        NetJobRunner runner;
        if (mode == 1) {
            runner.SetShuffled(5, 4);
        } else if (mode == 2) {
            runner.SetElsewhere();
        }

        for (usize count = 0; count <= MostJobs; ++count) {
            const Recorded recorded = Record(runner, count);
            CHECK((recorded.count == count && recorded.isWrapped));
            CHECK(recorded.largestWorker < runner.WorkerCount());
            for (usize index = 0; index < count; ++index) {
                CHECK(recorded.calls[index] == 1);
                CHECK((mode == 1 || recorded.order[index] == index));
            }
        }

        CHECK((!NetJobRunner::IsInJob() && CurrentTaskLane() == TaskLane::None));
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

} // namespace net_job_runner_tests_file
} // namespace rocks::net::test

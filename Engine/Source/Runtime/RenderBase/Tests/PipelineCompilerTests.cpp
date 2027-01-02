#include "PipelineCacheBench.h"

#include <Platform/Sync.h>
#include <RenderBase/PipelineCompiler.h>
#include <RenderBase/PipelineCreationLog.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 파이프라인을 작업 스레드에서 미리 만드는 큐의 시험이다(Docs/Design/PipelinePrewarm 5장). 스레드
// 하나로 돌리고, 장치를 멈춰 두는 문(HoldNextPipeline)으로 차례를 정한다.
using namespace rocks;
using namespace rocks::render;
using namespace rocks::render::testing::pipeline_cache;
using rocks::render::testing::RecordingDevice;

namespace pipeline_compiler_tests_file {

constexpr graphics::PixelFormat FirstFormat = graphics::PixelFormat::RGBA8Unorm;
constexpr graphics::PixelFormat SecondFormat = graphics::PixelFormat::RGBA16Float;

PipelinePrewarmSettings OneThread() noexcept {
    PipelinePrewarmSettings settings;
    settings.threads = 1;
    return settings;
}

// 장치가 다음에 만드는 파이프라인 하나를 멈춰 둔다. 시험이 중간에 끝나도 연다.
struct Hold {
    explicit Hold(RecordingDevice& device) noexcept {
        device.HoldNextPipeline(entered, open);
    }

    ~Hold() noexcept {
        open.Signal();
    }

    platform::ManualResetEvent entered;
    platform::ManualResetEvent open;
};

// 만드는 중이거나 차례를 기다리는 동안 본다. 끝나는 것은 작업 스레드가 정한다.
PipelineReadiness Settled(const PipelineCache& cache, PipelineTicket ticket) noexcept {
    PipelineReadiness state = cache.Readiness(ticket);
    while (state == PipelineReadiness::Pending) {
        platform::YieldThread();
        state = cache.Readiness(ticket);
    }

    return state;
}

uint64 CreatedBy(const PipelineCreationStats& stats, PipelineCreationCause cause) noexcept {
    return stats.created[static_cast<usize>(cause)];
}

// 요청한 것은 작업 스레드가 만들고, 그릴 때는 기다리지 않고 받는다.
TEST(PipelineCompiler_MakesWhatIsRequested) {
    CacheBench bench;
    REQUIRE(bench.ready);
    PipelineCreationLog log;
    ShaderSet set(bench.Desc(&log));
    REQUIRE(bench.Open(set));
    PipelineCompiler compiler(Heap(), bench.device);
    compiler.ApplySettings(OneThread());
    PipelineCache cache(Heap(), bench.device, &compiler);
    CHECK(compiler.ThreadCount() == 0);
    const GraphicsPipelineRequest request = CacheBench::Request(set);
    const uint64 before = cache.Collect();
    const auto ticket = cache.Request(request, PipelinePriority::Required);
    REQUIRE(ticket);
    CHECK(compiler.ThreadCount() == 1);
    CHECK(Settled(cache, ticket.Value()) == PipelineReadiness::Ready);
    CHECK(compiler.PendingRequired() == 0 && compiler.QueuedCount() == 0);
    CHECK(cache.Collect() > before);
    CHECK(set.LeaseCount() == 0 && cache.Size() == 1);

    // 이미 있는 것을 다시 청하면 같은 번호다.
    const auto again = cache.Request(request, PipelinePriority::Low);
    REQUIRE(again);
    CHECK(again.Value() == ticket.Value());
    const uint64 settled = cache.Collect();
    log.BeginFrame(1);
    CHECK(cache.FindOrCreate(request).IsOk() && cache.FindOrCreate(request).IsOk());
    log.EndFrame(100);
    log.BeginFrame(2);
    log.EndFrame(10);
    log.BeginFrame(3);
    log.EndFrame(10);
    CHECK(cache.Hits() == 2 && cache.Misses() == 0 && cache.Collect() == settled);
    CHECK(bench.device.PipelineCreateCalls() == 1);

    // 작업 스레드의 기록까지 끝난 뒤에 본다.
    compiler.Close();
    const PipelineCreationStats stats = log.Stats();
    CHECK(stats.Created() == 1 && CreatedBy(stats, PipelineCreationCause::Prewarm) == 1);
    CHECK(stats.blockedNanoseconds == 0 && stats.creatingFrames == 0);
    CHECK(stats.firstUses == 1 && stats.firstUseFrames == 1 && stats.FirstUseFrameAverage() == 100);
    CHECK(stats.quietFrames == 1);
    CHECK(cache.Readiness(PipelineTicket{}) == PipelineReadiness::Missing);
}

// 급한 것부터 만들고, 같은 급함이면 먼저 온 것부터 만든다. 기다리는 것을 더 급하게 다시 청하면
// 앞으로 옮기고, 덜 급하게 청하면 그대로다.
TEST(PipelineCompiler_OrdersByPriority) {
    CacheBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    REQUIRE(bench.Open(set));
    PipelineCompiler compiler(Heap(), bench.device);
    compiler.ApplySettings(OneThread());
    PipelineCache cache(Heap(), bench.device, &compiler);
    const GraphicsPipelineRequest raised =
        CacheBench::Request(set, TonemapPixelType.hash, SecondFormat);
    Hold busy(bench.device);
    REQUIRE(cache.Request(CacheBench::Request(set), PipelinePriority::Low));
    (void)busy.entered.Wait();
    const auto normal = cache.Request(CacheBench::Request(set, TonemapPixelType.hash, FirstFormat),
                                      PipelinePriority::Normal);
    const auto low = cache.Request(raised, PipelinePriority::Low);
    const auto required =
        cache.Request(CacheBench::Request(set, CopyTexturePixelType.hash, SecondFormat),
                      PipelinePriority::Required);
    REQUIRE(normal && low && required);
    CHECK(compiler.PendingRequired() == 1 && compiler.QueuedCount() == 3);
    REQUIRE(cache.Request(raised, PipelinePriority::Required));
    CHECK(compiler.PendingRequired() == 2 && compiler.QueuedCount() == 3);
    REQUIRE(cache.Request(raised, PipelinePriority::Low));
    CHECK(compiler.PendingRequired() == 2);

    Hold first(bench.device);
    busy.open.Signal();
    (void)first.entered.Wait();
    Hold second(bench.device);
    first.open.Signal();
    (void)second.entered.Wait();
    // 먼저 온 급한 것이 끝났고, 올린 것을 만드는 중이다.
    CHECK(cache.Readiness(required.Value()) == PipelineReadiness::Ready);
    CHECK(cache.Readiness(low.Value()) == PipelineReadiness::Pending);
    CHECK(compiler.QueuedCount() == 1 && compiler.PendingRequired() == 1);
    Hold third(bench.device);
    second.open.Signal();
    (void)third.entered.Wait();
    CHECK(cache.Readiness(low.Value()) == PipelineReadiness::Ready);
    CHECK(cache.Readiness(normal.Value()) == PipelineReadiness::Pending);
    CHECK(compiler.PendingRequired() == 0);
    third.open.Signal();
    CHECK(Settled(cache, normal.Value()) == PipelineReadiness::Ready);
}

// 만드는 중인 것을 급하게 다시 청하면 끝날 때까지 급한 것으로 센다.
TEST(PipelineCompiler_RequiredWhileMaking) {
    CacheBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    REQUIRE(bench.Open(set));
    PipelineCompiler compiler(Heap(), bench.device);
    compiler.ApplySettings(OneThread());
    PipelineCache cache(Heap(), bench.device, &compiler);
    Hold hold(bench.device);
    const auto ticket = cache.Request(CacheBench::Request(set), PipelinePriority::Low);
    REQUIRE(ticket);
    (void)hold.entered.Wait();
    CHECK(compiler.PendingRequired() == 0);
    REQUIRE(cache.Request(CacheBench::Request(set), PipelinePriority::Required));
    CHECK(compiler.PendingRequired() == 1);
    hold.open.Signal();
    CHECK(Settled(cache, ticket.Value()) == PipelineReadiness::Ready);
    CHECK(compiler.PendingRequired() == 0);
}

// 차례를 기다리는 것을 그려야 하면 렌더 lane이 바로 만든다.
TEST(PipelineCompiler_LaneTakesAQueuedRequest) {
    CacheBench bench;
    REQUIRE(bench.ready);
    PipelineCreationLog log;
    ShaderSet set(bench.Desc(&log));
    REQUIRE(bench.Open(set));
    PipelineCompiler compiler(Heap(), bench.device);
    compiler.ApplySettings(OneThread());
    PipelineCache cache(Heap(), bench.device, &compiler);
    Hold hold(bench.device);
    REQUIRE(cache.Request(CacheBench::Request(set), PipelinePriority::Normal));
    (void)hold.entered.Wait();
    const GraphicsPipelineRequest wanted = CacheBench::Request(set, TonemapPixelType.hash);
    const auto ticket = cache.Request(wanted, PipelinePriority::Required);
    REQUIRE(ticket);
    CHECK(cache.FindOrCreate(wanted).IsOk());
    CHECK(cache.Readiness(ticket.Value()) == PipelineReadiness::Ready);
    CHECK(compiler.QueuedCount() == 0 && compiler.PendingRequired() == 0);
    CHECK(cache.Misses() == 1 && cache.Hits() == 0);
    hold.open.Signal();
    compiler.Close();
    const PipelineCreationStats stats = log.Stats();
    CHECK(bench.device.PipelineCreateCalls() == 2);
    CHECK(CreatedBy(stats, PipelineCreationCause::Late) == 1 &&
          CreatedBy(stats, PipelineCreationCause::Prewarm) == 1 && stats.firstUses == 0);
}

// 만드는 중인 것을 그려야 하면 끝나기를 기다린다. 기록은 기다린 쪽이 늦은 것으로 하나만 적는다.
TEST(PipelineCompiler_LaneWaitsForTheWorker) {
    CacheBench bench;
    REQUIRE(bench.ready);
    PipelineCreationLog log;
    ShaderSet set(bench.Desc(&log));
    REQUIRE(bench.Open(set));
    PipelineCompiler compiler(Heap(), bench.device);
    compiler.ApplySettings(OneThread());
    PipelineCache cache(Heap(), bench.device, &compiler);
    const GraphicsPipelineRequest request = CacheBench::Request(set);
    Maker makers[2];
    platform::Thread threads[2];
    Hold hold(bench.device);
    REQUIRE(cache.Request(request, PipelinePriority::Normal));
    (void)hold.entered.Wait();
    for (usize index = 0; index < 2; ++index) {
        makers[index].cache = &cache;
        makers[index].request = request;
        REQUIRE(threads[index].Start(&Maker::Run, &makers[index]) ==
                platform::ThreadStatus::Success);
        WaitForWaiter(cache, index + 1, makers[index].done);
    }

    hold.open.Signal();
    for (platform::Thread& thread : threads) {
        CHECK(thread.Join() == platform::ThreadStatus::Success);
    }

    compiler.Close();
    REQUIRE(makers[0].result && makers[1].result);
    CHECK(makers[0].result.Value() == makers[1].result.Value());
    const PipelineCreationStats stats = log.Stats();
    CHECK(bench.device.PipelineCreateCalls() == 1 && stats.Created() == 1);
    CHECK(CreatedBy(stats, PipelineCreationCause::Late) == 1 && stats.blockedNanoseconds != 0);
    CHECK(stats.firstUses == 0);
}

// 셰이더를 바꾸면 기다리던 요청은 번호를 그대로 둔 채 새 집합의 셰이더로 옮긴다. 코드가 바뀐 것은
// 지운다.
TEST(PipelineCompiler_ReplaceMovesQueuedRequests) {
    CacheBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    ShaderSet next(bench.Desc());
    REQUIRE(bench.Open(set) && bench.Open(next, CopyTexturePixelType.hash));
    PipelineCompiler compiler(Heap(), bench.device);
    compiler.ApplySettings(OneThread());
    PipelineCache cache(Heap(), bench.device, &compiler);
    Hold hold(bench.device);
    REQUIRE(cache.Request(CacheBench::Request(set, TonemapPixelType.hash, SecondFormat),
                          PipelinePriority::Normal));
    (void)hold.entered.Wait();
    const auto kept =
        cache.Request(CacheBench::Request(set, TonemapPixelType.hash), PipelinePriority::Required);
    const auto changed = cache.Request(CacheBench::Request(set), PipelinePriority::Required);
    REQUIRE(kept && changed);
    const uint64 before = cache.Collect();
    cache.ReplaceSet(set, next);
    CHECK(cache.Collect() > before);
    CHECK(cache.Readiness(kept.Value()) == PipelineReadiness::Pending);
    CHECK(cache.Readiness(changed.Value()) == PipelineReadiness::Missing);
    CHECK(compiler.PendingRequired() == 1 && compiler.QueuedCount() == 1);
    // 남은 lease는 만드는 중인 것의 둘뿐이다. 기다리는 요청은 새 집합의 것을 쥔다.
    CHECK(set.LeaseCount() == 2 && next.LeaseCount() == 2);
    hold.open.Signal();
    CHECK(Settled(cache, kept.Value()) == PipelineReadiness::Ready);
    CHECK(set.LeaseCount() == 0 && next.LeaseCount() == 0);
    set.Retire();
    const uint64 calls = bench.device.PipelineCreateCalls();
    CHECK(cache.FindOrCreate(CacheBench::Request(next, TonemapPixelType.hash)).IsOk());
    CHECK(bench.device.PipelineCreateCalls() == calls);
}

// 장면은 옛 집합이 회수된 뒤에야 새 집합으로 바꾼다. 그사이에 놀고 있는 작업 스레드가 기다리던
// 요청을 꺼내 잃어버리지 않고, 바꾼 뒤에는 깨어나 만든다.
TEST(PipelineCompiler_KeepsRequestsOfARetiredSet) {
    CacheBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    ShaderSet next(bench.Desc());
    ShaderSet other(bench.Desc());
    REQUIRE(bench.Open(set) && bench.Open(next) && bench.Open(other));
    PipelineCompiler compiler(Heap(), bench.device);
    compiler.ApplySettings(OneThread());
    PipelineCache cache(Heap(), bench.device, &compiler);
    PipelineCache others(Heap(), bench.device, &compiler);
    Hold hold(bench.device);
    REQUIRE(others.Request(CacheBench::Request(other), PipelinePriority::Normal));
    (void)hold.entered.Wait();
    const auto first = cache.Request(CacheBench::Request(set), PipelinePriority::Required);
    const auto second =
        cache.Request(CacheBench::Request(set, TonemapPixelType.hash), PipelinePriority::Normal);
    const auto last = others.Request(
        CacheBench::Request(other, CopyTexturePixelType.hash, SecondFormat), PipelinePriority::Low);
    REQUIRE(first && second && last);
    set.Retire();
    hold.open.Signal();
    // 가장 급하지 않은 것이 끝났다면 앞의 둘은 건너뛴 것이다.
    CHECK(Settled(others, last.Value()) == PipelineReadiness::Ready);
    CHECK(cache.Readiness(first.Value()) == PipelineReadiness::Pending);
    CHECK(cache.Readiness(second.Value()) == PipelineReadiness::Pending);
    CHECK(compiler.PendingRequired() == 1 && compiler.QueuedCount() == 2);
    cache.ReplaceSet(set, next);
    CHECK(Settled(cache, first.Value()) == PipelineReadiness::Ready);
    CHECK(Settled(cache, second.Value()) == PipelineReadiness::Ready);
    CHECK(compiler.PendingRequired() == 0 && compiler.QueuedCount() == 0);
    CHECK(set.LeaseCount() == 0 && next.LeaseCount() == 0);
}

// 따라가지 않은 요청이 남아 있어도 닫으면 모두 지우고 lease를 놓는다.
TEST(PipelineCompiler_CloseDropsRequestsOfARetiredSet) {
    CacheBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    REQUIRE(bench.Open(set));
    PipelineCompiler compiler(Heap(), bench.device);
    compiler.ApplySettings(OneThread());
    PipelineCache cache(Heap(), bench.device, &compiler);
    Hold hold(bench.device);
    REQUIRE(cache.Request(CacheBench::Request(set), PipelinePriority::Normal));
    (void)hold.entered.Wait();
    const auto queued =
        cache.Request(CacheBench::Request(set, TonemapPixelType.hash), PipelinePriority::Required);
    REQUIRE(queued);
    set.Retire();
    hold.open.Signal();
    compiler.Close();
    CHECK(cache.Readiness(queued.Value()) == PipelineReadiness::Missing);
    CHECK(compiler.PendingRequired() == 0 && compiler.QueuedCount() == 0);
    CHECK(set.LeaseCount() == 0);
}

// 장치 셰이더를 놓는 동안 집합은 이미 Retired다. 아직 Ready라면, 놓은 셰이더를 장치가 거절한 것을
// 작업 스레드가 셰이더의 잘못으로 기억한다.
TEST(PipelineCompiler_RetireMarksTheSetFirst) {
    struct Probe {
        static void Look(void* context) noexcept {
            Probe& self = *static_cast<Probe*>(context);
            ++self.calls;
            self.retired = self.retired && self.set->State() == ShaderSetState::Retired;
        }

        const ShaderSet* set = nullptr;
        uint32 calls = 0;
        bool retired = true;
    };
    CacheBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    REQUIRE(bench.Open(set));
    PipelineCache cache(Heap(), bench.device);
    REQUIRE(cache.FindOrCreate(CacheBench::Request(set)));
    Probe probe;
    probe.set = &set;
    bench.device.SetShaderRetireHook(&Probe::Look, &probe);
    set.Retire();
    bench.device.SetShaderRetireHook(nullptr, nullptr);
    CHECK(probe.calls == 2 && probe.retired);
}

// 작업 스레드는 드라이버가 만드는 동안만 우선순위를 내린다. 렌더 lane이 기다리면 바로 올린다.
TEST(PipelineCompiler_LowersPriorityInTheDriver) {
    struct Probe {
        static void Run(void* context) noexcept {
            platform::ThreadPriority& seen = *static_cast<platform::ThreadPriority*>(context);
            (void)platform::TrySetCurrentThreadPriority(platform::ThreadPriority::BelowNormal);
            if (platform::TrySetCurrentThreadPriority(platform::ThreadPriority::Normal)) {
                (void)platform::TrySetCurrentThreadPriority(platform::ThreadPriority::BelowNormal);
            }

            (void)platform::TryGetCurrentThreadPriority(seen);
        }
    };
    // 다시 올릴 수 없는 OS에서는 내리지 않는다.
    platform::ThreadPriority lowered = platform::ThreadPriority::Normal;
    platform::Thread probe;
    REQUIRE(probe.Start(&Probe::Run, &lowered) == platform::ThreadStatus::Success);
    REQUIRE(probe.Join() == platform::ThreadStatus::Success);

    CacheBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    REQUIRE(bench.Open(set));
    const bool laneWaits[] = {false, true};
    for (const bool waits : laneWaits) {
        PipelineCompiler compiler(Heap(), bench.device);
        compiler.ApplySettings(OneThread());
        PipelineCache cache(Heap(), bench.device, &compiler);
        const GraphicsPipelineRequest request = CacheBench::Request(set);
        Maker maker;
        maker.cache = &cache;
        maker.request = request;
        platform::Thread lane;
        {
            Hold hold(bench.device);
            REQUIRE(cache.Request(request, PipelinePriority::Normal));
            (void)hold.entered.Wait();
            if (waits) {
                REQUIRE(lane.Start(&Maker::Run, &maker) == platform::ThreadStatus::Success);
                WaitForWaiter(cache, 1, maker.done);
            }

            hold.open.Signal();
            if (waits) {
                CHECK(lane.Join() == platform::ThreadStatus::Success);
            }

            compiler.Close();
        }

        const RecordingDevice::HeldPriorities seen = bench.device.LastHeldPriorities();
        CHECK(seen.entered == lowered);
        CHECK(seen.released == (waits ? platform::ThreadPriority::Normal : lowered));
        CHECK(seen.returned == platform::ThreadPriority::Normal);
    }
}

// 장치가 셰이더를 거절한 까닭은 어느 스레드가 만들었든 그 호출의 문구다.
TEST(PipelineCompiler_ReportsARefusedShader) {
    CacheBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    REQUIRE(bench.Open(set));
    PipelineCompiler compiler(Heap(), bench.device);
    compiler.ApplySettings(OneThread());
    PipelineCache cache(Heap(), bench.device, &compiler);
    const GraphicsPipelineRequest request = CacheBench::Request(set);
    bench.device.SetShaderFailure(true);
    const auto ticket = cache.Request(request, PipelinePriority::Required);
    REQUIRE(ticket);
    CHECK(Settled(cache, ticket.Value()) == PipelineReadiness::Failed);
    CHECK(cache.FindOrCreate(request).Error() == ErrorCode::InvalidArgument);
    CHECK(cache.LastFailure().View() == RecordingDevice::RefusedShaderText);
    cache.ForgetFailures();
    CHECK(cache.FindOrCreate(request).Error() == ErrorCode::InvalidArgument);
    CHECK(cache.LastFailure().View() == RecordingDevice::RefusedShaderText);
    CHECK(bench.device.PipelineCreateCalls() == 0);
}

// 버린 것을 만드는 도중에 다시 청하면 변화 번호가 커진다. Readiness의 답이 바뀌기 때문이다.
TEST(PipelineCompiler_ReusingAnAbandonedRequestIsAChange) {
    CacheBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    ShaderSet other(bench.Desc());
    REQUIRE(bench.Open(set) && bench.Open(other));
    PipelineCompiler compiler(Heap(), bench.device);
    compiler.ApplySettings(OneThread());
    PipelineCache cache(Heap(), bench.device, &compiler);
    Hold hold(bench.device);
    const auto ticket = cache.Request(CacheBench::Request(set), PipelinePriority::Normal);
    REQUIRE(ticket);
    (void)hold.entered.Wait();
    cache.RetireSet(set);
    CHECK(cache.Readiness(ticket.Value()) == PipelineReadiness::Missing);
    const uint64 before = cache.Collect();
    const auto again = cache.Request(CacheBench::Request(other), PipelinePriority::Normal);
    REQUIRE(again);
    CHECK(again.Value() == ticket.Value() && cache.Collect() > before);
    CHECK(cache.Readiness(ticket.Value()) == PipelineReadiness::Pending);
    hold.open.Signal();
    CHECK(Settled(cache, ticket.Value()) == PipelineReadiness::Ready);
}

// 집합을 없애면 기다리던 요청은 지우고, 만드는 중이던 것은 끝난 뒤 Collect가 회수한다.
TEST(PipelineCompiler_RetireDropsRequests) {
    CacheBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    REQUIRE(bench.Open(set));
    PipelineCompiler compiler(Heap(), bench.device);
    compiler.ApplySettings(OneThread());
    PipelineCache cache(Heap(), bench.device, &compiler);
    Hold hold(bench.device);
    const auto making = cache.Request(CacheBench::Request(set), PipelinePriority::Required);
    REQUIRE(making);
    (void)hold.entered.Wait();
    const auto queued =
        cache.Request(CacheBench::Request(set, TonemapPixelType.hash), PipelinePriority::Required);
    REQUIRE(queued);
    cache.RetireSet(set);
    CHECK(cache.Readiness(making.Value()) == PipelineReadiness::Missing);
    CHECK(cache.Readiness(queued.Value()) == PipelineReadiness::Missing);
    CHECK(compiler.PendingRequired() == 0 && compiler.QueuedCount() == 0);
    hold.open.Signal();
    compiler.Close();
    CHECK(bench.device.PipelineCreateCalls() == 1 && set.LeaseCount() == 0);
    CHECK(bench.device.LivePipelines() == 1 && cache.Size() == 0);
    (void)cache.Collect();
    CHECK(bench.device.LivePipelines() == 0);
}

// 캐시 하나를 비워도 같은 컴파일러를 쓰는 다른 캐시의 요청은 그대로 간다.
TEST(PipelineCompiler_ClearLeavesOtherCaches) {
    CacheBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    REQUIRE(bench.Open(set));
    PipelineCompiler compiler(Heap(), bench.device);
    compiler.ApplySettings(OneThread());
    PipelineCache other(Heap(), bench.device, &compiler);
    {
        PipelineCache cache(Heap(), bench.device, &compiler);
        Hold hold(bench.device);
        const auto making = other.Request(CacheBench::Request(set), PipelinePriority::Normal);
        REQUIRE(making);
        (void)hold.entered.Wait();
        const auto dropped = cache.Request(CacheBench::Request(set), PipelinePriority::Required);
        const auto waiting = other.Request(CacheBench::Request(set, TonemapPixelType.hash),
                                           PipelinePriority::Normal);
        REQUIRE(dropped && waiting);
        // 다른 캐시가 만드는 중인 것을 기다리면 여기서 돌아오지 못한다.
        cache.Clear();
        CHECK(cache.Readiness(dropped.Value()) == PipelineReadiness::Missing);
        CHECK(compiler.QueuedCount() == 1 && compiler.PendingRequired() == 0);
        hold.open.Signal();
        CHECK(Settled(other, making.Value()) == PipelineReadiness::Ready);
        CHECK(Settled(other, waiting.Value()) == PipelineReadiness::Ready);
    }

    CHECK(other.Size() == 2 && bench.device.PipelineCreateCalls() == 2);
}

// Clear는 자기 캐시의 것을 만드는 중이면 끝나기를 기다린다.
TEST(PipelineCompiler_ClearWaitsForItsOwn) {
    struct Opener {
        const PipelineCache* cache = nullptr;
        platform::ManualResetEvent* open = nullptr;
        platform::Atomic<uint32> cleared;

        static void Run(void* context) noexcept {
            Opener& self = *static_cast<Opener*>(context);
            WaitForWaiter(*self.cache, 1, self.cleared);
            self.open->Signal();
        }
    };

    CacheBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    REQUIRE(bench.Open(set));
    PipelineCompiler compiler(Heap(), bench.device);
    compiler.ApplySettings(OneThread());
    PipelineCache cache(Heap(), bench.device, &compiler);
    Hold hold(bench.device);
    REQUIRE(cache.Request(CacheBench::Request(set), PipelinePriority::Normal));
    (void)hold.entered.Wait();
    Opener opener;
    opener.cache = &cache;
    opener.open = &hold.open;
    platform::Thread thread;
    REQUIRE(thread.Start(&Opener::Run, &opener) == platform::ThreadStatus::Success);
    cache.Clear();
    opener.cleared.Store<platform::MemoryOrder::Release>(1);
    CHECK(thread.Join() == platform::ThreadStatus::Success);
    CHECK(cache.Waits() >= 1 && cache.Size() == 0);
    CHECK(bench.device.LivePipelines() == 0 && set.LeaseCount() == 0);
}

// 닫으면 기다리던 요청은 만들지 않고, 만드는 중이던 것은 끝낸다. 그 뒤로는 받지 않지만 그릴 때는
// 만든다.
TEST(PipelineCompiler_Close) {
    CacheBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    REQUIRE(bench.Open(set));
    PipelineCompiler compiler(Heap(), bench.device);
    compiler.ApplySettings(OneThread());
    PipelineCache cache(Heap(), bench.device, &compiler);
    const auto made = cache.Request(CacheBench::Request(set), PipelinePriority::Normal);
    REQUIRE(made);
    CHECK(Settled(cache, made.Value()) == PipelineReadiness::Ready);
    compiler.Close();
    compiler.Close();
    CHECK(compiler.ThreadCount() == 0);
    const GraphicsPipelineRequest other = CacheBench::Request(set, TonemapPixelType.hash);
    CHECK(cache.Request(other, PipelinePriority::Required).Error() == ErrorCode::Destroyed);
    CHECK(compiler.PendingRequired() == 0 && set.LeaseCount() == 0);
    CHECK(cache.Readiness(made.Value()) == PipelineReadiness::Ready);
    CHECK(cache.FindOrCreate(other).IsOk());
}

// 장치를 잃으면 기다리던 요청을 모두 지운다. 기다리는 쪽이 멈추지 않는다.
TEST(PipelineCompiler_StopsWhenTheDeviceIsLost) {
    CacheBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    REQUIRE(bench.Open(set));
    PipelineCompiler compiler(Heap(), bench.device);
    compiler.ApplySettings(OneThread());
    PipelineCache cache(Heap(), bench.device, &compiler);
    Hold hold(bench.device);
    bench.device.SetPipelineFailure(true, ErrorCode::Destroyed);
    const auto making = cache.Request(CacheBench::Request(set), PipelinePriority::Required);
    REQUIRE(making);
    (void)hold.entered.Wait();
    const GraphicsPipelineRequest other = CacheBench::Request(set, TonemapPixelType.hash);
    const auto queued = cache.Request(other, PipelinePriority::Required);
    REQUIRE(queued);
    bench.device.InjectLost();
    hold.open.Signal();
    CHECK(Settled(cache, making.Value()) == PipelineReadiness::Missing);
    CHECK(Settled(cache, queued.Value()) == PipelineReadiness::Missing);
    compiler.Close();
    CHECK(bench.device.PipelineCreateCalls() == 1 && cache.FailedCount() == 0);
    CHECK(compiler.PendingRequired() == 0 && set.LeaseCount() == 0);
    CHECK(cache.Request(other, PipelinePriority::Required).Error() == ErrorCode::Destroyed);
}

// 정점 배치와 이름은 베낀다. 요청을 돌려준 뒤 부른 쪽이 덮어써도 만들 때의 내용이 같다.
TEST(PipelineCompiler_CopiesTheRequest) {
    CacheBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    REQUIRE(bench.Open(set));
    PipelineCompiler compiler(Heap(), bench.device);
    compiler.ApplySettings(OneThread());
    PipelineCache cache(Heap(), bench.device, &compiler);
    Hold hold(bench.device);
    REQUIRE(cache.Request(CacheBench::Request(set), PipelinePriority::Normal));
    (void)hold.entered.Wait();
    graphics::VertexAttribute attributes[1] = {};
    graphics::VertexStream streams[1] = {};
    streams[0].stride = 16;
    char name[] = "First";
    GraphicsPipelineRequest request = CacheBench::Request(set, TonemapPixelType.hash);
    request.state.layout = {Span<const graphics::VertexAttribute>(attributes),
                            Span<const graphics::VertexStream>(streams)};
    request.state.bindings.bufferViews[0] = StringView(name);
    const auto ticket = cache.Request(request, PipelinePriority::Normal);
    REQUIRE(ticket);
    streams[0].stride = 32;
    name[0] = 'X';
    // 덮어쓴 내용은 다른 파이프라인이다.
    const auto changed = cache.Request(request, PipelinePriority::Normal);
    REQUIRE(changed);
    CHECK(!(changed.Value() == ticket.Value()));
    hold.open.Signal();
    CHECK(Settled(cache, changed.Value()) == PipelineReadiness::Ready);
    CHECK(cache.Readiness(ticket.Value()) == PipelineReadiness::Ready);
    compiler.Close();
    uint64 strides[2] = {};
    usize count = 0;
    for (const auto& call : bench.device.Calls()) {
        if (call.op == RecordingDevice::Op::CreatePipeline && call.value != 0 && count < 2) {
            strides[count++] = call.value;
        }
    }

    CHECK(count == 2 && strides[0] == 16 && strides[1] == 32);
}

// 장치가 거절한 것은 기억한다. 지우면(ForgetFailures나 설정) 다시 만들어 본다.
TEST(PipelineCompiler_RemembersFailures) {
    CacheBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    REQUIRE(bench.Open(set));
    PipelineCompiler compiler(Heap(), bench.device);
    PipelinePrewarmSettings settings = OneThread();
    compiler.ApplySettings(settings);
    PipelineCache cache(Heap(), bench.device, &compiler);
    const GraphicsPipelineRequest request = CacheBench::Request(set);
    const bool throughSettings[] = {false, true};
    bench.device.SetPipelineFailure(true);
    for (const bool useSettings : throughSettings) {
        const uint64 calls = bench.device.PipelineCreateCalls();
        const auto ticket = cache.Request(request, PipelinePriority::Required);
        REQUIRE(ticket);
        CHECK(Settled(cache, ticket.Value()) == PipelineReadiness::Failed);
        CHECK(compiler.PendingRequired() == 0 && cache.FailedCount() == 1);
        CHECK(cache.FindOrCreate(request).Error() == ErrorCode::DependencyFailed);
        CHECK(cache.LastFailure().View() == RecordingDevice::RefusedPipelineText);
        CHECK(bench.device.PipelineCreateCalls() == calls + 1);
        const uint64 before = cache.Collect();
        if (useSettings) {
            settings.retryFailed = true;
            compiler.ApplySettings(settings);
        } else {
            cache.ForgetFailures();
        }

        CHECK(cache.Collect() > before && cache.FailedCount() == 0);
        CHECK(cache.Readiness(ticket.Value()) == PipelineReadiness::Missing);
    }

    // 켜 둔 채로 다시 적용해도 지우지 않는다.
    const auto ticket = cache.Request(request, PipelinePriority::Normal);
    REQUIRE(ticket);
    CHECK(Settled(cache, ticket.Value()) == PipelineReadiness::Failed);
    compiler.ApplySettings(settings);
    CHECK(cache.Readiness(ticket.Value()) == PipelineReadiness::Failed);
    cache.ForgetFailures();

    // 메모리가 모자란 것은 기억하지 않는다.
    bench.device.SetPipelineFailure(true, ErrorCode::OutOfMemory);
    const auto starved = cache.Request(request, PipelinePriority::Required);
    REQUIRE(starved);
    CHECK(Settled(cache, starved.Value()) == PipelineReadiness::Missing);
    CHECK(cache.FailedCount() == 0 && compiler.PendingRequired() == 0);
    bench.device.SetPipelineFailure(false);
    CHECK(cache.FindOrCreate(request).IsOk());
    CHECK(cache.LastFailure().View().IsEmpty());
}

// 미리 만들 수 없으면 Unsupported이고 스레드를 띄우지 않는다. 그릴 때는 그대로 만든다.
TEST(PipelineCompiler_Unsupported) {
    const graphics::PipelineCompileMode modes[] = {graphics::PipelineCompileMode::Blocking,
                                                   graphics::PipelineCompileMode::Deferrable,
                                                   graphics::PipelineCompileMode::Concurrent};
    for (const graphics::PipelineCompileMode mode : modes) {
        CacheBench bench;
        REQUIRE(bench.ready);
        bench.device.SetPipelineCompileMode(mode);
        ShaderSet set(bench.Desc());
        REQUIRE(bench.Open(set));
        PipelineCompiler compiler(Heap(), bench.device);
        PipelinePrewarmSettings settings = OneThread();
        // 마지막 것은 장치가 할 수 있지만 설정이 꺼졌다.
        settings.enabled = mode != graphics::PipelineCompileMode::Concurrent;
        compiler.ApplySettings(settings);
        PipelineCache cache(Heap(), bench.device, &compiler);
        const GraphicsPipelineRequest request = CacheBench::Request(set);
        CHECK(cache.Request(request, PipelinePriority::Normal).Error() == ErrorCode::Unsupported);
        CHECK(compiler.ThreadCount() == 0 && cache.FindOrCreate(request).IsOk());
    }

    CacheBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    REQUIRE(bench.Open(set));
    PipelineCache cache(Heap(), bench.device);
    CHECK(cache.Request(CacheBench::Request(set), PipelinePriority::Normal).Error() ==
          ErrorCode::Unsupported);
}

// 잘못된 요청은 남기지 않는다.
TEST(PipelineCompiler_RefusesBadRequests) {
    CacheBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    REQUIRE(bench.Open(set));
    PipelineCompiler compiler(Heap(), bench.device);
    compiler.ApplySettings(OneThread());
    PipelineCache cache(Heap(), bench.device, &compiler);
    CHECK(cache.Request(GraphicsPipelineRequest{}, PipelinePriority::Normal).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(!cache.LastFailure().View().IsEmpty());
    CHECK(cache.Request(ComputePipelineRequest{}, PipelinePriority::Normal).Error() ==
          ErrorCode::InvalidArgument);
    const GraphicsPipelineRequest request = CacheBench::Request(set);
    set.Retire();
    CHECK(cache.Request(request, PipelinePriority::Normal).Error() == ErrorCode::Destroyed);
    CHECK(compiler.QueuedCount() == 0 && bench.device.PipelineCreateCalls() == 0);
}

// 요청하는 동안 메모리가 어디서 모자라도 남는 것이 없고, 다시 청하면 된다.
TEST(PipelineCompiler_AllocationFailures) {
    CacheBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    REQUIRE(bench.Open(set));
    PipelineCompiler compiler(Heap(), bench.device);
    compiler.ApplySettings(OneThread());
    graphics::VertexAttribute attributes[1] = {};
    graphics::VertexStream streams[1] = {};
    streams[0].stride = 16;
    GraphicsPipelineRequest request = CacheBench::Request(set);
    request.state.layout = {Span<const graphics::VertexAttribute>(attributes),
                            Span<const graphics::VertexStream>(streams)};
    request.state.bindings.bufferViews[0] = "First";
    uint32 failures = 0;
    bool finished = false;
    constexpr usize MostAllocations = 64;
    for (usize attempt = 1; attempt <= MostAllocations && !finished; ++attempt) {
        test::NFailAllocator memory(Heap());
        PipelineCache cache(memory, bench.device, &compiler);
        memory.FailOnAttempt(attempt);
        const auto made = cache.Request(request, PipelinePriority::Required);
        finished = made.IsOk();
        if (!finished) {
            ++failures;
            CHECK(made.Error() == ErrorCode::OutOfMemory);
            CHECK(compiler.PendingRequired() == 0 && compiler.QueuedCount() == 0);
            CHECK(set.LeaseCount() == 0 && bench.device.LivePipelines() == 0);
        }

        memory.DisableFailure();
        const auto ticket = cache.Request(request, PipelinePriority::Required);
        REQUIRE(ticket);
        CHECK(Settled(cache, ticket.Value()) == PipelineReadiness::Ready);
        cache.Clear();
        CHECK(bench.device.LivePipelines() == 0 && set.LeaseCount() == 0);
    }

    // 상태의 키, 표, 상태(객체·배치 둘·이름), 목록, 찾기 표와 요청, 항목, 항목 목록, 쓰는 집합,
    // 찾기 표 둘이 저마다 할당한다.
    CHECK(finished && failures >= 14);
}

} // namespace pipeline_compiler_tests_file

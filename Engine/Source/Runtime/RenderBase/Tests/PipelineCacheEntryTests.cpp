#include "RecordingDevice.h"
#include "RegistryShaderSet.h"

#include <Core/Memory/SystemAllocator.h>
#include <Platform/Atomics.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <ShaderCore/ShaderTypeRegistry.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 파이프라인 캐시 항목의 상태 시험이다(Docs/Design/PipelinePrewarm 5.2절): 집합을 바꿀 때 코드가
// 같은 것만 남기기, 장치가 거절한 것을 기억하기, 여러 스레드가 함께 청할 때 한 번만 만들기, 만드는
// 동안 집합이나 캐시가 사라질 때.
using namespace rocks;
using namespace rocks::render;
using rocks::render::testing::RecordingDevice;
using rocks::render::testing::RegistryShaderSet;

namespace pipeline_cache_entry_tests_file {

SystemAllocator& Heap() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

// 엔진 셰이더로 집합을 여러 개 열고 전체 화면 pass의 요청을 만든다.
struct EntryBench {
    EntryBench() noexcept : device(Heap()), registry(Heap()) {
        ready = registry.Register(EngineShaderTypes()) &&
                registry.RegisterVertexInputTypes(EngineVertexInputTypes()) && registry.Freeze();
    }

    ShaderSetDesc Desc() noexcept {
        return RegistryShaderSet::Desc(Heap(), device, registry);
    }

    // changedType의 코드만 다른 라이브러리로 연다(0이면 모두 같다).
    bool Open(ShaderSet& set, uint64 changedType = 0) noexcept {
        Array<uint8> bytes(Heap());
        return RegistryShaderSet::BuildLibrary(Heap(), registry, bytes,
                                               shader::ShaderLibraryKind::Engine, 0, false, nullptr,
                                               0, changedType) &&
               set.OpenCooked(Move(bytes));
    }

    // pixelType으로 그리는 전체 화면 요청이다. 셰이더가 없으면 집합이 빈 요청이다.
    static GraphicsPipelineRequest
    Request(ShaderSet& set, uint64 pixelType = CopyTexturePixelType.hash,
            graphics::PixelFormat format = graphics::PixelFormat::RGBA8Unorm) noexcept {
        const auto entry = set.FindEntry(pixelType);
        auto request = entry ? FullscreenPipelineRequest(set, entry.Value(), format)
                             : Result<GraphicsPipelineRequest>::Failure(entry.Error());
        return request ? request.Value() : GraphicsPipelineRequest{};
    }

    RecordingDevice device;
    shader::ShaderTypeRegistry registry;
    bool ready = false;
};

// 다른 스레드에서 파이프라인 하나를 청한다.
struct Maker {
    PipelineCache* cache = nullptr;
    GraphicsPipelineRequest request;
    Result<graphics::PipelineHandle> result =
        Result<graphics::PipelineHandle>::Failure(ErrorCode::None);
    platform::Atomic<uint32> done;

    static void Run(void* context) noexcept {
        Maker& self = *static_cast<Maker*>(context);
        self.result = self.cache->FindOrCreate(self.request);
        self.done.Store<platform::MemoryOrder::Release>(1);
    }
};

// 캐시가 count번 기다리기 시작하거나 finished가 1이 될 때까지 본다. 기다려야 할 쪽이 기다리지 않고
// 끝나도 시험이 멈추지 않는다.
void WaitForWaiter(const PipelineCache& cache, uint64 count,
                   const platform::Atomic<uint32>& finished) noexcept {
    while (cache.Waits() < count && finished.Load<platform::MemoryOrder::Acquire>() == 0) {
        platform::YieldThread();
    }
}

// 코드가 그대로인 항목은 같은 파이프라인으로 남고, 바뀐 셰이더를 쓰던 것만 회수된다.
TEST(PipelineCacheEntry_ReplaceKeepsUnchangedCode) {
    EntryBench bench;
    REQUIRE(bench.ready);
    ShaderSet first(bench.Desc());
    ShaderSet second(bench.Desc());
    REQUIRE(bench.Open(first) && bench.Open(second, CopyTexturePixelType.hash));
    PipelineCache cache(Heap(), bench.device);
    const auto changed = cache.FindOrCreate(EntryBench::Request(first));
    const auto kept = cache.FindOrCreate(EntryBench::Request(first, TonemapPixelType.hash));
    REQUIRE(changed && kept);
    CHECK(cache.Size() == 2);
    cache.ReplaceSet(first, second);
    CHECK(cache.Size() == 1 && bench.device.LivePipelines() == 1);
    // 남은 항목은 새 집합만 쓴다. 새 집합으로 청하기 전에 옛 집합을 없애도 남아야 한다.
    first.Retire();
    cache.RetireSet(first);
    CHECK(cache.Size() == 1 && bench.device.LivePipelines() == 1);

    const auto keptAgain = cache.FindOrCreate(EntryBench::Request(second, TonemapPixelType.hash));
    REQUIRE(keptAgain);
    CHECK(keptAgain.Value() == kept.Value() && cache.Misses() == 2);
    const auto rebuilt = cache.FindOrCreate(EntryBench::Request(second));
    REQUIRE(rebuilt);
    CHECK(!(rebuilt.Value() == changed.Value()) && cache.Misses() == 3 && cache.Size() == 2);

    // 옛 집합은 더 쓰이지 않으므로 다시 없애도 그대로고, 새 집합을 없애면 모두 회수된다.
    cache.RetireSet(first);
    CHECK(cache.Size() == 2);
    cache.RetireSet(second);
    CHECK(cache.Size() == 0 && bench.device.LivePipelines() == 0);
}

// VS 코드나 PS 코드 하나만 달라도 다른 파이프라인이다.
TEST(PipelineCacheEntry_EveryStageIsInTheKey) {
    EntryBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    ShaderSet otherVertex(bench.Desc());
    ShaderSet otherPixel(bench.Desc());
    REQUIRE(bench.Open(set) && bench.Open(otherVertex, FullscreenTriangleVertexType.hash) &&
            bench.Open(otherPixel, CopyTexturePixelType.hash));
    PipelineCache cache(Heap(), bench.device);
    const auto first = cache.FindOrCreate(EntryBench::Request(set));
    const auto vertex = cache.FindOrCreate(EntryBench::Request(otherVertex));
    const auto pixel = cache.FindOrCreate(EntryBench::Request(otherPixel));
    REQUIRE(first && vertex && pixel);
    CHECK(!(first.Value() == vertex.Value()) && !(first.Value() == pixel.Value()) &&
          !(vertex.Value() == pixel.Value()));
    CHECK(cache.Size() == 3 && cache.Misses() == 3);
}

// 집합을 Retire해도 캐시에서 놓기 전에는 이미 만든 것을 계속 쓴다. 새로 만들지는 않는다. 다른
// 집합이 만든 것에 새로 붙지도 않는다.
TEST(PipelineCacheEntry_RetiredSetKeepsWhatItUsed) {
    EntryBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    ShaderSet other(bench.Desc());
    REQUIRE(bench.Open(set) && bench.Open(other));
    PipelineCache cache(Heap(), bench.device);
    const GraphicsPipelineRequest copy = EntryBench::Request(set);
    const GraphicsPipelineRequest tonemap = EntryBench::Request(set, TonemapPixelType.hash);
    const auto made = cache.FindOrCreate(copy);
    REQUIRE(made);
    set.Retire();
    const auto again = cache.FindOrCreate(copy);
    REQUIRE(again);
    CHECK(again.Value() == made.Value() && cache.Hits() == 1 && cache.Misses() == 1);
    CHECK(cache.FindOrCreate(tonemap).Error() == ErrorCode::Destroyed);

    REQUIRE(cache.FindOrCreate(EntryBench::Request(other)));
    REQUIRE(cache.FindOrCreate(EntryBench::Request(other, TonemapPixelType.hash)));
    CHECK(cache.FindOrCreate(tonemap).Error() == ErrorCode::Destroyed);
    cache.RetireSet(set);
    CHECK(cache.Size() == 2);
    CHECK(cache.FindOrCreate(copy).Error() == ErrorCode::Destroyed);
    // 놓은 집합의 몫이 되살아나지 않았으므로, 남은 집합만 없애도 모두 회수된다.
    cache.RetireSet(other);
    CHECK(cache.Size() == 0 && bench.device.LivePipelines() == 0);
}

// 같은 집합으로 거듭 청해도 쓰는 쪽은 하나로 적힌다(쓸수록 메모리가 늘지 않는다).
TEST(PipelineCacheEntry_RepeatedHitsDoNotAllocate) {
    EntryBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    REQUIRE(bench.Open(set));
    test::NFailAllocator memory(Heap());
    PipelineCache cache(memory, bench.device);
    const GraphicsPipelineRequest request = EntryBench::Request(set);
    REQUIRE(cache.FindOrCreate(request));
    const uint64 before = memory.Attempts();
    REQUIRE(cache.FindOrCreate(request));
    // 적중 한 번이 키를 만드는 데 쓰는 할당이다.
    const uint64 each = memory.Attempts() - before;
    constexpr uint64 Repeats = 64;
    for (uint64 index = 0; index < Repeats; ++index) {
        CHECK(cache.FindOrCreate(request).IsOk());
    }

    CHECK(memory.Attempts() - before == each * (Repeats + 1));
}

// 없앤 집합으로는 바꿀 수 없다. 코드가 같아도 남기지 않고 옛 집합을 없앤 것처럼 회수한다.
TEST(PipelineCacheEntry_ReplaceWithRetiredSetDropsAll) {
    EntryBench bench;
    REQUIRE(bench.ready);
    ShaderSet first(bench.Desc());
    ShaderSet retired(bench.Desc());
    REQUIRE(bench.Open(first) && bench.Open(retired));
    PipelineCache cache(Heap(), bench.device);
    REQUIRE(cache.FindOrCreate(EntryBench::Request(first)));
    retired.Retire();
    cache.ReplaceSet(first, retired);
    CHECK(cache.Size() == 0 && bench.device.LivePipelines() == 0);
}

// VS와 PS의 집합이 다르면 바뀐 쪽의 코드만 본다. VS만 바뀌어도 그 쌍은 회수된다.
TEST(PipelineCacheEntry_ReplaceLooksAtTheReplacedStage) {
    EntryBench bench;
    REQUIRE(bench.ready);
    ShaderSet vertexSet(bench.Desc());
    ShaderSet pixelSet(bench.Desc());
    ShaderSet otherPixels(bench.Desc());
    ShaderSet otherVertices(bench.Desc());
    REQUIRE(bench.Open(vertexSet) && bench.Open(pixelSet));
    // VS 집합으로 쓸 때만 뜻이 있는 변화와 PS 집합으로 쓸 때만 뜻이 있는 변화다.
    REQUIRE(bench.Open(otherPixels, FullscreenTriangleVertexType.hash));
    REQUIRE(bench.Open(otherVertices, FullscreenTriangleVertexType.hash));
    PipelineCache cache(Heap(), bench.device);
    GraphicsPipelineRequest request = EntryBench::Request(vertexSet);
    request.pixelSet = &pixelSet;
    const auto pipeline = cache.FindOrCreate(request);
    REQUIRE(pipeline);

    // PS 집합으로 쓰는 쪽은 VS 코드가 바뀐 것과 상관없다.
    cache.ReplaceSet(pixelSet, otherPixels);
    cache.RetireSet(pixelSet);
    CHECK(cache.Size() == 1);
    request.pixelSet = &otherPixels;
    const auto again = cache.FindOrCreate(request);
    REQUIRE(again);
    CHECK(again.Value() == pipeline.Value() && cache.Misses() == 1);
    cache.ReplaceSet(vertexSet, otherVertices);
    CHECK(cache.Size() == 0 && bench.device.LivePipelines() == 0);
}

// 다른 집합도 쓰는 항목은 한쪽을 없애도 남는다. 열지 못한 집합으로 바꾸면 없애는 것과 같다.
TEST(PipelineCacheEntry_SharedEntriesOutliveOneSet) {
    EntryBench bench;
    REQUIRE(bench.ready);
    ShaderSet first(bench.Desc());
    ShaderSet second(bench.Desc());
    ShaderSet closed(bench.Desc());
    REQUIRE(bench.Open(first) && bench.Open(second));
    PipelineCache cache(Heap(), bench.device);
    const auto made = cache.FindOrCreate(EntryBench::Request(first));
    const auto shared = cache.FindOrCreate(EntryBench::Request(second));
    REQUIRE(made && shared);
    CHECK(made.Value() == shared.Value() && cache.Size() == 1);
    cache.RetireSet(first);
    CHECK(cache.Size() == 1 && bench.device.LivePipelines() == 1);
    cache.ReplaceSet(second, closed);
    CHECK(cache.Size() == 0 && bench.device.LivePipelines() == 0);
}

// 장치가 거절한 것은 다시 만들어 보지 않는다. 메모리가 모자란 것은 다음에 다시 만든다.
TEST(PipelineCacheEntry_RemembersRejections) {
    EntryBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    ShaderSet recompiled(bench.Desc());
    REQUIRE(bench.Open(set) && bench.Open(recompiled, CopyTexturePixelType.hash));
    PipelineCache cache(Heap(), bench.device);
    const GraphicsPipelineRequest request = EntryBench::Request(set);
    bench.device.SetPipelineFailure(true);
    CHECK(cache.FindOrCreate(request).Error() == ErrorCode::DependencyFailed);
    bench.device.SetPipelineFailure(false);
    CHECK(cache.FindOrCreate(request).Error() == ErrorCode::DependencyFailed);
    CHECK(bench.device.PipelineCreateCalls() == 1 && cache.Hits() == 0 && cache.Misses() == 1);
    CHECK(cache.Size() == 0 && cache.FailedCount() == 1);

    // 셰이더를 고치면 키가 달라져 다시 만든다.
    cache.ReplaceSet(set, recompiled);
    CHECK(cache.FailedCount() == 0);
    CHECK(cache.FindOrCreate(EntryBench::Request(recompiled)).IsOk());

    const ErrorCode passing[] = {ErrorCode::OutOfMemory, ErrorCode::Destroyed};
    for (const ErrorCode error : passing) {
        const GraphicsPipelineRequest other =
            EntryBench::Request(recompiled, TonemapPixelType.hash,
                                error == ErrorCode::Destroyed ? graphics::PixelFormat::RGBA16Float
                                                              : graphics::PixelFormat::RGBA8Unorm);
        bench.device.SetPipelineFailure(true, error);
        CHECK(cache.FindOrCreate(other).Error() == error && cache.FailedCount() == 0);
        bench.device.SetPipelineFailure(false);
        CHECK(cache.FindOrCreate(other).IsOk());
    }
}

// 캐시의 메모리가 어디서 모자라도 장치에 만든 것을 잃지 않고, 다음에 그대로 다시 청할 수 있다.
TEST(PipelineCacheEntry_AllocationFailures) {
    EntryBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    REQUIRE(bench.Open(set));
    const GraphicsPipelineRequest request = EntryBench::Request(set);
    uint32 failures = 0;
    bool finished = false;
    constexpr usize MostAllocations = 64;
    for (usize attempt = 1; attempt <= MostAllocations && !finished; ++attempt) {
        test::NFailAllocator memory(Heap());
        PipelineCache cache(memory, bench.device);
        memory.FailOnAttempt(attempt);
        const auto made = cache.FindOrCreate(request);
        finished = made.IsOk();
        if (!finished) {
            ++failures;
            CHECK(made.Error() == ErrorCode::OutOfMemory);
            CHECK(cache.Size() == 0 && cache.FailedCount() == 0);
            CHECK(bench.device.LivePipelines() == 0 && set.LeaseCount() == 0);
            CHECK(cache.FindOrCreate(request).IsOk());
        }

        CHECK(cache.Size() == 1 && bench.device.LivePipelines() == 1);
        cache.Clear();
        CHECK(bench.device.LivePipelines() == 0);
    }

    // 키, 항목, 항목 목록, 쓰는 집합, 찾기 표가 저마다 할당한다.
    CHECK(finished && failures >= 5);
}

// 같은 것을 두 스레드가 청하면 늦은 쪽은 기다렸다가 같은 파이프라인을 받는다. 그동안 다른 것은
// 기다리지 않고 만든다.
TEST(PipelineCacheEntry_ConcurrentRequestsMakeOnce) {
    EntryBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    REQUIRE(bench.Open(set));
    PipelineCache cache(Heap(), bench.device);
    Maker makers[2];
    platform::Thread threads[2];
    for (Maker& maker : makers) {
        maker.cache = &cache;
        maker.request = EntryBench::Request(set);
    }

    platform::ManualResetEvent entered;
    platform::ManualResetEvent open;
    bench.device.HoldNextPipeline(entered, open);
    REQUIRE(threads[0].Start(&Maker::Run, &makers[0]) == platform::ThreadStatus::Success);
    (void)entered.Wait();
    // 만드는 동안 VS 집합과 PS 집합의 lease를 하나씩 쥔다.
    CHECK(set.LeaseCount() == 2 && cache.Size() == 0);
    REQUIRE(threads[1].Start(&Maker::Run, &makers[1]) == platform::ThreadStatus::Success);
    WaitForWaiter(cache, 1, makers[1].done);
    const auto other = cache.FindOrCreate(EntryBench::Request(set, TonemapPixelType.hash));
    open.Signal();
    for (platform::Thread& thread : threads) {
        CHECK(thread.Join() == platform::ThreadStatus::Success);
    }

    REQUIRE(other && makers[0].result && makers[1].result);
    CHECK(makers[0].result.Value() == makers[1].result.Value());
    CHECK(bench.device.PipelineCreateCalls() == 2 && cache.Size() == 2);
    // 다른 항목이 끝날 때도 깨어나 다시 기다릴 수 있다.
    CHECK(cache.Waits() >= 1 && cache.Misses() == 2 && cache.Hits() == 1);
    CHECK(set.LeaseCount() == 0);
}

// 만드는 동안 집합을 없애도 기다리지 않는다. 만든 쪽은 Destroyed를 받고, 파이프라인은 다음에
// 소유 스레드가 회수한다.
TEST(PipelineCacheEntry_SetRetiredWhileMaking) {
    EntryBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    ShaderSet next(bench.Desc());
    ShaderSet unrelated(bench.Desc());
    REQUIRE(bench.Open(set) && bench.Open(next) && bench.Open(unrelated));
    PipelineCache cache(Heap(), bench.device);
    const bool revives[] = {false, true};
    for (const bool revive : revives) {
        Maker maker;
        maker.cache = &cache;
        maker.request = EntryBench::Request(set, CopyTexturePixelType.hash,
                                            revive ? graphics::PixelFormat::RGBA16Float
                                                   : graphics::PixelFormat::RGBA8Unorm);
        platform::ManualResetEvent entered;
        platform::ManualResetEvent open;
        bench.device.HoldNextPipeline(entered, open);
        platform::Thread thread;
        REQUIRE(thread.Start(&Maker::Run, &maker) == platform::ThreadStatus::Success);
        (void)entered.Wait();
        cache.RetireSet(set);
        open.Signal();
        CHECK(thread.Join() == platform::ThreadStatus::Success);
        CHECK(maker.result.Error() == ErrorCode::Destroyed);
        CHECK(cache.Size() == 0 && bench.device.LivePipelines() == 1);
        if (revive) {
            // 코드가 같은 다른 집합이 먼저 청하면 버리지 않고 쓴다.
            const uint64 calls = bench.device.PipelineCreateCalls();
            CHECK(cache
                      .FindOrCreate(EntryBench::Request(next, CopyTexturePixelType.hash,
                                                        graphics::PixelFormat::RGBA16Float))
                      .IsOk());
            CHECK(bench.device.PipelineCreateCalls() == calls && cache.Size() == 1);
        }

        cache.RetireSet(unrelated);
        CHECK(bench.device.LivePipelines() == (revive ? 1u : 0u));
    }
}

// 기다리던 쪽의 집합이 그사이 회수되면 파이프라인이 있어도 Destroyed다.
TEST(PipelineCacheEntry_WaiterSetRetiredWhileWaiting) {
    EntryBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    ShaderSet waiting(bench.Desc());
    REQUIRE(bench.Open(set) && bench.Open(waiting));
    PipelineCache cache(Heap(), bench.device);
    Maker maker;
    Maker waiter;
    maker.cache = &cache;
    maker.request = EntryBench::Request(set);
    waiter.cache = &cache;
    waiter.request = EntryBench::Request(waiting);
    platform::ManualResetEvent entered;
    platform::ManualResetEvent open;
    bench.device.HoldNextPipeline(entered, open);
    platform::Thread makerThread;
    platform::Thread waiterThread;
    REQUIRE(makerThread.Start(&Maker::Run, &maker) == platform::ThreadStatus::Success);
    (void)entered.Wait();
    REQUIRE(waiterThread.Start(&Maker::Run, &waiter) == platform::ThreadStatus::Success);
    WaitForWaiter(cache, 1, waiter.done);
    cache.RetireSet(waiting);
    waiting.Retire();
    open.Signal();
    CHECK(makerThread.Join() == platform::ThreadStatus::Success);
    CHECK(waiterThread.Join() == platform::ThreadStatus::Success);
    CHECK(maker.result.IsOk() && waiter.result.Error() == ErrorCode::Destroyed);
    // 회수된 집합의 몫이 남지 않아, 만든 쪽의 집합만 없애도 모두 회수된다.
    cache.RetireSet(set);
    CHECK(cache.Size() == 0 && bench.device.LivePipelines() == 0);
}

// 만드는 동안 집합을 코드가 같은 집합으로 바꾸면 그대로 쓴다.
TEST(PipelineCacheEntry_SetReplacedWhileMaking) {
    EntryBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    ShaderSet next(bench.Desc());
    REQUIRE(bench.Open(set) && bench.Open(next));
    PipelineCache cache(Heap(), bench.device);
    Maker maker;
    maker.cache = &cache;
    maker.request = EntryBench::Request(set);
    platform::ManualResetEvent entered;
    platform::ManualResetEvent open;
    bench.device.HoldNextPipeline(entered, open);
    platform::Thread thread;
    REQUIRE(thread.Start(&Maker::Run, &maker) == platform::ThreadStatus::Success);
    (void)entered.Wait();
    cache.ReplaceSet(set, next);
    set.Retire();
    open.Signal();
    CHECK(thread.Join() == platform::ThreadStatus::Success);
    REQUIRE(maker.result);
    const auto found = cache.FindOrCreate(EntryBench::Request(next));
    REQUIRE(found);
    CHECK(found.Value() == maker.result.Value() && cache.Misses() == 1 && cache.Size() == 1);
}

// 만드는 동안 집합이 회수되어 실패하면 셰이더의 잘못으로 기억하지 않는다.
TEST(PipelineCacheEntry_FailureAfterRetireIsNotRemembered) {
    EntryBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    ShaderSet next(bench.Desc());
    REQUIRE(bench.Open(set) && bench.Open(next));
    PipelineCache cache(Heap(), bench.device);
    Maker maker;
    maker.cache = &cache;
    maker.request = EntryBench::Request(set);
    platform::ManualResetEvent entered;
    platform::ManualResetEvent open;
    bench.device.HoldNextPipeline(entered, open);
    bench.device.SetPipelineFailure(true);
    platform::Thread thread;
    REQUIRE(thread.Start(&Maker::Run, &maker) == platform::ThreadStatus::Success);
    (void)entered.Wait();
    cache.ReplaceSet(set, next);
    set.Retire();
    open.Signal();
    CHECK(thread.Join() == platform::ThreadStatus::Success);
    bench.device.SetPipelineFailure(false);
    CHECK(maker.result.Error() == ErrorCode::Destroyed && cache.FailedCount() == 0);
    CHECK(cache.FindOrCreate(EntryBench::Request(next)).IsOk());
}

// Clear는 만드는 중인 것이 끝나기를 기다린 뒤 모두 회수한다.
TEST(PipelineCacheEntry_ClearWaitsForTheMaker) {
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

    EntryBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    REQUIRE(bench.Open(set));
    PipelineCache cache(Heap(), bench.device);
    REQUIRE(cache.FindOrCreate(EntryBench::Request(set, TonemapPixelType.hash)));
    Maker maker;
    maker.cache = &cache;
    maker.request = EntryBench::Request(set);
    platform::ManualResetEvent entered;
    platform::ManualResetEvent open;
    bench.device.HoldNextPipeline(entered, open);
    platform::Thread makerThread;
    REQUIRE(makerThread.Start(&Maker::Run, &maker) == platform::ThreadStatus::Success);
    (void)entered.Wait();
    Opener opener;
    opener.cache = &cache;
    opener.open = &open;
    platform::Thread openerThread;
    REQUIRE(openerThread.Start(&Opener::Run, &opener) == platform::ThreadStatus::Success);
    cache.Clear();
    CHECK(cache.Waits() == 1 && bench.device.LivePipelines() == 0);
    opener.cleared.Store<platform::MemoryOrder::Release>(1);
    CHECK(openerThread.Join() == platform::ThreadStatus::Success);
    CHECK(makerThread.Join() == platform::ThreadStatus::Success);
    CHECK(maker.result.IsOk());
    // 기다리지 않고 비웠다면 그 뒤에 만들어진 파이프라인이 회수되지 않고 남는다.
    CHECK(bench.device.LivePipelines() == 0);
}

} // namespace pipeline_cache_entry_tests_file

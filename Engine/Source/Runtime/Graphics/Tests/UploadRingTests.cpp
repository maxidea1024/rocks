#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Graphics/StagingPool.h>
#include <Graphics/UploadRing.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace upload_ring_tests_file {

using namespace rocks::graphics;

namespace {

// CPU 메모리 staging과 만든·지운 수 기록이다.
class CountingSource final : public StagingSource {
public:
    explicit CountingSource(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<StagingMemory> CreateStaging(uint64 bytes) noexcept override {
        auto memory = allocator_.Allocate(static_cast<usize>(bytes), 16);
        if (!memory) {
            return Result<StagingMemory>::Failure(memory.Error());
        }

        ++created;
        StagingMemory staging;
        staging.resource = memory.Value();
        staging.data = static_cast<uint8*>(memory.Value());
        staging.size = bytes;
        return Result<StagingMemory>::Success(staging);
    }

    void DestroyStaging(const StagingMemory& memory) noexcept override {
        ++destroyed;
        (void)allocator_.Deallocate(memory.resource);
    }

    uint32 created = 0;
    uint32 destroyed = 0;

private:
    Allocator& allocator_;
};

} // namespace

TEST(UploadRing_RegionsAreNotReusedBeforeTheirFence) {
    SystemAllocator allocator;
    UploadRingAllocator ring(allocator);
    REQUIRE(ring.Reset(1024));
    auto first = ring.Allocate(400, 16);
    REQUIRE(first);
    CHECK(first.Value() == 0);
    ring.CloseBatch(1);
    auto second = ring.Allocate(400, 16);
    REQUIRE(second);
    CHECK(second.Value() == 400);
    ring.CloseBatch(2);
    // 남은 224 byte로는 300 byte를 받을 수 없고, 앞 구간은 fence 1 전이라 감을 수 없다(fence gate).
    CHECK(ring.Allocate(300, 16).Error() == ErrorCode::CapacityExceeded);
    CHECK(ring.OldestFence() == 1);
    ring.Reclaim(0);
    CHECK(ring.Allocate(300, 16).Error() == ErrorCode::CapacityExceeded);

    // fence 1이 끝나면 앞 구간을 다시 쓴다. 끝 칸을 버리고 0으로 감는다.
    ring.Reclaim(1);
    auto wrapped = ring.Allocate(300, 16);
    REQUIRE(wrapped);
    CHECK(wrapped.Value() == 0);
    CHECK(ring.Wraps() == 1);
    // 열린(닫히지 않은) 구간은 어떤 fence로도 회수하지 않는다.
    ring.Reclaim(1000);
    CHECK(ring.HasOpenAllocations());
    CHECK(ring.UsedBytes() >= 300);
    auto after = ring.Allocate(400, 16);
    REQUIRE(after);
    CHECK(after.Value() >= 300);
    ring.CloseBatch(3);
    ring.Reclaim(3);
    CHECK(ring.UsedBytes() == 0);
}

TEST(UploadRing_AlignmentAndLimits) {
    SystemAllocator allocator;
    UploadRingAllocator ring(allocator);
    CHECK(ring.Reset(0).Error() == ErrorCode::InvalidArgument);
    REQUIRE(ring.Reset(4096));
    CHECK(ring.Allocate(0, 16).Error() == ErrorCode::InvalidArgument);
    CHECK(ring.Allocate(8192, 16).Error() == ErrorCode::InvalidArgument);
    CHECK(ring.Allocate(16, 3).Error() == ErrorCode::InvalidArgument);
    auto small = ring.Allocate(10, 16);
    auto aligned = ring.Allocate(100, 512);
    REQUIRE(small && aligned);
    CHECK(aligned.Value() == 512);
    CHECK(ring.UsedBytes() == 612);
    ring.CloseBatch(5);
    ring.Reclaim(5);
    CHECK(ring.UsedBytes() == 0);

    // 가득 차면 감을 자리가 생길 때까지 거부한다.
    REQUIRE(ring.Reset(4096));
    for (uint32 index = 0; index < 4; ++index) {
        REQUIRE(ring.Allocate(1024, 16));
        ring.CloseBatch(10 + index);
    }

    CHECK(ring.Allocate(16, 16).Error() == ErrorCode::CapacityExceeded);
    ring.Reclaim(10);
    auto reused = ring.Allocate(1024, 16);
    REQUIRE(reused);
    CHECK(reused.Value() == 0);
}

TEST(UploadRing_GrowsToItsLimit) {
    SystemAllocator allocator;
    UploadRingAllocator ring(allocator);
    // 상한이 없거나 이미 닿았으면 자라지 않는다.
    REQUIRE(ring.Reset(1024));
    CHECK(ring.GrownCapacity(16) == 0);
    ring.Grow(2048);
    CHECK(ring.Capacity() == 1024);
    REQUIRE(ring.Reset(1024, 1024));
    CHECK(ring.GrownCapacity(16) == 0);

    REQUIRE(ring.Reset(1024, 3000));
    CHECK(ring.NewestFence() == 0);
    REQUIRE(ring.Allocate(600, 16));
    ring.CloseBatch(3);
    ring.Reclaim(3);
    REQUIRE(ring.Allocate(600, 16));
    ring.CloseBatch(4);
    CHECK(ring.Wraps() == 1);
    REQUIRE(ring.Allocate(300, 16));
    ring.CloseBatch(7);
    // 옛 버퍼를 놓는 때는 가장 새 묶음의 fence다.
    CHECK(ring.OldestFence() == 4 && ring.NewestFence() == 7);
    CHECK(ring.Allocate(600, 16).Error() == ErrorCode::CapacityExceeded);
    CHECK(ring.GrownCapacity(600) == 2048);
    ring.Grow(2048);
    CHECK(ring.Capacity() == 2048 && ring.UsedBytes() == 0);
    CHECK(ring.OldestFence() == 0 && ring.NewestFence() == 0);
    CHECK(ring.Wraps() == 1);
    auto first = ring.Allocate(2048, 16);
    REQUIRE(first);
    CHECK(first.Value() == 0);
    CHECK(ring.HasOpenAllocations());

    // 두 배가 상한을 넘으면 상한까지다. 열린 구간도 새 ring에는 남지 않는다.
    CHECK(ring.GrownCapacity(16) == 3000);
    ring.Grow(3000);
    CHECK(ring.Capacity() == 3000 && !ring.HasOpenAllocations());
    CHECK(ring.GrownCapacity(16) == 0);
}

// ring보다 큰 할당도 상한 안이면 한 번에 들어갈 만큼 키운다.
TEST(UploadRing_GrowsToFitOneAllocation) {
    SystemAllocator allocator;
    UploadRingAllocator ring(allocator);
    REQUIRE(ring.Reset(1024, 10000));
    CHECK(ring.Allocate(5000, 16).Error() == ErrorCode::CapacityExceeded);
    CHECK(!ring.HasOpenAllocations() && ring.UsedBytes() == 0);
    CHECK(ring.GrownCapacity(1024) == 2048 && ring.GrownCapacity(4096) == 4096);
    CHECK(ring.GrownCapacity(4097) == 8192 && ring.GrownCapacity(8193) == 10000);
    CHECK(ring.GrownCapacity(10000) == 10000 && ring.GrownCapacity(10001) == 0);
    // 상한보다 크면 키워도 담지 못한다.
    CHECK(ring.Allocate(10001, 16).Error() == ErrorCode::InvalidArgument);
    // 상한을 넘거나 지금보다 크지 않은 용량은 받지 않는다.
    ring.Grow(20000);
    ring.Grow(1024);
    CHECK(ring.Capacity() == 1024);
    ring.Grow(ring.GrownCapacity(5000));
    CHECK(ring.Capacity() == 8192);
    auto offset = ring.Allocate(5000, 16);
    REQUIRE(offset);
    CHECK(offset.Value() == 0);
}

TEST(UploadRing_KeepsAdvancingAfterItEmpties) {
    SystemAllocator allocator;
    UploadRingAllocator ring(allocator);
    REQUIRE(ring.Reset(1024));
    // 묶음마다 다 회수돼도 위치는 이어 가며, 끝에 자리가 없으면 0으로 감는다. GPU 완료 시점과
    // 상관없이 같은 위치가 나온다.
    const uint64 expected[3] = {0, 400, 0};
    for (uint64 index = 0; index < 3; ++index) {
        auto offset = ring.Allocate(400, 16);
        REQUIRE(offset);
        CHECK(offset.Value() == expected[index]);
        ring.CloseBatch(index + 1);
        ring.Reclaim(index + 1);
        CHECK(ring.UsedBytes() == 0);
    }

    CHECK(ring.Wraps() == 1);
    // 빈 링은 용량 전체를 한 번에 줄 수 있다.
    auto whole = ring.Allocate(1024, 16);
    REQUIRE(whole);
    CHECK(whole.Value() == 0);
    CHECK(ring.Wraps() == 2);
}

TEST(StagingPool_ReclaimsOnlyAfterTheUploadFence) {
    SystemAllocator allocator;
    CountingSource source(allocator);
    StagingPool pool(allocator, source, 1 << 20);
    auto staging = pool.Acquire(4096);
    REQUIRE(staging);
    CHECK(staging.Value().data != nullptr && staging.Value().size == 4096);
    CHECK(pool.Find(staging.Value().handle));
    REQUIRE(pool.MarkPending(staging.Value().handle));
    pool.Release(staging.Value().handle);
    CHECK(pool.Find(staging.Value().handle).Error() == ErrorCode::StaleHandle);

    // 업로드 묶음이 제출되기 전에는 어떤 완료 값으로도 재사용 목록에 가지 않는다.
    pool.Reclaim(1000);
    CHECK(pool.Stats().waiting == 1);
    pool.AssignPending(7);
    pool.Reclaim(6);
    CHECK(pool.Stats().waiting == 1);
    auto other = pool.Acquire(4096);
    REQUIRE(other);
    CHECK(source.created == 2);
    pool.Release(other.Value().handle);
    pool.Reclaim(7);
    CHECK(pool.Stats().waiting == 0 && pool.Stats().free == 2);

    // 빈 staging을 다시 쓰며 handle은 새로 발급한다.
    auto again = pool.Acquire(3000);
    REQUIRE(again);
    CHECK(source.created == 2);
    CHECK(pool.Stats().reused == 1);
    CHECK(!(again.Value().handle == staging.Value().handle));
    // 두 배보다 작은 요청은 큰 staging을 다시 쓰지 않는다.
    auto tiny = pool.Acquire(16);
    REQUIRE(tiny);
    CHECK(source.created == 3);
}

TEST(StagingPool_BudgetTrimsFreeStagingFirst) {
    SystemAllocator allocator;
    CountingSource source(allocator);
    StagingPool pool(allocator, source, 8192);
    CHECK(pool.Acquire(0).Error() == ErrorCode::InvalidArgument);
    CHECK(pool.Stats().budgetBytes == 8192);
    auto first = pool.Acquire(4096);
    auto second = pool.Acquire(4096);
    REQUIRE(first && second);
    CHECK(pool.Acquire(1024).Error() == ErrorCode::CapacityExceeded);
    pool.Release(first.Value().handle);
    pool.Reclaim(0);
    // 빈 staging을 지워 자리를 만든다(1024는 4096을 재사용하지 않는다).
    auto third = pool.Acquire(1024);
    REQUIRE(third);
    CHECK(source.destroyed == 1);
    CHECK(pool.Stats().createdBytes == 4096 + 1024);
    pool.Clear();
    CHECK(source.destroyed == 3);
}

// 예산보다 큰 요청은 다른 staging이 하나도 없을 때만 된다. 다 쓰면 바로 지운다.
TEST(StagingPool_OversizedStagingIsAlone) {
    SystemAllocator allocator;
    CountingSource source(allocator);
    StagingPool pool(allocator, source, 8192);
    auto small = pool.Acquire(1024);
    REQUIRE(small);
    CHECK(pool.Acquire(10000).Error() == ErrorCode::CapacityExceeded);
    // 가진 것과 더하면 넘치는 크기도 예산 안으로 보지 않는다.
    CHECK(pool.Acquire(~uint64{0}).Error() == ErrorCode::CapacityExceeded);
    REQUIRE(pool.MarkPending(small.Value().handle));
    pool.AssignPending(1);
    pool.Release(small.Value().handle);
    CHECK(pool.Acquire(10000).Error() == ErrorCode::CapacityExceeded);
    pool.Reclaim(1);
    auto large = pool.Acquire(10000);
    REQUIRE(large);
    CHECK(source.destroyed == 1);
    CHECK(pool.Stats().createdBytes == 10000);
    // 큰 것이 있는 동안에는 아무것도 더 주지 않는다.
    CHECK(pool.Acquire(16).Error() == ErrorCode::CapacityExceeded);
    REQUIRE(pool.MarkPending(large.Value().handle));
    pool.AssignPending(3);
    pool.Release(large.Value().handle);
    pool.Reclaim(2);
    CHECK(source.destroyed == 1);
    pool.Reclaim(3);
    CHECK(source.destroyed == 2);
    CHECK(pool.Stats().createdBytes == 0 && pool.Stats().free == 0);
    CHECK(pool.Acquire(16));
}

// 기다릴 업로드가 없는 staging은 회수를 부르지 않아도 돌아온다. 제출이 더 없으면 회수도 없다.
TEST(StagingPool_ReleaseWithoutAnUploadFreesAtOnce) {
    SystemAllocator allocator;
    CountingSource source(allocator);
    StagingPool pool(allocator, source, 8192);
    auto unused = pool.Acquire(4096);
    auto finished = pool.Acquire(4096);
    REQUIRE(unused && finished);
    pool.Release(unused.Value().handle);
    CHECK(pool.Stats().free == 1 && pool.Stats().waiting == 0);

    // 쥐고 있는 동안 업로드가 끝났다.
    REQUIRE(pool.MarkPending(finished.Value().handle));
    pool.AssignPending(4);
    pool.Reclaim(4);
    CHECK(pool.Stats().acquired == 1);
    pool.Release(finished.Value().handle);
    CHECK(pool.Stats().free == 2 && pool.Stats().waiting == 0);

    // 예산을 모두 쓰는 요청이 바로 된다. 예산보다 큰 것은 돌려받는 대로 지운다.
    auto whole = pool.Acquire(8192);
    REQUIRE(whole);
    CHECK(source.destroyed == 2);
    pool.Release(whole.Value().handle);
    auto large = pool.Acquire(10000);
    REQUIRE(large);
    pool.Release(large.Value().handle);
    CHECK(pool.Stats().createdBytes == 0 && pool.Stats().free == 0);

    // 다시 쓴 staging은 옛 fence를 물려받지 않고, 새 업로드의 fence를 기다린다.
    auto again = pool.Acquire(4096);
    REQUIRE(again && pool.MarkPending(again.Value().handle));
    pool.Release(again.Value().handle);
    CHECK(pool.Stats().waiting == 1);
    pool.AssignPending(9);
    pool.Reclaim(8);
    CHECK(pool.Stats().waiting == 1);
    pool.Reclaim(9);
    CHECK(pool.Stats().free == 1);
}

// 표시한 뒤 기록에 실패하면 표시만 지운다. 전에 받은 fence는 그대로 기다린다.
TEST(StagingPool_ClearPendingKeepsEarlierFences) {
    SystemAllocator allocator;
    CountingSource source(allocator);
    StagingPool pool(allocator, source, 1 << 20);
    auto unused = pool.Acquire(64);
    auto uploaded = pool.Acquire(64);
    REQUIRE(unused && uploaded);
    REQUIRE(pool.MarkPending(uploaded.Value().handle));
    pool.AssignPending(5);
    REQUIRE(pool.MarkPending(unused.Value().handle) && pool.MarkPending(uploaded.Value().handle));
    pool.ClearPending();
    pool.Release(unused.Value().handle);
    pool.Release(uploaded.Value().handle);
    // 한 번도 제출되지 않은 것은 바로, 제출된 것은 fence 5 뒤에 다시 쓴다.
    pool.Reclaim(4);
    CHECK(pool.Stats().free == 1 && pool.Stats().waiting == 1);
    pool.Reclaim(5);
    CHECK(pool.Stats().free == 2 && pool.Stats().waiting == 0);
}

// 자리가 모자라면 빈 staging을 필요한 만큼만 지운다. 쥐고 있는 것은 건드리지 않는다.
TEST(StagingPool_TrimsOnlyWhatItNeeds) {
    SystemAllocator allocator;
    CountingSource source(allocator);
    StagingPool pool(allocator, source, 4096);
    StagingHandle handles[4];
    for (StagingHandle& handle : handles) {
        auto staging = pool.Acquire(1024);
        REQUIRE(staging);
        handle = staging.Value().handle;
    }

    for (const uint32 index : {0u, 2u, 3u}) {
        pool.Release(handles[index]);
    }

    pool.Reclaim(0);
    CHECK(pool.Stats().free == 3);
    auto larger = pool.Acquire(2048);
    REQUIRE(larger);
    CHECK(source.destroyed == 2 && pool.Stats().free == 1);
    CHECK(pool.Find(handles[1]));
    CHECK(pool.Stats().createdBytes == 4096);
}
} // namespace upload_ring_tests_file

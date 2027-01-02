#include <Core/Memory/SystemAllocator.h>
#include <Graphics/GpuPagePool.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace gpu_page_pool_tests_file {

using namespace rocks::graphics;

constexpr GpuPagePool::Desc Small = {1024, 64, 512};

TEST(GpuPageAllocator_BestFitTakesTheSmallestHole) {
    SystemAllocator allocator;
    GpuPageAllocator page(allocator);
    REQUIRE(page.Reset(1000));
    auto a = page.Allocate(300, 1);
    auto b = page.Allocate(100, 1);
    auto c = page.Allocate(150, 1);
    auto d = page.Allocate(450, 1);
    REQUIRE(a && b && c && d);
    page.Free(a.Value());
    page.Free(c.Value());
    // 빈자리는 0..300과 400..550이다.
    auto tight = page.AllocateBestFit(120, 1);
    REQUIRE(tight);
    CHECK(tight.Value().offset == 400);
    auto wide = page.AllocateBestFit(200, 1);
    REQUIRE(wide);
    CHECK(wide.Value().offset == 0);
    CHECK(page.AllocateBestFit(200, 1).Error() == ErrorCode::CapacityExceeded);
    CHECK(page.AllocateBestFit(0, 1).Error() == ErrorCode::InvalidArgument);
}

TEST(GpuPagePool_AsksForAPageOnlyWhenNothingFits) {
    SystemAllocator allocator;
    GpuPagePool pool(allocator, Small);
    CHECK(pool.Accepts(512) && !pool.Accepts(513) && !pool.Accepts(0));
    CHECK(pool.Allocate(513).Error() == ErrorCode::InvalidArgument);
    CHECK(pool.Allocate(10).Error() == ErrorCode::CapacityExceeded);
    auto first = pool.AddPage();
    REQUIRE(first);
    CHECK(first.Value() == 0 && pool.PageCount() == 1 && pool.HeldBytes() == 1024);

    // 크기도 64 단위로 잡는다.
    auto a = pool.Allocate(10);
    auto b = pool.Allocate(65);
    REQUIRE(a && b);
    CHECK(a.Value().block.offset == 0 && b.Value().block.offset == 64);
    CHECK(pool.UsedBytes() == 192);
    auto c = pool.Allocate(512);
    REQUIRE(c);
    CHECK(pool.Allocate(512).Error() == ErrorCode::CapacityExceeded);
    auto second = pool.AddPage();
    REQUIRE(second);
    auto d = pool.Allocate(512);
    REQUIRE(d);
    CHECK(d.Value().page == 1 && d.Value().block.offset == 0);
}

TEST(GpuPagePool_FillsTheFullestPageThatFits) {
    SystemAllocator allocator;
    GpuPagePool pool(allocator, Small);
    REQUIRE(pool.AddPage());
    auto low = pool.Allocate(128);
    auto half = pool.Allocate(512);
    auto rest = pool.Allocate(384);
    REQUIRE(low && half && rest);
    REQUIRE(pool.AddPage());
    auto other = pool.Allocate(256);
    REQUIRE(other);
    CHECK(other.Value().page == 1);

    // 0번은 640을 쓰고 빈자리가 384, 1번은 256을 쓴다. 더 찬 0번에 들어간다.
    pool.Free(rest.Value(), 1);
    auto fits = pool.Allocate(256);
    REQUIRE(fits);
    CHECK(fits.Value().page == 0);
    // 남은 128로는 안 되는 것은 1번에 간다.
    auto spills = pool.Allocate(256);
    REQUIRE(spills);
    CHECK(spills.Value().page == 1);

    // 0번의 합은 넉넉하지만 이어진 자리가 없으면 다음 페이지를 본다.
    auto tail = pool.Allocate(128);
    REQUIRE(tail);
    CHECK(tail.Value().page == 0);
    pool.Free(low.Value(), 2);
    pool.Free(tail.Value(), 2);
    auto split = pool.Allocate(256);
    REQUIRE(split);
    CHECK(split.Value().page == 1);
}

TEST(GpuPagePool_GivesBackPagesIdleForTheLag) {
    SystemAllocator allocator;
    GpuPagePool pool(allocator, Small);
    REQUIRE(pool.AddPage());
    auto a = pool.Allocate(512);
    auto b = pool.Allocate(512);
    REQUIRE(a && b);
    REQUIRE(pool.AddPage());
    auto c = pool.Allocate(512);
    REQUIRE(c);

    uint32 page = 99;
    pool.Free(a.Value(), 10);
    CHECK(!pool.TakeIdlePage(1000, 20, page));
    pool.Free(b.Value(), 15);
    CHECK(!pool.TakeIdlePage(34, 20, page));
    CHECK(pool.TakeIdlePage(35, 20, page) && page == 0);
    CHECK(!pool.TakeIdlePage(1000, 20, page));
    CHECK(pool.PageCount() == 1 && pool.HeldBytes() == 1024 && pool.UsedBytes() == 512);

    // 놓은 번호를 다시 쓴다. 남은 1번 페이지의 구간은 그대로다.
    auto again = pool.AddPage();
    REQUIRE(again);
    CHECK(again.Value() == 0);
    pool.Free(c.Value(), 40);
    CHECK(pool.UsedBytes() == 0);
}

} // namespace gpu_page_pool_tests_file

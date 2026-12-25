#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/LcgFractionStream.h>
#include <Renderer/GlobalDistanceFieldClipmaps.h>
#include <Renderer/GlobalDistanceFieldSampling.h>
#include <Shared/GlobalDistanceFieldLayout.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 전역 거리장 clipmap의 갱신 판단 시험이다(Docs/Design/Renderer 37.5c절 4): 배치, 주기, 판, 바뀐
// 상자, 부분 갱신이 전체 갱신과 같은가.
using namespace rocks;
using namespace rocks::render;

namespace global_distance_field_clipmaps_tests_file {

constexpr double TestExtent = 1200.0;
constexpr uint32 TestPages = 12;
constexpr double TestPageSize = 2.0 * TestExtent / TestPages;

// 축마다 page 12개, page 하나가 2 m인 clipmap 셋이다. 매번 모두 갱신한다.
GlobalDistanceFieldSettings TestSettings() noexcept {
    GlobalDistanceFieldSettings settings;
    settings.resolution = 84;
    settings.clipmapExtent = static_cast<float>(TestExtent);
    settings.clipmaps = 3;
    settings.staggeredUpdates = false;
    return settings;
}

GlobalDistanceFieldView ViewAt(const Vec3d& origin) noexcept {
    GlobalDistanceFieldView view;
    view.origin = origin;
    view.viewDistance = 1000.0;
    return view;
}

Box<double> BoxAt(const Vec3d& center, double extent) noexcept {
    return Box<double>{center - Vec3d::Splat(extent), center + Vec3d::Splat(extent)};
}

bool Near(double left, double right, double tolerance = 1.0e-6) noexcept {
    return math::Abs(left - right) <= tolerance;
}

bool Near(const Vec3d& left, const Vec3d& right, double tolerance = 1.0e-6) noexcept {
    return Near(left.x, right.x, tolerance) && Near(left.y, right.y, tolerance) &&
           Near(left.z, right.z, tolerance);
}

// clipmap 전체를 덮는 상자 하나인가다.
bool IsWhole(const GlobalDistanceFieldClipmaps& clipmaps, uint32 clipmap,
             GlobalDistanceFieldLayer layer) noexcept {
    const Span<const GlobalDistanceFieldUpdateBox> boxes = clipmaps.Boxes(clipmap, layer);
    return boxes.Size() == 1 && Near(boxes[0].center, clipmaps.Clipmap(clipmap).center) &&
           Near(boxes[0].extent, Vec3d::Splat(clipmaps.Layout().Extent(clipmap)));
}

bool IsIdle(const GlobalDistanceFieldClipmaps& clipmaps, uint32 clipmap) noexcept {
    return clipmaps.Boxes(clipmap, GlobalDistanceFieldLayer::Static).IsEmpty() &&
           clipmaps.Boxes(clipmap, GlobalDistanceFieldLayer::Full).IsEmpty();
}

// 상태 하나와 그것을 한 프레임 돌리는 도구다.
struct Bench {
    Bench() noexcept : clipmaps(allocator) {
    }

    bool Frame(const Vec3d& origin) noexcept {
        const bool updated = clipmaps.Update(settings, ViewAt(origin)).IsOk();
        clipmaps.MarkBuilt();
        return updated;
    }

    SystemAllocator allocator;
    GlobalDistanceFieldSettings settings = TestSettings();
    GlobalDistanceFieldClipmaps clipmaps;
};

TEST(GlobalDistanceFieldClipmaps_LayoutRounding) {
    struct Case {
        uint32 resolution;
        uint32 pages;
    };
    for (const Case& entry : {Case{1, 4}, Case{28, 4}, Case{29, 8}, Case{84, 12}, Case{252, 36},
                              Case{280, 40}, Case{1000, 40}}) {
        GlobalDistanceFieldSettings settings;
        settings.resolution = entry.resolution;
        const GlobalDistanceFieldLayout layout = MakeGlobalDistanceFieldLayout(settings, 0.0);
        CHECK(layout.pagesPerAxis == entry.pages);
        CHECK(layout.Resolution() == entry.pages * GlobalDistanceFieldUniquePageSize);
        CHECK(layout.CellsPerAxis() * GlobalDistanceFieldCellPages == entry.pages);
    }

    GlobalDistanceFieldSettings settings;
    const GlobalDistanceFieldLayout layout =
        MakeGlobalDistanceFieldLayout(settings, DefaultGlobalDistanceFieldViewDistance);
    CHECK(layout.clipmapCount == 4 && layout.layers == 2 && layout.mipResolution == 63);
    CHECK(Near(layout.Extent(0), 2500.0) && Near(layout.Extent(3), 20000.0));
    CHECK(Near(layout.VoxelSize(0), 5000.0 / 252.0) && Near(layout.PageSize(1), 10000.0 / 36.0));
    CHECK(Near(layout.InfluenceRadius(2), 4.0 * 20000.0 / 252.0));
    // 36³ × 4 × 2 × 0.3 = 111975 page는 128² page짜리 일곱 장이다.
    CHECK(layout.atlasSlices == 7 && layout.AtlasPages() == 7 * 128 * 128);

    settings.separateStatic = false;
    settings.occupancy = 0.0f;
    settings.mipFactor = 8;
    const GlobalDistanceFieldLayout single = MakeGlobalDistanceFieldLayout(settings, 0.0);
    CHECK(single.layers == 1 && single.mipFactor == 8 && single.mipResolution == 32);
    // 점유율은 0.1보다 작아지지 않는다.
    CHECK(single.atlasSlices == 2);
}

// 시야가 멀면 clipmap을 더 둔다. 여섯을 넘지 않는다.
TEST(GlobalDistanceFieldClipmaps_LayoutFollowsTheViewDistance) {
    GlobalDistanceFieldSettings settings;
    const auto countAt = [&](double distance) noexcept {
        return MakeGlobalDistanceFieldLayout(settings, distance).clipmapCount;
    };
    CHECK(countAt(0.0) == 4 && countAt(39999.0) == 4);
    CHECK(countAt(40000.0) == 5 && countAt(79999.0) == 5);
    CHECK(countAt(80000.0) == 6 && countAt(1.0e9) == 6);
    settings.fastCamera = true;
    CHECK(countAt(0.0) == 5 && countAt(80000.0) == 6);
    settings.fastCamera = false;
    settings.clipmaps = 0;
    CHECK(countAt(0.0) == 1);
    settings.clipmaps = 100;
    CHECK(countAt(0.0) == 6);
}

TEST(GlobalDistanceFieldClipmaps_Schedule) {
    struct Case {
        uint32 clipmaps;
        uint32 perFrame;
        uint32 expected[MaxGlobalDistanceFieldClipmaps];
    };
    const Case cases[] = {{4, 2, {128, 64, 32, 32, 0, 0}},  {4, 1, {64, 32, 16, 16, 0, 0}},
                          {6, 2, {128, 64, 32, 16, 8, 8}},  {6, 3, {128, 128, 64, 32, 16, 16}},
                          {3, 6, {128, 128, 128, 0, 0, 0}}, {1, 2, {128, 0, 0, 0, 0, 0}},
                          {2, 2, {128, 128, 0, 0, 0, 0}}};
    for (const Case& entry : cases) {
        uint32 counts[MaxGlobalDistanceFieldClipmaps] = {};
        for (uint32 update = 0; update < 128; ++update) {
            uint32 scheduled = 0;
            for (uint32 clipmap = 0; clipmap < entry.clipmaps; ++clipmap) {
                if (IsGlobalDistanceFieldClipmapScheduled(clipmap, entry.clipmaps, update,
                                                          entry.perFrame)) {
                    ++counts[clipmap];
                    ++scheduled;
                }
            }

            CHECK(scheduled == math::Min(entry.clipmaps, entry.perFrame));
        }

        for (uint32 clipmap = 0; clipmap < MaxGlobalDistanceFieldClipmaps; ++clipmap) {
            CHECK(counts[clipmap] == entry.expected[clipmap]);
        }
    }
}

// 객체 격자를 켜거나 끄면 모두 비우고 다시 만든다.
TEST(GlobalDistanceFieldClipmaps_ObjectGridResets) {
    Bench bench;
    GlobalDistanceFieldView view = ViewAt(Vec3d());
    const auto update = [&]() noexcept {
        const bool updated = bench.clipmaps.Update(bench.settings, view).IsOk();
        bench.clipmaps.MarkBuilt();
        return updated;
    };
    REQUIRE(update());
    CHECK(!bench.clipmaps.Layout().objectGrid);
    REQUIRE(update());
    CHECK(!bench.clipmaps.Resets());
    for (const bool grid : {true, false}) {
        view.objectGrid = grid;
        REQUIRE(update());
        CHECK(bench.clipmaps.Resets() && bench.clipmaps.Layout().objectGrid == grid);
        REQUIRE(update());
        CHECK(!bench.clipmaps.Resets());
    }
}

// 처음과, 만들지 못한 뒤와, 배치가 바뀐 뒤는 모두 비우고 다시 만든다.
TEST(GlobalDistanceFieldClipmaps_Resets) {
    Bench bench;
    GlobalDistanceFieldClipmaps& clipmaps = bench.clipmaps;
    CHECK(!clipmaps.IsValid());
    const auto isReset = [&]() noexcept {
        bool whole = clipmaps.IsValid() && clipmaps.Resets();
        for (uint32 clipmap = 0; clipmap < clipmaps.ClipmapCount(); ++clipmap) {
            const GlobalDistanceFieldClipmap& placed = clipmaps.Clipmap(clipmap);
            whole = whole && IsWhole(clipmaps, clipmap, GlobalDistanceFieldLayer::Full) &&
                    placed.scroll[0] == 0 && placed.scroll[1] == 0 && placed.scroll[2] == 0;
        }

        return whole;
    };
    REQUIRE(bench.Frame(Vec3d(90.0, -110.0, 0.0)));
    CHECK(isReset() && clipmaps.ClipmapCount() == 3);
    CHECK(IsWhole(clipmaps, 0, GlobalDistanceFieldLayer::Static));
    // 중심은 가장 가까운 page 모서리다.
    CHECK(Near(clipmaps.Clipmap(0).center, Vec3d(0.0, -TestPageSize, 0.0)));
    CHECK(Near(clipmaps.Clipmap(1).center, Vec3d()));

    REQUIRE(bench.Frame(Vec3d()));
    CHECK(!clipmaps.Resets());
    REQUIRE(bench.Frame(Vec3d()));
    CHECK(!clipmaps.Resets() && IsIdle(clipmaps, 0) && IsIdle(clipmaps, 1) && IsIdle(clipmaps, 2));

    // 상자를 만들지 못했다.
    REQUIRE(clipmaps.Update(bench.settings, ViewAt(Vec3d())));
    REQUIRE(bench.Frame(Vec3d()));
    CHECK(isReset());

    clipmaps.Invalidate();
    CHECK(!clipmaps.IsValid());
    REQUIRE(bench.Frame(Vec3d(3000.0, 0.0, 0.0)));
    CHECK(isReset());

    bench.settings.separateStatic = false;
    REQUIRE(bench.Frame(Vec3d(3000.0, 0.0, 0.0)));
    CHECK(isReset() && clipmaps.Boxes(0, GlobalDistanceFieldLayer::Static).IsEmpty());
    bench.settings.clipmaps = 2;
    REQUIRE(bench.Frame(Vec3d(3000.0, 0.0, 0.0)));
    CHECK(isReset() && clipmaps.ClipmapCount() == 2);
    // 자원과 상관없는 설정은 그대로다.
    bench.settings.objectsPerCell = 7;
    REQUIRE(bench.Frame(Vec3d(3000.0, 0.0, 0.0)));
    CHECK(!clipmaps.Resets());
}

// 옮긴 자리는 축마다 판 하나다.
TEST(GlobalDistanceFieldClipmaps_RevealedSlabs) {
    Bench bench;
    GlobalDistanceFieldClipmaps& clipmaps = bench.clipmaps;
    REQUIRE(bench.Frame(Vec3d()));

    REQUIRE(bench.Frame(Vec3d(2.0 * TestPageSize, 0.0, 0.0)));
    const auto boxes = [&](uint32 clipmap) noexcept {
        return clipmaps.Boxes(clipmap, GlobalDistanceFieldLayer::Full);
    };
    REQUIRE(boxes(0).Size() == 1 && boxes(1).Size() == 1);
    CHECK(clipmaps.Boxes(0, GlobalDistanceFieldLayer::Static).Size() == 1);
    CHECK(Near(clipmaps.Clipmap(0).center, Vec3d(400.0, 0.0, 0.0)));
    CHECK(clipmaps.Clipmap(0).scroll[0] == 2 && clipmaps.Clipmap(1).scroll[0] == 1);
    CHECK(Near(boxes(0)[0].center, Vec3d(1400.0, 0.0, 0.0)));
    CHECK(Near(boxes(0)[0].extent, Vec3d(200.0, TestExtent, TestExtent)));
    CHECK(Near(boxes(1)[0].center, Vec3d(2600.0, 0.0, 0.0)));
    CHECK(Near(boxes(1)[0].extent, Vec3d(200.0, 2.0 * TestExtent, 2.0 * TestExtent)));
    // page의 절반을 움직이면 다음 모서리로 옮겨 간다.
    CHECK(clipmaps.Clipmap(2).scroll[0] == 1);

    // 음의 방향과 두 축이다.
    REQUIRE(bench.Frame(Vec3d(-TestPageSize, 0.0, 3.0 * TestPageSize)));
    REQUIRE(boxes(0).Size() == 2);
    CHECK(clipmaps.Clipmap(0).scroll[0] == TestPages - 1 && clipmaps.Clipmap(0).scroll[1] == 0 &&
          clipmaps.Clipmap(0).scroll[2] == 3);
    CHECK(Near(boxes(0)[0].center, Vec3d(-200.0 - TestExtent + 300.0, 0.0, 600.0)));
    CHECK(Near(boxes(0)[0].extent, Vec3d(300.0, TestExtent, TestExtent)));
    CHECK(Near(boxes(0)[1].center, Vec3d(-200.0, 0.0, 600.0 + TestExtent - 300.0)));
    CHECK(Near(boxes(0)[1].extent, Vec3d(TestExtent, TestExtent, 300.0)));

    // 한 바퀴를 넘으면 전체다.
    REQUIRE(bench.Frame(Vec3d(-TestPageSize + TestPages * TestPageSize, 0.0, 600.0)));
    CHECK(!clipmaps.Resets() && IsWhole(clipmaps, 0, GlobalDistanceFieldLayer::Full) &&
          IsWhole(clipmaps, 0, GlobalDistanceFieldLayer::Static));
    CHECK(boxes(1).Size() == 1 && !IsWhole(clipmaps, 1, GlobalDistanceFieldLayer::Full));

    bench.settings.partialUpdates = false;
    REQUIRE(bench.Frame(Vec3d()));
    REQUIRE(bench.Frame(Vec3d()));
    CHECK(IsWhole(clipmaps, 0, GlobalDistanceFieldLayer::Full) &&
          IsWhole(clipmaps, 2, GlobalDistanceFieldLayer::Static));

    // 유한하지 않거나 너무 먼 원점은 아무것도 갱신하지 않는다.
    const Vec3d before = clipmaps.Clipmap(0).center;
    REQUIRE(bench.Frame(Vec3d(platform::PlatformMath::QuietNaN<double>(), 0.0, 0.0)));
    CHECK(IsIdle(clipmaps, 0) && Near(clipmaps.Clipmap(0).center, before));
    REQUIRE(bench.Frame(Vec3d(0.0, 1.0e17, 0.0)));
    CHECK(IsIdle(clipmaps, 0) && !clipmaps.Resets());
}

// 같은 world page는 clipmap이 어디로 옮겨도 같은 표 자리에 있다.
TEST(GlobalDistanceFieldClipmaps_PagesKeepTheirSlots) {
    for (const Vec3d& start : {Vec3d(), Vec3d(1.0e9, -1.0e9, 12345.0)}) {
        Bench bench;
        REQUIRE(bench.Frame(start));
        const auto slotOf = [&](const Vec3d& world, uint32(&page)[3]) noexcept {
            const GlobalDistanceFieldClipmap& placed = bench.clipmaps.Clipmap(0);
            const Vec3d local =
                (world - placed.center + Vec3d::Splat(TestExtent)) / Vec3d::Splat(TestPageSize);
            page[0] = static_cast<uint32>(local.x);
            page[1] = static_cast<uint32>(local.y);
            page[2] = static_cast<uint32>(local.z);
            return GlobalDistanceFieldPageSlot(bench.clipmaps.Layout(), placed, page);
        };
        // 시작 자리의 중심 옆 page의 한가운데다.
        const Vec3d world = bench.clipmaps.Clipmap(0).center + Vec3d::Splat(0.5 * TestPageSize);
        uint32 page[3] = {};
        const uint32 slot = slotOf(world, page);
        CHECK(page[0] == TestPages / 2);
        for (const Vec3d& move :
             {Vec3d(5.0, 0.0, 0.0), Vec3d(-5.0, 3.0, 1.0), Vec3d(2.0, -4.0, -5.0)}) {
            REQUIRE(bench.Frame(start + move * TestPageSize));
            CHECK(slotOf(world, page) == slot);
        }
    }
}

// 바뀐 상자는 닿는 clipmap에서만, 영향 반경만큼 넓어져 나온다. Full은 Static의 것을 물려받는다.
TEST(GlobalDistanceFieldClipmaps_ChangedBounds) {
    Bench bench;
    GlobalDistanceFieldClipmaps& clipmaps = bench.clipmaps;
    // 자리가 없을 때의 변경은 버린다.
    GlobalDistanceFieldChanges changes;
    changes.all = true;
    clipmaps.AddChanges(changes);
    REQUIRE(bench.Frame(Vec3d()));

    const Box<double> fixed[] = {BoxAt(Vec3d(100.0, 0.0, 0.0), 50.0),
                                 BoxAt(Vec3d(2000.0, 0.0, 0.0), 50.0),
                                 BoxAt(Vec3d(1.0e6, 0.0, 0.0), 50.0)};
    const Box<double> moving[] = {BoxAt(Vec3d(0.0, 300.0, 0.0), 20.0)};
    changes = {};
    changes.staticBounds = fixed;
    changes.movingBounds = moving;
    clipmaps.AddChanges(changes);
    REQUIRE(bench.Frame(Vec3d()));
    const auto count = [&](uint32 clipmap, GlobalDistanceFieldLayer layer) noexcept {
        return clipmaps.Boxes(clipmap, layer).Size();
    };
    CHECK(count(0, GlobalDistanceFieldLayer::Static) == 1 &&
          count(0, GlobalDistanceFieldLayer::Full) == 2);
    CHECK(count(1, GlobalDistanceFieldLayer::Static) == 2 &&
          count(1, GlobalDistanceFieldLayer::Full) == 3);
    const GlobalDistanceFieldUpdateBox box = clipmaps.Boxes(0, GlobalDistanceFieldLayer::Static)[0];
    const double voxel = clipmaps.Layout().VoxelSize(0);
    const double influence = clipmaps.Layout().InfluenceRadius(0);
    CHECK(Near(box.center, Vec3d(100.0, 0.0, 0.0)));
    CHECK(box.extent.x >= 50.0 + influence && box.extent.x <= 50.0 + influence + 0.1 * voxel);
    CHECK(
        Near(clipmaps.Boxes(0, GlobalDistanceFieldLayer::Full)[1].center, Vec3d(0.0, 300.0, 0.0)));

    // 한 번 쓴 변경은 없어진다.
    REQUIRE(bench.Frame(Vec3d()));
    CHECK(IsIdle(clipmaps, 0) && IsIdle(clipmaps, 1) && IsIdle(clipmaps, 2));

    // 움직이는 것만 바뀌면 움직이지 않는 층은 그대로다.
    changes = {};
    changes.movingBounds = moving;
    clipmaps.AddChanges(changes);
    clipmaps.AddChanges(changes);
    REQUIRE(bench.Frame(Vec3d()));
    CHECK(count(0, GlobalDistanceFieldLayer::Static) == 0 &&
          count(0, GlobalDistanceFieldLayer::Full) == 2);

    // 고운 mip은 가까운 둘만 다시 합친다.
    changes = {};
    changes.refinedStaticBounds = Span<const Box<double>>(fixed, 1);
    changes.refinedMovingBounds = moving;
    clipmaps.AddChanges(changes);
    REQUIRE(bench.Frame(Vec3d()));
    CHECK(count(0, GlobalDistanceFieldLayer::Full) == 2 &&
          count(1, GlobalDistanceFieldLayer::Full) == 2 && IsIdle(clipmaps, 2));
    changes = {};
    changes.refinedAll = true;
    clipmaps.AddChanges(changes);
    REQUIRE(bench.Frame(Vec3d()));
    CHECK(IsWhole(clipmaps, 0, GlobalDistanceFieldLayer::Static) &&
          IsWhole(clipmaps, 1, GlobalDistanceFieldLayer::Full) && IsIdle(clipmaps, 2));
    changes = {};
    changes.all = true;
    clipmaps.AddChanges(changes);
    REQUIRE(bench.Frame(Vec3d()));
    CHECK(IsWhole(clipmaps, 2, GlobalDistanceFieldLayer::Static) && !clipmaps.Resets());

    // 너무 많으면 그 층 전체다.
    Array<Box<double>> many(bench.allocator);
    for (uint32 index = 0; index <= GlobalDistanceFieldMaxUpdateBoxes; ++index) {
        REQUIRE(many.TryPushBack(BoxAt(Vec3d(index * 0.5, 0.0, 0.0), 10.0)));
    }

    changes = {};
    changes.movingBounds = many.View();
    clipmaps.AddChanges(changes);
    REQUIRE(bench.Frame(Vec3d()));
    CHECK(count(0, GlobalDistanceFieldLayer::Static) == 0 &&
          IsWhole(clipmaps, 0, GlobalDistanceFieldLayer::Full));
    changes.movingBounds = many.View().Slice(0, GlobalDistanceFieldMaxUpdateBoxes);
    clipmaps.AddChanges(changes);
    REQUIRE(bench.Frame(Vec3d()));
    CHECK(count(0, GlobalDistanceFieldLayer::Full) == GlobalDistanceFieldMaxUpdateBoxes);
    // 두 층의 상자를 합쳐 넘쳐도 움직이지 않는 층은 부분이다.
    changes.staticBounds = Span<const Box<double>>(fixed, 1);
    clipmaps.AddChanges(changes);
    REQUIRE(bench.Frame(Vec3d()));
    CHECK(count(0, GlobalDistanceFieldLayer::Static) == 1 &&
          !IsWhole(clipmaps, 0, GlobalDistanceFieldLayer::Static) &&
          IsWhole(clipmaps, 0, GlobalDistanceFieldLayer::Full));
}

// 갱신 차례가 아닌 clipmap은 변경을 모아 둔다. 멈추면 모두 모아 둔다.
TEST(GlobalDistanceFieldClipmaps_PendingWaitsForTheTurn) {
    Bench bench;
    bench.settings.staggeredUpdates = true;
    bench.settings.updatesPerFrame = 1;
    GlobalDistanceFieldClipmaps& clipmaps = bench.clipmaps;
    // 0번 갱신은 모두 만든다. 1번은 clipmap 1, 2번은 0, 3번은 2의 차례다.
    REQUIRE(bench.Frame(Vec3d()));
    const Box<double> bounds[] = {BoxAt(Vec3d(), 10.0)};
    GlobalDistanceFieldChanges changes;
    changes.staticBounds = bounds;
    clipmaps.AddChanges(changes);
    REQUIRE(bench.Frame(Vec3d(1000.0, 0.0, 0.0)));
    CHECK(IsIdle(clipmaps, 0) && !IsIdle(clipmaps, 1) && IsIdle(clipmaps, 2));
    CHECK(Near(clipmaps.Clipmap(0).center, Vec3d()));
    REQUIRE(bench.Frame(Vec3d()));
    CHECK(clipmaps.Boxes(0, GlobalDistanceFieldLayer::Static).Size() == 1);
    REQUIRE(bench.Frame(Vec3d()));
    CHECK(clipmaps.Boxes(2, GlobalDistanceFieldLayer::Static).Size() == 1);

    bench.settings.freeze = true;
    clipmaps.AddChanges(changes);
    for (uint32 frame = 0; frame < 8; ++frame) {
        REQUIRE(bench.Frame(Vec3d(5000.0, 0.0, 0.0)));
        CHECK(IsIdle(clipmaps, 0) && IsIdle(clipmaps, 1) && IsIdle(clipmaps, 2));
    }

    bench.settings.freeze = false;
    bench.settings.staggeredUpdates = false;
    REQUIRE(bench.Frame(Vec3d()));
    CHECK(!IsIdle(clipmaps, 0) && !IsIdle(clipmaps, 1) && !IsIdle(clipmaps, 2));
}

// 넣는 객체의 최소 반지름이 바뀌면 전체를 다시 만든다.
TEST(GlobalDistanceFieldClipmaps_MinimumRadius) {
    Bench bench;
    GlobalDistanceFieldClipmaps& clipmaps = bench.clipmaps;
    REQUIRE(bench.Frame(Vec3d()));
    const double voxel = clipmaps.Layout().VoxelSize(0);
    CHECK(Near(clipmaps.Clipmap(0).minObjectRadius, 20.0));
    CHECK(Near(clipmaps.Clipmap(2).minObjectRadius, math::Max(20.0, 0.5 * 4.0 * voxel)));
    GlobalDistanceFieldView view = ViewAt(Vec3d());
    view.detail = 2.0;
    REQUIRE(clipmaps.Update(bench.settings, view));
    clipmaps.MarkBuilt();
    CHECK(!clipmaps.Resets() && IsWhole(clipmaps, 1, GlobalDistanceFieldLayer::Static));
    CHECK(Near(clipmaps.Clipmap(0).minObjectRadius, math::Max(10.0, 0.25 * voxel)));
    REQUIRE(clipmaps.Update(bench.settings, view));
    clipmaps.MarkBuilt();
    CHECK(IsIdle(clipmaps, 1));
}

// 빠른 카메라에서는 clipmap이 움직이는 쪽으로 밀리고, 멈추면 돌아온다.
TEST(GlobalDistanceFieldClipmaps_FastCamera) {
    Bench bench;
    bench.settings.fastCamera = true;
    GlobalDistanceFieldClipmaps& clipmaps = bench.clipmaps;
    GlobalDistanceFieldView view = ViewAt(Vec3d());
    view.deltaSeconds = 1.0 / 60.0;
    for (uint32 frame = 0; frame < 120; ++frame) {
        view.origin.x += 100.0;
        REQUIRE(clipmaps.Update(bench.settings, view));
        clipmaps.MarkBuilt();
        for (uint32 clipmap = 0; clipmap < clipmaps.ClipmapCount(); ++clipmap) {
            const double ahead = clipmaps.Clipmap(clipmap).center.x - view.origin.x;
            CHECK(ahead <= 0.75 * clipmaps.Layout().Extent(clipmap) +
                               0.5 * clipmaps.Layout().PageSize(clipmap) + 1.0e-6);
        }
    }

    CHECK(clipmaps.ClipmapCount() == 4);
    CHECK(clipmaps.Clipmap(0).center.x - view.origin.x > 0.5 * TestExtent);
    CHECK(Near(clipmaps.Clipmap(0).minObjectRadius,
               math::Max(200.0, 2.5 * clipmaps.Layout().VoxelSize(0))));

    view.deltaSeconds = 100.0;
    REQUIRE(clipmaps.Update(bench.settings, view));
    clipmaps.MarkBuilt();
    CHECK(math::Abs(clipmaps.Clipmap(0).center.x - view.origin.x) <= 0.5 * TestPageSize + 1.0e-6);

    // 이어지지 않는 이동은 밀지 않는다.
    view.deltaSeconds = 1.0 / 60.0;
    view.origin.x += 50000.0;
    view.cut = true;
    REQUIRE(clipmaps.Update(bench.settings, view));
    clipmaps.MarkBuilt();
    CHECK(math::Abs(clipmaps.Clipmap(0).center.x - view.origin.x) <= 0.5 * TestPageSize + 1.0e-6);
}

// ---- 부분 갱신이 전체 갱신과 같은가 ----

struct Object {
    Vec3d center;
    double extent = 0.0;
    bool moving = false;
    bool present = false;
    uint32 version = 0;
};

constexpr uint32 SimulatedObjects = 24;

// page 하나의 내용을 나타내는 값이다: 어느 world page인가와, 영향 반경 안의 객체와 그 자리다.
uint64 PageSignature(const GlobalDistanceFieldLayout& layout, uint32 clipmap, const Vec3d& center,
                     Span<const Object> objects, bool withMoving) noexcept {
    const double half = 0.5 * layout.PageSize(clipmap);
    const double influence = layout.InfluenceRadius(clipmap);
    const auto mix = [](uint64 value) noexcept {
        value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ull;
        return value ^ (value >> 27);
    };
    uint64 signature = 1;
    for (const double axis : {center.x, center.y, center.z}) {
        signature = mix(signature * 31 + static_cast<uint64>(static_cast<int64>(axis)));
    }

    for (uint32 index = 0; index < objects.Size(); ++index) {
        const Object& object = objects[index];
        if (!object.present || (object.moving && !withMoving)) {
            continue;
        }

        const Vec3d offset = object.center - center;
        const Vec3d gap(math::Max(math::Abs(offset.x) - half - object.extent, 0.0),
                        math::Max(math::Abs(offset.y) - half - object.extent, 0.0),
                        math::Max(math::Abs(offset.z) - half - object.extent, 0.0));
        if (gap.LengthSquared() < influence * influence) {
            signature += mix((uint64{index} + 1) * 0x9E3779B97F4A7C15ull + object.version);
        }
    }

    return signature;
}

struct Simulation {
    explicit Simulation(Allocator& allocator) noexcept
        : tables{Array<uint64>(allocator), Array<uint64>(allocator)} {
    }

    // 상자와 겹치는 page의 내용을 지금 장면으로 다시 쓴다(셰이더와 같은 겹침 판정).
    void Build(const GlobalDistanceFieldClipmaps& clipmaps, uint32 clipmap,
               Span<const Object> objects) noexcept {
        const GlobalDistanceFieldLayout& layout = clipmaps.Layout();
        for (uint32 layer = 0; layer < GlobalDistanceFieldLayerCount; ++layer) {
            const auto boxes =
                clipmaps.Boxes(clipmap, static_cast<GlobalDistanceFieldLayer>(layer));
            ForPages(clipmaps, clipmap, [&](usize entry, const Vec3d& center) noexcept {
                const double half = 0.5 * layout.PageSize(clipmap);
                for (const GlobalDistanceFieldUpdateBox& box : boxes) {
                    if (math::Abs(center.x - box.center.x) < box.extent.x + half &&
                        math::Abs(center.y - box.center.y) < box.extent.y + half &&
                        math::Abs(center.z - box.center.z) < box.extent.z + half) {
                        tables[layer][entry] =
                            PageSignature(layout, clipmap, center, objects, layer == 1);
                        break;
                    }
                }
            });
        }
    }

    // 내용이 처음부터 만든 것과 다른 page의 수다.
    uint32 Mismatches(const GlobalDistanceFieldClipmaps& clipmaps, uint32 clipmap,
                      Span<const Object> objects) const noexcept {
        uint32 count = 0;
        ForPages(clipmaps, clipmap, [&](usize entry, const Vec3d& center) noexcept {
            for (uint32 layer = 0; layer < GlobalDistanceFieldLayerCount; ++layer) {
                count += tables[layer][entry] == PageSignature(clipmaps.Layout(), clipmap, center,
                                                               objects, layer == 1)
                             ? 0u
                             : 1u;
            }
        });
        return count;
    }

    template <typename Visit>
    static void ForPages(const GlobalDistanceFieldClipmaps& clipmaps, uint32 clipmap,
                         const Visit& visit) noexcept {
        const GlobalDistanceFieldLayout& layout = clipmaps.Layout();
        const GlobalDistanceFieldClipmap& placed = clipmaps.Clipmap(clipmap);
        const double size = layout.PageSize(clipmap);
        const Vec3d corner = placed.center - Vec3d::Splat(layout.Extent(clipmap) - 0.5 * size);
        for (uint32 index = 0; index < layout.PagesPerClipmap(); ++index) {
            const uint32 page[3] = {index % layout.pagesPerAxis,
                                    index / layout.pagesPerAxis % layout.pagesPerAxis,
                                    index / layout.pagesPerAxis / layout.pagesPerAxis};
            visit(usize{clipmap} * layout.PagesPerClipmap() +
                      GlobalDistanceFieldPageSlot(layout, placed, page),
                  corner + Vec3d(page[0] * size, page[1] * size, page[2] * size));
        }
    }

    Array<uint64> tables[GlobalDistanceFieldLayerCount];
};

TEST(GlobalDistanceFieldClipmaps_PartialUpdatesCoverEveryChange) {
    Bench bench;
    bench.settings.resolution = 56;
    bench.settings.staggeredUpdates = true;
    bench.settings.updatesPerFrame = 2;
    GlobalDistanceFieldClipmaps& clipmaps = bench.clipmaps;
    LcgFractionStream random(20261224u);
    const auto unit = [&]() noexcept { return static_cast<double>(random.NextFraction()); };
    const auto place = [&](const Vec3d& around) noexcept {
        return around + Vec3d(unit() - 0.5, unit() - 0.5, unit() - 0.5) * 9000.0;
    };
    Vec3d origin(5.0e6, -3.0e6, 100.0);
    Object objects[SimulatedObjects];
    for (uint32 index = 0; index < SimulatedObjects; ++index) {
        objects[index].center = place(origin);
        objects[index].extent = 20.0 + 400.0 * unit();
        objects[index].moving = index % 3 == 0;
        objects[index].present = index % 2 == 0;
    }

    Simulation simulation(bench.allocator);
    Array<Box<double>> changed[GlobalDistanceFieldLayerCount] = {
        Array<Box<double>>(bench.allocator), Array<Box<double>>(bench.allocator)};
    uint32 partialBuilds = 0;
    for (uint32 frame = 0; frame < 160; ++frame) {
        changed[0].Clear();
        changed[1].Clear();
        for (Object& object : objects) {
            if (unit() > 0.08) {
                continue;
            }

            Array<Box<double>>& list = changed[object.moving ? 1 : 0];
            if (object.present) {
                REQUIRE(list.TryPushBack(BoxAt(object.center, object.extent)));
            }

            if (object.moving || !object.present) {
                object.center = place(origin);
                object.present = true;
                REQUIRE(list.TryPushBack(BoxAt(object.center, object.extent)));
            } else {
                object.present = false;
            }

            ++object.version;
        }

        GlobalDistanceFieldChanges changes;
        changes.staticBounds = changed[0].View();
        changes.movingBounds = changed[1].View();
        clipmaps.AddChanges(changes);
        origin = origin + Vec3d(unit() - 0.3, unit() - 0.5, unit() - 0.5) * 900.0;
        REQUIRE(bench.Frame(origin));
        if (clipmaps.Resets()) {
            for (Array<uint64>& table : simulation.tables) {
                REQUIRE(table.TryResize(usize{clipmaps.ClipmapCount()} *
                                        clipmaps.Layout().PagesPerClipmap()));
            }
        }

        for (uint32 clipmap = 0; clipmap < clipmaps.ClipmapCount(); ++clipmap) {
            if (frame != 0 && !IsGlobalDistanceFieldClipmapScheduled(
                                  clipmap, clipmaps.ClipmapCount(), frame % 128, 2)) {
                CHECK(IsIdle(clipmaps, clipmap));
                continue;
            }

            simulation.Build(clipmaps, clipmap, objects);
            CHECK(simulation.Mismatches(clipmaps, clipmap, objects) == 0);
            partialBuilds += !IsIdle(clipmaps, clipmap) &&
                                     !IsWhole(clipmaps, clipmap, GlobalDistanceFieldLayer::Full)
                                 ? 1u
                                 : 0u;
        }
    }

    // 대부분이 부분 갱신이어야 시험이 뜻이 있다.
    CHECK(partialBuilds > 100);
}

// 어느 할당이 실패해도 다음 갱신이 처음부터 만들거나, 그 clipmap 전체를 만든다.
TEST(GlobalDistanceFieldClipmaps_RecoversFromAllocationFailure) {
    const Box<double> bounds[] = {BoxAt(Vec3d(), 10.0), BoxAt(Vec3d(50.0, 0.0, 0.0), 10.0)};
    GlobalDistanceFieldChanges changes;
    changes.staticBounds = bounds;
    for (uint32 attempt = 1; attempt <= 12; ++attempt) {
        SystemAllocator system;
        test::NFailAllocator allocator(system);
        allocator.FailOnAttempt(attempt);
        GlobalDistanceFieldClipmaps clipmaps(allocator);
        const GlobalDistanceFieldSettings settings = TestSettings();
        bool failed = false;
        for (uint32 frame = 0; frame < 3; ++frame) {
            clipmaps.AddChanges(changes);
            const auto updated = clipmaps.Update(settings, ViewAt(Vec3d(frame * 400.0, 0.0, 0.0)));
            if (!updated) {
                failed = true;
                CHECK(updated.Error() == ErrorCode::OutOfMemory && !clipmaps.IsValid());
            } else {
                clipmaps.MarkBuilt();
                CHECK(clipmaps.Resets() == (failed || frame == 0));
                failed = false;
                CHECK(!clipmaps.Boxes(0, GlobalDistanceFieldLayer::Full).IsEmpty());
            }
        }

        allocator.DisableFailure();
        REQUIRE(clipmaps.Update(settings, ViewAt(Vec3d())));
        CHECK(clipmaps.IsValid());
    }
}

} // namespace global_distance_field_clipmaps_tests_file

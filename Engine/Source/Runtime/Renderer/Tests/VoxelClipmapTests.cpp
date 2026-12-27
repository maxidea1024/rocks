#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/VoxelClipmap.h>
#include <Renderer/VoxelPageCounts.h>
#include <TestSupport/Test.h>

// VoxelConeTracing clipmap 페이지 상태와 갱신 순서 시험이다(Docs/Design/Renderer 36.2절 VC1·36.6c절
// BW5c·36.7.3절 VC8c): 점유와 scroll, 먼 단계부터 채우기, 기다린 시간 순서, 비어 있는 페이지,
// 비용과 재는 페이지 수 상한, brick 빼앗기, 두 층, 페이지 표, 페이지마다의 행 목록, 창 페이지다.
using namespace rocks;

namespace voxel_clipmap_tests_file {

namespace {

// 재는 페이지 수를 막지 않는 값이다.
constexpr uint32 NoProbeLimit = 1u << 20;

// 단계 둘, 페이지 4³, voxel 10 cm(페이지 160 cm·320 cm), pool 128(brick 512)이다.
render::VoxelConeTracingSettings SmallSettings() noexcept {
    render::VoxelConeTracingSettings settings;
    settings.levels = 2;
    settings.pagesPerAxis = 4;
    settings.minVoxelSize = 10.0f;
    return settings;
}

render::VoxelOccupant Occupant(uint32 row, const Vec3d& min, const Vec3d& max,
                               render::VoxelLayer layer = render::VoxelLayer::Static) noexcept {
    return render::VoxelOccupant{render::VoxelBounds{min, max}, row, layer};
}

// 페이지 (0, 0, 0) 안의 작은 상자다(두 단계 모두 페이지 하나).
render::VoxelOccupant SmallBox(uint32 row = 0,
                               render::VoxelLayer layer = render::VoxelLayer::Static) noexcept {
    return Occupant(row, Vec3d(10.0, 10.0, 10.0), Vec3d(20.0, 20.0, 20.0), layer);
}

// 단계 0 페이지 (1, 0, 0) 안, 단계 1 페이지 (0, 0, 0) 안의 상자다.
render::VoxelOccupant NextBox(uint32 row = 1) noexcept {
    return Occupant(row, Vec3d(300.0, 10.0, 10.0), Vec3d(310.0, 20.0, 20.0));
}

// 페이지 비용을 재지 않고(모두 1) 페이지 수만으로 고른다.
bool Take(render::VoxelClipmap& clipmap, uint32 pages,
          Array<render::VoxelPageUpdate>& out) noexcept {
    render::VoxelUpdateBudget budget;
    budget.pages = pages;
    budget.probes = NoProbeLimit;
    return clipmap.TakeUpdates(budget, nullptr, nullptr, out).IsOk();
}

// 단계마다 정한 비용을 돌려준다.
struct LevelCosts {
    uint64 costs[2] = {1, 1};
    uint32 calls = 0;
};

uint64 MeasureLevel(void* user, const render::VoxelPageUpdate& page) noexcept {
    LevelCosts& costs = *static_cast<LevelCosts*>(user);
    ++costs.calls;
    return costs.costs[page.level];
}

bool Is(const render::VoxelPageUpdate& update, uint32 level, const IntVec3& page) noexcept {
    return update.level == level && update.page == page;
}

} // namespace

constexpr render::VoxelLayer Static = render::VoxelLayer::Static;
constexpr render::VoxelLayer Dynamic = render::VoxelLayer::Dynamic;

// 창 페이지(지형 — 45.2.12절)는 상자 없이 정적 층만 점유하고 행 목록은 비어 있다. scroll해도 world
// 페이지를 따라가고, 빼면 점유와 brick이 사라진다. 크기가 다르면 없는 것으로 본다.
TEST(VoxelClipmap_WindowPagesOccupyStaticLayer) {
    SystemAllocator allocator;
    render::VoxelClipmap clipmap(allocator);
    REQUIRE(clipmap.Configure(SmallSettings()));
    // 단계 0 창은 페이지 −2부터라 (0, 0, 0)의 자리는 (2 × 4 + 2) × 4 + 2다.
    uint8 pages[128] = {};
    pages[42] = 1;
    REQUIRE(clipmap.Update(Vec3d(0.0, 0.0, 0.0), {}, pages));
    CHECK(clipmap.IsOccupied(Static, 0, IntVec3(0, 0, 0)) &&
          clipmap.IsDirty(Static, 0, IntVec3(0, 0, 0)));
    CHECK(!clipmap.IsOccupied(Dynamic, 0, IntVec3(0, 0, 0)) &&
          !clipmap.IsOccupied(Static, 1, IntVec3(0, 0, 0)) &&
          !clipmap.IsOccupied(Static, 0, IntVec3(1, 0, 0)));

    Array<render::VoxelPageUpdate> updates(allocator);
    REQUIRE(Take(clipmap, 8, updates));
    REQUIRE(updates.Size() == 1);
    CHECK(Is(updates[0], 0, IntVec3(0, 0, 0)) && clipmap.InWindowPages(updates[0]));
    render::VoxelPageUpdate dynamicPage = updates[0];
    dynamicPage.layer = Dynamic;
    CHECK(!clipmap.InWindowPages(dynamicPage));
    uint32 rows = 0;
    clipmap.EachRow(updates[0], [&](uint32) noexcept { ++rows; });
    CHECK(rows == 0);

    // x로 한 페이지 옮긴 창에서는 같은 world 페이지의 자리가 하나 앞이다: 다시 만들지 않는다.
    pages[42] = 0;
    pages[41] = 1;
    REQUIRE(clipmap.Update(Vec3d(170.0, 0.0, 0.0), {}, pages));
    CHECK(clipmap.IsOccupied(Static, 0, IntVec3(0, 0, 0)) &&
          !clipmap.IsDirty(Static, 0, IntVec3(0, 0, 0)));

    REQUIRE(clipmap.Update(Vec3d(170.0, 0.0, 0.0), {}, Span<const uint8>(pages, 64)));
    CHECK(!clipmap.IsOccupied(Static, 0, IntVec3(0, 0, 0)) && clipmap.FreeBrickCount() == 512);
}

// 인스턴스 묶음(55.5절)은 층마다 페이지의 수로 점유하고, 표시(MarkPages)는 점유 페이지만 dirty로
// 둔다. 다른 까닭으로 점유한 페이지는 묶음이 나가도 남는다.
TEST(VoxelClipmap_GroupCountsOccupyTheirLayer) {
    SystemAllocator allocator;
    const render::VoxelConeTracingSettings settings = SmallSettings();
    render::VoxelClipmap clipmap(allocator);
    render::VoxelPageCounts counts(allocator);
    REQUIRE(clipmap.Configure(settings) && counts.Configure(settings));
    const double page = render::VoxelPageSizeOfLevel(settings, 0);
    const auto cell = [&](double x) noexcept {
        return render::VoxelBounds{Vec3d(x * page + 1.0, 1.0, 1.0),
                                   Vec3d(x * page + 2.0, 2.0, 2.0)};
    };
    const Vec3d camera(1.0, 1.0, 1.0);
    const IntVec3 first(0, 0, 0);
    const IntVec3 second(1, 0, 0);
    counts.MoveWindow(camera);
    REQUIRE(counts.NeedsRefill());
    // Refill을 기다리는 동안 Add는 표시만 남긴다.
    counts.Add(cell(0.0));
    counts.Add(cell(1.0));
    counts.Refill(cell(0.0));
    counts.Refill(cell(1.0));
    counts.FinishRefill();
    REQUIRE(clipmap.Update(camera, {}, {}, {}, counts.Counts()));
    clipmap.MarkPages(Dynamic, counts.Marks());
    CHECK(clipmap.IsOccupied(Dynamic, 0, first) && clipmap.IsOccupied(Dynamic, 0, second));
    CHECK(clipmap.IsOccupied(Dynamic, 1, first));
    CHECK(!clipmap.IsOccupied(Dynamic, 0, IntVec3(0, 1, 0)) &&
          !clipmap.IsOccupied(Static, 0, first));
    Array<render::VoxelPageUpdate> updates(allocator);
    REQUIRE(Take(clipmap, 8, updates) && updates.Size() == 3);
    for (const render::VoxelPageUpdate& update : updates) {
        CHECK(update.layer == Dynamic && clipmap.InGroupPages(update));
        render::VoxelPageUpdate still = update;
        still.layer = Static;
        CHECK(!clipmap.InGroupPages(still));
    }

    // 같은 페이지에 상자 하나가 더 들어왔다 나가면 그 페이지만 다시 만든다. 재질만 바뀐 페이지도
    // 다시 만든다.
    counts.MoveWindow(camera);
    CHECK(!counts.NeedsRefill());
    counts.Add(cell(0.25));
    counts.Remove(cell(0.25));
    REQUIRE(clipmap.Update(camera, {}, {}, {}, counts.Counts()));
    clipmap.MarkPages(Dynamic, counts.Marks());
    CHECK(clipmap.IsDirty(Dynamic, 0, first) && !clipmap.IsDirty(Dynamic, 0, second));
    CHECK(clipmap.IsDirty(Dynamic, 1, first));
    REQUIRE(Take(clipmap, 8, updates) && updates.Size() == 2);
    counts.MoveWindow(camera);
    counts.MarkStale(cell(1.0));
    REQUIRE(clipmap.Update(camera, {}, {}, {}, counts.Counts()));
    // 크기가 다른 표시는 없는 것으로 본다.
    clipmap.MarkPages(Dynamic, counts.Marks().Slice(0, 3));
    CHECK(!clipmap.IsDirty(Dynamic, 0, second));
    clipmap.MarkPages(Dynamic, counts.Marks());
    CHECK(!clipmap.IsDirty(Dynamic, 0, first) && clipmap.IsDirty(Dynamic, 0, second));
    REQUIRE(Take(clipmap, 8, updates) && updates.Size() == 2);

    // 묶음이 나가도 낱개 행이 있는 페이지는 남는다. 비점유 페이지는 표시해도 고르지 않는다.
    counts.MoveWindow(camera);
    counts.Remove(cell(0.0));
    counts.Remove(cell(1.0));
    const render::VoxelOccupant box = SmallBox(4, Dynamic);
    REQUIRE(clipmap.Update(camera, Span<const render::VoxelOccupant>(&box, 1), {}, {},
                           counts.Counts()));
    clipmap.MarkPages(Dynamic, counts.Marks());
    CHECK(clipmap.IsOccupied(Dynamic, 0, first) && !clipmap.IsOccupied(Dynamic, 0, second));
    REQUIRE(Take(clipmap, 8, updates));
    REQUIRE(updates.Size() == 2);
    for (const render::VoxelPageUpdate& update : updates) {
        CHECK(update.page == first && !clipmap.InGroupPages(update));
    }
}

// 점유 상자와 겹친 창 안 페이지만 점유·dirty다. 아직 만들지 않은 페이지는 먼 단계부터, 같은 단계는
// 가까운 페이지부터 만든다. 만든 페이지는 dirty로 둘 때만 다시 나오고 brick을 이어 쓴다.
TEST(VoxelClipmap_FillsCoarseLevelsFirst) {
    SystemAllocator allocator;
    render::VoxelClipmap clipmap(allocator);
    REQUIRE(clipmap.Configure(SmallSettings()));
    CHECK(clipmap.FreeBrickCount() == 512);
    // 카메라 (0, 0, 0): 단계 0 창은 페이지 −2..1(−320..320 cm), 단계 1은 −2..1(−640..640 cm).
    const render::VoxelOccupant occupants[] = {SmallBox(), NextBox()};
    REQUIRE(clipmap.Update(Vec3d(0.0, 0.0, 0.0), occupants));
    CHECK(clipmap.WindowOrigin(0) == IntVec3(-2, -2, -2));
    CHECK(clipmap.IsOccupied(Static, 0, IntVec3(0, 0, 0)) &&
          clipmap.IsDirty(Static, 0, IntVec3(0, 0, 0)) &&
          !clipmap.IsBuilt(Static, 0, IntVec3(0, 0, 0)));
    CHECK(clipmap.IsOccupied(Static, 0, IntVec3(1, 0, 0)));
    CHECK(!clipmap.IsOccupied(Static, 0, IntVec3(-1, 0, 0)));
    CHECK(!clipmap.IsOccupied(Dynamic, 0, IntVec3(0, 0, 0)));
    CHECK(clipmap.IsOccupied(Static, 1, IntVec3(0, 0, 0)));

    Array<render::VoxelPageUpdate> updates(allocator);
    REQUIRE(Take(clipmap, 2, updates));
    REQUIRE(updates.Size() == 2);
    CHECK(Is(updates[0], 1, IntVec3(0, 0, 0)) && updates[0].brick == 0);
    CHECK(Is(updates[1], 0, IntVec3(0, 0, 0)) && updates[1].brick == 1);
    CHECK(!clipmap.IsDirty(Static, 0, IntVec3(0, 0, 0)) &&
          clipmap.IsBuilt(Static, 0, IntVec3(0, 0, 0)));
    REQUIRE(Take(clipmap, 8, updates));
    REQUIRE(updates.Size() == 1);
    CHECK(Is(updates[0], 0, IntVec3(1, 0, 0)) && updates[0].brick == 2);
    REQUIRE(Take(clipmap, 8, updates));
    CHECK(updates.IsEmpty() && clipmap.FreeBrickCount() == 509);

    // 다시 같은 입력이면 아무것도 dirty가 아니고, MarkDirty는 그 단계의 점유 페이지만 dirty로 둔다.
    REQUIRE(clipmap.Update(Vec3d(0.0, 0.0, 0.0), occupants));
    CHECK(clipmap.ChangedLevels() == 0u);
    REQUIRE(Take(clipmap, 8, updates));
    CHECK(updates.IsEmpty());
    clipmap.MarkDirty(Static, 0, Vec3d(-100.0, 0.0, 0.0), Vec3d(30.0, 30.0, 30.0));
    CHECK(clipmap.IsDirty(Static, 0, IntVec3(0, 0, 0)) &&
          !clipmap.IsDirty(Static, 0, IntVec3(-1, 0, 0)) &&
          !clipmap.IsDirty(Static, 1, IntVec3(0, 0, 0)));
    REQUIRE(Take(clipmap, 8, updates));
    REQUIRE(updates.Size() == 1);
    CHECK(Is(updates[0], 0, IntVec3(0, 0, 0)) && updates[0].brick == 1);

    // 점유가 풀린 페이지는 brick을 돌려준다.
    REQUIRE(clipmap.Update(Vec3d(0.0, 0.0, 0.0), Span<const render::VoxelOccupant>(occupants, 1)));
    CHECK(clipmap.ChangedLevels() == 1u);
    CHECK(!clipmap.IsOccupied(Static, 0, IntVec3(1, 0, 0)) &&
          clipmap.BrickOf(Static, 0, IntVec3(1, 0, 0)) == render::VoxelNoBrick);
    CHECK(clipmap.FreeBrickCount() == 510);

    // 창 밖·비점유 페이지는 dirty로 둘 수 없다.
    clipmap.MarkPageDirty(render::VoxelPageUpdate{0, IntVec3(-1, 0, 0), 0, Static});
    clipmap.MarkPageDirty(render::VoxelPageUpdate{0, IntVec3(50, 0, 0), 0, Static});
    clipmap.MarkPageDirty(render::VoxelPageUpdate{0, IntVec3(0, 0, 0), 0, Dynamic});
    REQUIRE(Take(clipmap, 8, updates));
    CHECK(updates.IsEmpty());

    render::VoxelConeTracingSettings bad = SmallSettings();
    bad.levels = 0;
    CHECK(clipmap.Configure(bad).Error() == ErrorCode::InvalidArgument);
}

// 카메라가 페이지 넘게 움직이면 창을 떠난 페이지는 brick을 돌려주고 새로 들어온 점유 페이지만 아직
// 만들지 않은 페이지다(남은 페이지는 brick을 이어 쓴다).
TEST(VoxelClipmap_Scrolls) {
    SystemAllocator allocator;
    render::VoxelClipmap clipmap(allocator);
    REQUIRE(clipmap.Configure(SmallSettings()));
    const render::VoxelOccupant occupants[] = {
        Occupant(0, Vec3d(-310.0, 10.0, 10.0), Vec3d(310.0, 20.0, 20.0))};
    REQUIRE(clipmap.Update(Vec3d(0.0, 0.0, 0.0), occupants));
    Array<render::VoxelPageUpdate> updates(allocator);
    REQUIRE(Take(clipmap, 64, updates));
    const uint32 kept = clipmap.BrickOf(Static, 0, IntVec3(0, 0, 0));
    REQUIRE(kept != render::VoxelNoBrick);
    REQUIRE(clipmap.BrickOf(Static, 0, IntVec3(-2, 0, 0)) != render::VoxelNoBrick);

    // +x로 페이지 하나(160 cm): 단계 0 창은 −1..2라 페이지 −2가 떠나고 2가 들어온다.
    const render::VoxelOccupant wider[] = {
        Occupant(0, Vec3d(-310.0, 10.0, 10.0), Vec3d(400.0, 20.0, 20.0))};
    REQUIRE(clipmap.Update(Vec3d(160.0, 0.0, 0.0), wider));
    // 단계 0은 창이 움직였고 단계 1은 빈 페이지 1이 점유돼 "아직 만들지 않음"이 됐다.
    CHECK(clipmap.ChangedLevels() == 3u);
    CHECK(clipmap.WindowOrigin(0) == IntVec3(-1, -2, -2));
    CHECK(clipmap.BrickOf(Static, 0, IntVec3(-2, 0, 0)) == render::VoxelNoBrick);
    CHECK(clipmap.BrickOf(Static, 0, IntVec3(0, 0, 0)) == kept &&
          !clipmap.IsDirty(Static, 0, IntVec3(0, 0, 0)));
    CHECK(clipmap.IsOccupied(Static, 0, IntVec3(2, 0, 0)) &&
          !clipmap.IsBuilt(Static, 0, IntVec3(2, 0, 0)));
    REQUIRE(Take(clipmap, 64, updates));
    // 단계 0의 페이지 2와 단계 1의 페이지 1(320 cm 너머)만 새로 만든다.
    REQUIRE(updates.Size() == 2);
    CHECK(Is(updates[0], 1, IntVec3(1, 0, 0)) && Is(updates[1], 0, IntVec3(2, 0, 0)));
}

// 만든 페이지는 기다린 시간이 쌓여 순서가 올라간다: 가까운 페이지가 프레임마다 바뀌어도 먼 페이지가
// 굶지 않는다.
TEST(VoxelClipmap_WaitingPagesAreNotStarved) {
    SystemAllocator allocator;
    render::VoxelClipmap clipmap(allocator);
    REQUIRE(clipmap.Configure(SmallSettings()));
    const render::VoxelOccupant occupants[] = {SmallBox(), NextBox()};
    const Vec3d camera(0.0, 0.0, 0.0);
    REQUIRE(clipmap.Update(camera, occupants));
    Array<render::VoxelPageUpdate> updates(allocator);
    REQUIRE(Take(clipmap, 8, updates));
    REQUIRE(updates.Size() == 3);
    const render::VoxelPageUpdate near{0, IntVec3(0, 0, 0), 0, Static};
    const render::VoxelPageUpdate far{0, IntVec3(1, 0, 0), 0, Static};
    clipmap.MarkPageDirty(far);
    uint32 frames = 0;
    bool taken = false;
    for (; frames < 8 && !taken; ++frames) {
        REQUIRE(clipmap.Update(camera, occupants));
        clipmap.MarkPageDirty(near);
        REQUIRE(Take(clipmap, 1, updates));
        REQUIRE(updates.Size() == 1);
        taken = updates[0].page == far.page;
        CHECK(taken || updates[0].page == near.page);
    }

    // 첫 프레임은 가까운 페이지가, 몇 프레임 뒤에는 먼 페이지가 먼저다.
    CHECK(taken && frames > 1 && frames <= 4);
}

// 아직 만들지 않은 페이지가 많아도 예산의 절반은 만든 페이지의 갱신에 남는다.
TEST(VoxelClipmap_UnbuiltPagesLeaveHalfTheBudget) {
    SystemAllocator allocator;
    render::VoxelClipmap clipmap(allocator);
    REQUIRE(clipmap.Configure(SmallSettings()));
    const render::VoxelOccupant small[] = {SmallBox()};
    const Vec3d camera(0.0, 0.0, 0.0);
    REQUIRE(clipmap.Update(camera, small));
    Array<render::VoxelPageUpdate> updates(allocator);
    REQUIRE(Take(clipmap, 8, updates));
    REQUIRE(updates.Size() == 2);
    // 창 전체를 덮는 상자가 새로 생겨 나머지 126 페이지가 아직 만들지 않은 상태다.
    const render::VoxelOccupant wide[] = {
        SmallBox(), Occupant(1, Vec3d(-1000.0, -1000.0, -1000.0), Vec3d(1000.0, 1000.0, 1000.0))};
    REQUIRE(clipmap.Update(camera, wide));
    clipmap.MarkPageDirty(render::VoxelPageUpdate{0, IntVec3(0, 0, 0), 0, Static});
    REQUIRE(Take(clipmap, 2, updates));
    REQUIRE(updates.Size() == 2);
    CHECK(updates[0].level == 1 && Is(updates[1], 0, IntVec3(0, 0, 0)));
}

// 겹치는 표면이 없는 페이지는 brick도 페이지 예산도 쓰지 않고 "비어 있음"이 된다. 표면이 생기면
// 다시 만든다.
TEST(VoxelClipmap_EmptyPagesCostNoBudget) {
    SystemAllocator allocator;
    render::VoxelClipmap clipmap(allocator);
    REQUIRE(clipmap.Configure(SmallSettings()));
    const render::VoxelOccupant occupants[] = {SmallBox(), NextBox()};
    const Vec3d camera(0.0, 0.0, 0.0);
    REQUIRE(clipmap.Update(camera, occupants));
    LevelCosts costs;
    costs.costs[1] = 0;
    render::VoxelUpdateBudget budget;
    budget.pages = 1;
    Array<render::VoxelPageUpdate> updates(allocator);
    REQUIRE(clipmap.TakeUpdates(budget, &MeasureLevel, &costs, updates));
    REQUIRE(updates.Size() == 1);
    CHECK(Is(updates[0], 0, IntVec3(0, 0, 0)));
    const IntVec3 empty(0, 0, 0);
    CHECK(clipmap.IsBuilt(Static, 1, empty) && !clipmap.IsDirty(Static, 1, empty) &&
          clipmap.BrickOf(Static, 1, empty) == render::VoxelNoBrick);
    CHECK(clipmap.BrickOverflow() == 0 && clipmap.FreeBrickCount() == 511);

    // brick이 없던 페이지도 "아직 만들지 않음"에서 "비어 있음"이 되면 광선이 읽는 값이 바뀐다.
    CHECK((clipmap.ChangedLevels() & 2u) != 0);
    REQUIRE(clipmap.Update(camera, occupants));
    CHECK(clipmap.ChangedLevels() == 0);

    costs.costs[1] = 1;
    REQUIRE(clipmap.Update(camera, occupants));
    clipmap.MarkPageDirty(render::VoxelPageUpdate{1, empty, 0, Static});
    budget.pages = 8;
    REQUIRE(clipmap.TakeUpdates(budget, &MeasureLevel, &costs, updates));
    CHECK(updates.Size() == 2 && clipmap.BrickOf(Static, 1, empty) != render::VoxelNoBrick);

    // 표면이 사라지면 brick을 돌려준다.
    costs.costs[1] = 0;
    clipmap.MarkPageDirty(render::VoxelPageUpdate{1, empty, 0, Static});
    REQUIRE(clipmap.TakeUpdates(budget, &MeasureLevel, &costs, updates));
    CHECK(updates.IsEmpty() && clipmap.BrickOf(Static, 1, empty) == render::VoxelNoBrick &&
          clipmap.FreeBrickCount() == 510 && (clipmap.ChangedLevels() & 2u) != 0);
}

// 비용 상한을 넘는 페이지는 다음 프레임으로 미루되 첫 페이지는 상한보다 커도 만든다. 재는 페이지
// 수도 상한을 지킨다.
TEST(VoxelClipmap_CostAndProbeLimits) {
    SystemAllocator allocator;
    render::VoxelClipmap clipmap(allocator);
    REQUIRE(clipmap.Configure(SmallSettings()));
    const render::VoxelOccupant occupants[] = {SmallBox(), NextBox()};
    const Vec3d camera(0.0, 0.0, 0.0);
    REQUIRE(clipmap.Update(camera, occupants));
    LevelCosts costs;
    costs.costs[0] = 6;
    costs.costs[1] = 100;
    render::VoxelUpdateBudget budget;
    budget.pages = 8;
    budget.cost = 10;
    Array<render::VoxelPageUpdate> updates(allocator);
    REQUIRE(clipmap.TakeUpdates(budget, &MeasureLevel, &costs, updates));
    REQUIRE(updates.Size() == 1);
    CHECK(updates[0].level == 1 && clipmap.FreeBrickCount() == 511);
    CHECK(!clipmap.IsBuilt(Static, 0, IntVec3(0, 0, 0)) && clipmap.BrickOverflow() == 0);
    REQUIRE(clipmap.Update(camera, occupants));
    REQUIRE(clipmap.TakeUpdates(budget, &MeasureLevel, &costs, updates));
    REQUIRE(updates.Size() == 1);
    CHECK(Is(updates[0], 0, IntVec3(0, 0, 0)));

    // 단계 1 창 전체(64 페이지)가 비어 있어도 한 프레임에 probes까지만 잰다.
    render::VoxelClipmap empty(allocator);
    REQUIRE(empty.Configure(SmallSettings()));
    const render::VoxelOccupant wide[] = {
        Occupant(0, Vec3d(-1000.0, -1000.0, -1000.0), Vec3d(1000.0, 1000.0, 1000.0))};
    REQUIRE(empty.Update(camera, wide));
    LevelCosts none;
    none.costs[0] = none.costs[1] = 0;
    budget.probes = 10;
    REQUIRE(empty.TakeUpdates(budget, &MeasureLevel, &none, updates));
    CHECK(updates.IsEmpty() && none.calls == 10);
}

// brick이 모자라면 가까운 페이지까지만 만들고 나머지는 남는다. 순위가 낮은 페이지끼리 brick을
// 주고받지 않으므로 다음 프레임에도 그대로다.
TEST(VoxelClipmap_BrickOverflowStaysStable) {
    SystemAllocator allocator;
    render::VoxelConeTracingSettings settings = SmallSettings();
    settings.pagesPerAxis = 32;
    settings.levels = 1;
    render::VoxelClipmap clipmap(allocator);
    REQUIRE(clipmap.Configure(settings));
    // 페이지 32 × 32 × 1 = 1024개를 덮는 판이다(brick 512개보다 많다).
    const render::VoxelOccupant occupants[] = {
        Occupant(0, Vec3d(-2560.0, -2560.0, 0.0), Vec3d(2559.0, 2559.0, 10.0))};
    const Vec3d camera(0.0, 0.0, 0.0);
    REQUIRE(clipmap.Update(camera, occupants));
    Array<render::VoxelPageUpdate> updates(allocator);
    REQUIRE(Take(clipmap, 2000, updates));
    CHECK(updates.Size() == 512 && clipmap.FreeBrickCount() == 0);
    CHECK(clipmap.BrickOverflow() == 512);
    REQUIRE(clipmap.Update(camera, occupants));
    REQUIRE(Take(clipmap, 2000, updates));
    CHECK(updates.IsEmpty() && clipmap.ChangedLevels() == 0u);
}

// brick이 모두 나갔을 때 더 넓은 단계의 새 페이지는 가장 세밀한 단계의 가장 먼 페이지에서 brick을
// 빼앗는다. 빼앗긴 페이지는 아직 만들지 않은 페이지가 되어 넓은 단계로 읽힌다.
TEST(VoxelClipmap_CoarsePagesStealFineBricks) {
    SystemAllocator allocator;
    render::VoxelConeTracingSettings settings = SmallSettings();
    settings.pagesPerAxis = 16;
    render::VoxelClipmap clipmap(allocator);
    REQUIRE(clipmap.Configure(settings));
    // 단계 0 창(−1280..1280 cm)의 판 세 겹(768 페이지)이라 brick 512개가 모자란다.
    const render::VoxelOccupant plate =
        Occupant(0, Vec3d(-1270.0, -1270.0, 10.0), Vec3d(1270.0, 1270.0, 470.0));
    const Vec3d camera(0.0, 0.0, 0.0);
    REQUIRE(clipmap.Update(camera, Span<const render::VoxelOccupant>(&plate, 1)));
    Array<render::VoxelPageUpdate> updates(allocator);
    REQUIRE(Take(clipmap, 2000, updates));
    REQUIRE(updates.Size() == 512 && clipmap.FreeBrickCount() == 0);

    // 단계 0 창 밖, 단계 1 창 안의 상자가 생긴다.
    const render::VoxelOccupant occupants[] = {
        plate, Occupant(1, Vec3d(2000.0, 10.0, 10.0), Vec3d(2010.0, 20.0, 20.0))};
    REQUIRE(clipmap.Update(camera, occupants));
    // 단계 1의 빈 페이지가 "아직 만들지 않음"이 됐다.
    CHECK(clipmap.ChangedLevels() == 2u);
    const auto countBuilt = [&](uint32 level) noexcept {
        uint32 built = 0;
        for (int32 z = -8; z < 8; ++z) {
            for (int32 y = -8; y < 8; ++y) {
                for (int32 x = -8; x < 8; ++x) {
                    built +=
                        clipmap.BrickOf(Static, level, IntVec3(x, y, z)) != render::VoxelNoBrick
                            ? 1u
                            : 0u;
                }
            }
        }

        return built;
    };
    const uint32 fine = countBuilt(0);
    REQUIRE(Take(clipmap, 8, updates));
    REQUIRE(updates.Size() == 1);
    CHECK(Is(updates[0], 1, IntVec3(6, 0, 0)));
    CHECK(countBuilt(0) == fine - 1 && clipmap.ChangedLevels() == 3u);
    // 다음 프레임에 되빼앗지 않는다.
    REQUIRE(clipmap.Update(camera, occupants));
    REQUIRE(Take(clipmap, 8, updates));
    CHECK(updates.IsEmpty() && countBuilt(0) == fine - 1);
}

// 두 층은 brick pool 하나를 나눠 쓰고 서로를 dirty로 만들지 않는다. 페이지 표는 두 층 brick과 아직
// 만들지 않음을 한 칸에 담는다.
TEST(VoxelClipmap_LayersShareThePool) {
    SystemAllocator allocator;
    render::VoxelClipmap clipmap(allocator);
    REQUIRE(clipmap.Configure(SmallSettings()));
    const render::VoxelOccupant occupants[] = {SmallBox(0, Static), SmallBox(1, Dynamic)};
    const Vec3d camera(0.0, 0.0, 0.0);
    REQUIRE(clipmap.Update(camera, occupants));
    const IntVec3 page(0, 0, 0);
    Array<render::VoxelPageUpdate> updates(allocator);
    REQUIRE(Take(clipmap, 1, updates));
    REQUIRE(updates.Size() == 1);
    CHECK(Is(updates[0], 1, page) && updates[0].layer == Static && updates[0].brick == 0);

    Array<uint32> table(allocator);
    CHECK(clipmap.PageTableTexelCount() == 2 * 64);
    REQUIRE(table.TryResize(clipmap.PageTableTexelCount()));
    REQUIRE(clipmap.FillPageTable(table.View()));
    CHECK(!clipmap.FillPageTable(Span<uint32>(table.Data(), 3)));
    // 페이지 (0, 0, 0)은 칸 0이다(toroidal — 0 mod 4). 단계 1은 정적 brick만 있고 동적 층은
    // 아직이다.
    CHECK(render::VoxelEntryUnbuilt(table[0]) && render::VoxelEntryUnbuilt(table[64]));
    CHECK(render::VoxelStaticBrickOf(table[64]) == 0u &&
          render::VoxelDynamicBrickOf(table[64]) == render::VoxelNoBrick);
    uint32 used = 0;
    for (const uint32 texel : table) {
        used += texel != render::VoxelNoBrick ? 1u : 0u;
    }

    CHECK(used == 2);

    REQUIRE(Take(clipmap, 8, updates));
    REQUIRE(updates.Size() == 3 && clipmap.FreeBrickCount() == 508);
    REQUIRE(clipmap.FillPageTable(table.View()));
    CHECK(!render::VoxelEntryUnbuilt(table[0]) &&
          render::VoxelStaticBrickOf(table[0]) == clipmap.BrickOf(Static, 0, page) &&
          render::VoxelDynamicBrickOf(table[0]) == clipmap.BrickOf(Dynamic, 0, page) &&
          clipmap.BrickOf(Static, 0, page) != clipmap.BrickOf(Dynamic, 0, page));

    clipmap.MarkDirty(Dynamic, 0, Vec3d(0.0, 0.0, 0.0), Vec3d(30.0, 30.0, 30.0));
    CHECK(clipmap.IsDirty(Dynamic, 0, page) && !clipmap.IsDirty(Static, 0, page));
    REQUIRE(Take(clipmap, 8, updates));
    REQUIRE(updates.Size() == 1);
    CHECK(updates[0].layer == Dynamic && updates[0].brick == clipmap.BrickOf(Dynamic, 0, page));
}

// 페이지마다 겹친 그 층의 행을 오름차순으로 돌려준다.
TEST(VoxelClipmap_ListsRowsPerPage) {
    SystemAllocator allocator;
    render::VoxelClipmap clipmap(allocator);
    REQUIRE(clipmap.Configure(SmallSettings()));
    const render::VoxelOccupant occupants[] = {
        SmallBox(3), NextBox(5), SmallBox(7, Dynamic),
        Occupant(9, Vec3d(0.0, 0.0, 0.0), Vec3d(310.0, 20.0, 20.0))};
    REQUIRE(clipmap.Update(Vec3d(0.0, 0.0, 0.0), occupants));
    Array<uint32> rows(allocator);
    const auto collect = [&](uint32 level, const IntVec3& page, render::VoxelLayer layer) noexcept {
        rows.Clear();
        clipmap.EachRow(render::VoxelPageUpdate{level, page, 0, layer},
                        [&](uint32 row) noexcept { (void)rows.TryPushBack(row); });
    };
    collect(0, IntVec3(0, 0, 0), Static);
    CHECK(rows.Size() == 2 && rows[0] == 3 && rows[1] == 9);
    collect(0, IntVec3(1, 0, 0), Static);
    CHECK(rows.Size() == 2 && rows[0] == 5 && rows[1] == 9);
    collect(1, IntVec3(0, 0, 0), Static);
    CHECK(rows.Size() == 3 && rows[0] == 3 && rows[1] == 5 && rows[2] == 9);
    collect(1, IntVec3(0, 0, 0), Dynamic);
    CHECK(rows.Size() == 1 && rows[0] == 7);
    collect(0, IntVec3(-1, 0, 0), Static);
    CHECK(rows.IsEmpty());
}

} // namespace voxel_clipmap_tests_file

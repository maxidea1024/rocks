#include <Core/Containers/Array.h>
#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/IndirectLighting.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/VoxelConeTracing.h>
#include <Renderer/VoxelPageCounts.h>
#include <TestSupport/Test.h>
#include <string.h>

// VC1 VoxelConeTracing 시험이다(Docs/Design/Renderer 36.2절 — CRYENGINE SVOTI 16³ brick·거리 LOD·
// 프레임당 brick 갱신 예산을 카메라 중심 clipmap으로): 설정 검사, brick 수·단계 크기·페이지 좌표,
// 점유·dirty, 예산 순서(가까운 단계·가까운 페이지), scroll(떠난 페이지 brick 반환·새 페이지만
// dirty), MarkDirty, brick 부족, 방식 낮춤 순서(RayTraced → Radia → VoxelConeTracing → None).
using namespace rocks;

namespace voxel_cone_tracing_tests_file {

namespace {

// 단계 둘, 페이지 4³, voxel 10 cm(페이지 160 cm·320 cm), pool 128(brick 512)이다.
render::VoxelConeTracingSettings SmallSettings() noexcept {
    render::VoxelConeTracingSettings settings;
    settings.levels = 2;
    settings.pagesPerAxis = 4;
    settings.minVoxelSize = 10.0f;
    return settings;
}

render::VoxelBounds Box(double x0, double y0, double z0, double x1, double y1, double z1) noexcept {
    return render::VoxelBounds{Vec3d(x0, y0, z0), Vec3d(x1, y1, z1)};
}

// atlas 한 brick(번호)의 voxel(x, y, z)에 opacity byte를 둔다(pool 128 RGBA8).
void SetAtlasVoxel(Array<uint8>& atlas, const render::VoxelConeTracingSettings& settings,
                   uint32 brick, uint32 x, uint32 y, uint32 z, uint8 value) noexcept {
    const IntVec3 origin = render::VoxelBrickOrigin(settings, brick);
    const usize resolution = settings.brickPoolResolution;
    const usize offset =
        ((static_cast<usize>(origin.z + z) * resolution + (origin.y + y)) * resolution +
         (origin.x + x)) *
        4;
    atlas[offset] = value;
}

} // namespace

TEST(VoxelConeTracing_SettingsAndSizes) {
    render::VoxelConeTracingSettings settings;
    CHECK(render::ValidateVoxelConeTracingSettings(settings) == nullptr);
    CHECK(render::VoxelBrickCapacity(settings) == 512);
    settings.brickPoolResolution = 256;
    CHECK(render::VoxelBrickCapacity(settings) == 4096);
    CHECK(render::VoxelSizeOfLevel(settings, 0) == 50.0 &&
          render::VoxelSizeOfLevel(settings, 3) == 400.0);
    CHECK(render::VoxelPageSizeOfLevel(settings, 1) == 1600.0);
    CHECK(render::VoxelPageOf(settings, 0, Vec3d(-1.0, 799.0, 800.0)) == IntVec3(-1, 0, 1));

    const struct {
        render::VoxelConeTracingSettings settings;
    } bad[] = {{[] {
                   render::VoxelConeTracingSettings s;
                   s.levels = 0;
                   return s;
               }()},
               {[] {
                   render::VoxelConeTracingSettings s;
                   s.pagesPerAxis = 7;
                   return s;
               }()},
               {[] {
                   render::VoxelConeTracingSettings s;
                   s.brickPoolResolution = 192;
                   return s;
               }()},
               {[] {
                   render::VoxelConeTracingSettings s;
                   s.minVoxelSize = 0.0f;
                   return s;
               }()},
               {[] {
                   render::VoxelConeTracingSettings s;
                   s.integrationMode = 3;
                   return s;
               }()},
               {[] {
                   render::VoxelConeTracingSettings s;
                   s.bounces = 4;
                   return s;
               }()}};
    for (const auto& entry : bad) {
        CHECK(render::ValidateVoxelConeTracingSettings(entry.settings) != nullptr);
    }

    SystemAllocator allocator;
    render::VoxelClipmap clipmap(allocator);
    CHECK(clipmap.Configure(bad[0].settings).Error() == ErrorCode::InvalidArgument);
}

// 점유 경계와 겹친 창 안 페이지만 점유·dirty이고, 예산은 단계 0부터 카메라에 가까운 페이지 순으로
// brick을 준다(낮은 brick 번호부터).
TEST(VoxelConeTracing_ClipmapOccupancyAndBudget) {
    SystemAllocator allocator;
    render::VoxelClipmap clipmap(allocator);
    REQUIRE(clipmap.Configure(SmallSettings()));
    CHECK(clipmap.FreeBrickCount() == 512);
    // 카메라 (0, 0, 0): 단계 0 창은 페이지 −2..1(−320..320 cm), 단계 1은 −2..1(−640..640 cm).
    const render::VoxelBounds occupied[] = {Box(10.0, 10.0, 10.0, 20.0, 20.0, 20.0),
                                            Box(300.0, 10.0, 10.0, 310.0, 20.0, 20.0)};
    clipmap.Update(Vec3d(0.0, 0.0, 0.0), occupied);
    CHECK(clipmap.WindowOrigin(0) == IntVec3(-2, -2, -2));
    CHECK(clipmap.IsOccupied(0, IntVec3(0, 0, 0)) && clipmap.IsDirty(0, IntVec3(0, 0, 0)));
    CHECK(clipmap.IsOccupied(0, IntVec3(1, 0, 0)));
    CHECK(!clipmap.IsOccupied(0, IntVec3(-1, 0, 0)));
    CHECK(clipmap.IsOccupied(1, IntVec3(0, 0, 0)));

    Array<render::VoxelPageUpdate> updates(allocator);
    clipmap.TakeUpdates(2, updates);
    REQUIRE(updates.Size() == 2);
    CHECK(updates[0].level == 0 && updates[0].page == IntVec3(0, 0, 0) && updates[0].brick == 0);
    CHECK(updates[1].level == 0 && updates[1].page == IntVec3(1, 0, 0) && updates[1].brick == 1);
    CHECK(!clipmap.IsDirty(0, IntVec3(0, 0, 0)));
    clipmap.TakeUpdates(8, updates);
    REQUIRE(updates.Size() == 1);
    CHECK(updates[0].level == 1 && updates[0].page == IntVec3(0, 0, 0) && updates[0].brick == 2);
    clipmap.TakeUpdates(8, updates);
    CHECK(updates.IsEmpty());
    CHECK(clipmap.FreeBrickCount() == 509);

    // 다시 같은 입력이면 아무것도 dirty가 아니고, MarkDirty는 점유 페이지만 dirty로 둔다.
    clipmap.Update(Vec3d(0.0, 0.0, 0.0), occupied);
    CHECK(clipmap.ChangedLevels() == 0u);
    clipmap.TakeUpdates(8, updates);
    CHECK(updates.IsEmpty());
    clipmap.MarkDirty(Vec3d(-100.0, 0.0, 0.0), Vec3d(30.0, 30.0, 30.0));
    CHECK(clipmap.IsDirty(0, IntVec3(0, 0, 0)) && !clipmap.IsDirty(0, IntVec3(-1, 0, 0)));
    clipmap.TakeUpdates(8, updates);
    REQUIRE(updates.Size() == 2);
    CHECK(updates[0].brick == 0 && updates[1].level == 1 && updates[1].brick == 2);

    // 점유가 풀린 페이지는 brick을 돌려준다.
    clipmap.Update(Vec3d(0.0, 0.0, 0.0), Span<const render::VoxelBounds>(occupied, 1));
    CHECK(clipmap.ChangedLevels() == 1u);
    CHECK(!clipmap.IsOccupied(0, IntVec3(1, 0, 0)) &&
          clipmap.BrickOf(0, IntVec3(1, 0, 0)) == render::VoxelNoBrick);
    CHECK(clipmap.FreeBrickCount() == 510);
}

// 카메라가 페이지 넘게 움직이면 창을 떠난 페이지는 brick을 돌려주고 새로 들어온 점유 페이지만
// dirty다 (남은 페이지는 brick·깨끗함을 유지).
TEST(VoxelConeTracing_ClipmapScrolls) {
    SystemAllocator allocator;
    render::VoxelClipmap clipmap(allocator);
    REQUIRE(clipmap.Configure(SmallSettings()));
    const render::VoxelBounds occupied[] = {Box(-310.0, 10.0, 10.0, 310.0, 20.0, 20.0)};
    clipmap.Update(Vec3d(0.0, 0.0, 0.0), occupied);
    Array<render::VoxelPageUpdate> updates(allocator);
    clipmap.TakeUpdates(64, updates);
    const uint32 kept = clipmap.BrickOf(0, IntVec3(0, 0, 0));
    REQUIRE(kept != render::VoxelNoBrick);
    REQUIRE(clipmap.BrickOf(0, IntVec3(-2, 0, 0)) != render::VoxelNoBrick);

    // +x로 페이지 하나(160 cm): 단계 0 창 −1..2, 페이지 −2는 떠나고 2가 들어온다(경계 310 cm는 2 안
    // 들어감 — 페이지 1까지).
    const render::VoxelBounds wider[] = {Box(-310.0, 10.0, 10.0, 400.0, 20.0, 20.0)};
    clipmap.Update(Vec3d(160.0, 0.0, 0.0), wider);
    CHECK(clipmap.ChangedLevels() == 1u);
    CHECK(clipmap.WindowOrigin(0) == IntVec3(-1, -2, -2));
    CHECK(clipmap.BrickOf(0, IntVec3(-2, 0, 0)) == render::VoxelNoBrick);
    CHECK(clipmap.BrickOf(0, IntVec3(0, 0, 0)) == kept && !clipmap.IsDirty(0, IntVec3(0, 0, 0)));
    CHECK(clipmap.IsDirty(0, IntVec3(2, 0, 0)) && clipmap.IsOccupied(0, IntVec3(2, 0, 0)));
    clipmap.TakeUpdates(64, updates);
    bool level0New = false;
    for (const render::VoxelPageUpdate& update : updates) {
        CHECK(!(update.level == 0 && update.page == IntVec3(0, 0, 0)));
        level0New = level0New || (update.level == 0 && update.page == IntVec3(2, 0, 0));
    }

    CHECK(level0New);
}

// brick이 모자라면 남은 페이지는 dirty로 남고 BrickOverflow가 오른다.
TEST(VoxelConeTracing_BrickOverflow) {
    SystemAllocator allocator;
    render::VoxelConeTracingSettings settings = SmallSettings();
    settings.pagesPerAxis = 32;
    settings.levels = 1;
    render::VoxelClipmap clipmap(allocator);
    REQUIRE(clipmap.Configure(settings));
    // 페이지 600개를 덮는 판(32 × 32 × 1 = 1024 > 512 brick)이다.
    const render::VoxelBounds occupied[] = {Box(-2560.0, -2560.0, 0.0, 2559.0, 2559.0, 10.0)};
    clipmap.Update(Vec3d(0.0, 0.0, 0.0), occupied);
    Array<render::VoxelPageUpdate> updates(allocator);
    clipmap.TakeUpdates(2000, updates);
    CHECK(updates.Size() == 512 && clipmap.FreeBrickCount() == 0);
    CHECK(clipmap.BrickOverflow() == 1);
}

// brick이 모자라면 뒤 순서 페이지의 brick이 앞 순서 페이지로 옮겨 간다: 가까운 단계가 늦게 점유돼도
// 모두 brick을 받고, 거친 단계의 먼 페이지부터 잃는다. 잃은 페이지는 dirty이고 그 단계가 바뀐
// 단계로 선다. 옮긴 뒤에는 다시 부르더라도 더 옮기지 않는다.
TEST(VoxelConeTracing_BrickMovesToNearerPages) {
    SystemAllocator allocator;
    render::VoxelConeTracingSettings settings = SmallSettings();
    settings.pagesPerAxis = 8;
    render::VoxelClipmap clipmap(allocator);
    // brick 80개: 단계 1 판(8 × 8)이 64개를 쓰고 단계 0 판(64개)이 뒤에 온다.
    constexpr uint32 Bricks = 80;
    REQUIRE(clipmap.Configure(settings, 0, Bricks));
    const Vec3d camera(0.0, 0.0, 0.0);
    // 단계 0(페이지 160 cm)·단계 1(페이지 320 cm)의 창을 z 페이지 0에서 덮는 표시다.
    constexpr uint32 Side = 8;
    constexpr usize LevelPages = static_cast<usize>(Side) * Side * Side;
    constexpr usize ZeroPlane = static_cast<usize>(Side / 2) * Side * Side;
    uint8 pages[LevelPages * 2] = {};
    for (usize index = 0; index < static_cast<usize>(Side) * Side; ++index) {
        pages[LevelPages + ZeroPlane + index] = 1;
    }

    clipmap.Update(camera, {}, pages);
    Array<render::VoxelPageUpdate> updates(allocator);
    clipmap.TakeUpdates(Bricks, updates);
    REQUIRE(updates.Size() == 64 && clipmap.FreeBrickCount() == Bricks - 64);
    CHECK(clipmap.BrickOverflow() == 0);

    for (usize index = 0; index < static_cast<usize>(Side) * Side; ++index) {
        pages[ZeroPlane + index] = 1;
    }

    clipmap.Update(camera, {}, pages);
    CHECK(clipmap.ChangedLevels() == 0);
    clipmap.TakeUpdates(Bricks, updates);
    CHECK(clipmap.ChangedLevels() == 2u);
    CHECK(updates.Size() == 64 && clipmap.FreeBrickCount() == 0 && clipmap.BrickOverflow() == 1);
    // 이번에 고른 페이지끼리 brick이 겹치지 않는다.
    for (usize a = 0; a < updates.Size(); ++a) {
        CHECK(updates[a].level == 0 && updates[a].brick != render::VoxelNoBrick);
        for (usize b = a + 1; b < updates.Size(); ++b) {
            CHECK(updates[a].brick != updates[b].brick);
        }
    }

    // 단계 1은 카메라에 가까운 16페이지만 남는다(체비셰프 거리 순 — 거리 0 하나, 1 여덟, 2 일곱).
    uint32 kept = 0;
    int32 farthestKept = 0;
    int32 nearestLost = Side;
    for (int32 y = -4; y < 4; ++y) {
        for (int32 x = -4; x < 4; ++x) {
            const IntVec3 page(x, y, 0);
            CHECK(clipmap.BrickOf(0, page) != render::VoxelNoBrick);
            const int32 distance = math::Max(math::Abs(x), math::Abs(y));
            if (clipmap.BrickOf(1, page) != render::VoxelNoBrick) {
                ++kept;
                farthestKept = math::Max(farthestKept, distance);
                CHECK(!clipmap.IsDirty(1, page));
            } else {
                nearestLost = math::Min(nearestLost, distance);
                CHECK(clipmap.IsDirty(1, page));
            }
        }
    }

    CHECK(kept == Bricks - 64 && farthestKept <= nearestLost);

    clipmap.Update(camera, {}, pages);
    clipmap.TakeUpdates(Bricks, updates);
    CHECK(updates.IsEmpty() && clipmap.ChangedLevels() == 0);
}

// brick이 없는 페이지가 앞에 있어도 brick이 있는 뒤 페이지의 갱신은 멈추지 않는다.
TEST(VoxelConeTracing_BrickShortageKeepsUpdating) {
    SystemAllocator allocator;
    render::VoxelConeTracingSettings settings = SmallSettings();
    settings.levels = 1;
    render::VoxelClipmap clipmap(allocator);
    REQUIRE(clipmap.Configure(settings, 0, 2));
    // 카메라 페이지는 0이다. 페이지 −1·0·1(거리 1·0·1)이 점유이고 brick은 둘이다.
    const render::VoxelBounds occupied[] = {Box(-150.0, 10.0, 10.0, 310.0, 20.0, 20.0)};
    const Vec3d camera(0.0, 0.0, 0.0);
    clipmap.Update(camera, occupied);
    Array<render::VoxelPageUpdate> updates(allocator);
    clipmap.TakeUpdates(8, updates);
    REQUIRE(updates.Size() == 2);
    CHECK(updates[0].page == IntVec3(0, 0, 0) && updates[1].page == IntVec3(-1, 0, 0));

    // 같은 순서(거리 1)인 페이지 1은 −1의 brick을 빼앗지 않고, 모두 dirty로 둬도 둘은 다시 만든다.
    clipmap.Update(camera, occupied);
    clipmap.MarkDirty(Vec3d(-150.0, 10.0, 10.0), Vec3d(310.0, 20.0, 20.0));
    clipmap.TakeUpdates(8, updates);
    CHECK(updates.Size() == 2 && clipmap.BrickOverflow() == 2);
    CHECK(clipmap.BrickOf(0, IntVec3(1, 0, 0)) == render::VoxelNoBrick &&
          clipmap.IsDirty(0, IntVec3(1, 0, 0)));

    // 단계 비트가 없는 dirty는 아무것도 바꾸지 않는다.
    clipmap.MarkDirty(2u, Vec3d(-150.0, 10.0, 10.0), Vec3d(310.0, 20.0, 20.0));
    CHECK(!clipmap.IsDirty(0, IntVec3(0, 0, 0)) && !clipmap.IsDirty(0, IntVec3(-1, 0, 0)));
}

// 값만 바뀐 페이지(MarkStale)는 dirty 페이지 뒤에 오래된 순으로 돈다: 프레임마다 모두 stale로 둬도
// 새로 점유된 먼 페이지가 먼저 만들어지고, 여러 프레임이면 모든 페이지가 한 번씩 갱신된다.
TEST(VoxelConeTracing_StalePagesTakeTurns) {
    SystemAllocator allocator;
    render::VoxelConeTracingSettings settings = SmallSettings();
    settings.levels = 1;
    render::VoxelClipmap clipmap(allocator);
    REQUIRE(clipmap.Configure(settings));
    const Vec3d camera(0.0, 0.0, 0.0);
    const Vec3d min(-150.0, 10.0, 10.0);
    const Vec3d max(150.0, 20.0, 20.0);
    const render::VoxelBounds near[] = {render::VoxelBounds{min, max}};
    clipmap.Update(camera, near);
    Array<render::VoxelPageUpdate> updates(allocator);
    clipmap.TakeUpdates(8, updates);
    REQUIRE(updates.Size() == 2);

    // 페이지 1이 새로 점유됐다. 예산 1이면 stale인 가까운 페이지보다 먼저다.
    const render::VoxelBounds wider[] = {Box(-150.0, 10.0, 10.0, 310.0, 20.0, 20.0)};
    clipmap.Update(camera, wider);
    clipmap.MarkStale(render::VoxelAllLevels, min, max);
    CHECK(clipmap.IsStale(0, IntVec3(0, 0, 0)) && !clipmap.IsDirty(0, IntVec3(0, 0, 0)));
    clipmap.TakeUpdates(1, updates);
    REQUIRE(updates.Size() == 1);
    CHECK(updates[0].page == IntVec3(1, 0, 0));

    // 프레임마다 셋 모두 stale이고 예산이 1이면 세 프레임에 하나씩 돈다.
    const IntVec3 expected[] = {IntVec3(0, 0, 0), IntVec3(-1, 0, 0), IntVec3(1, 0, 0),
                                IntVec3(0, 0, 0)};
    for (const IntVec3& page : expected) {
        clipmap.Update(camera, wider);
        clipmap.MarkStale(render::VoxelAllLevels, min, Vec3d(310.0, 20.0, 20.0));
        clipmap.TakeUpdates(1, updates);
        REQUIRE(updates.Size() == 1);
        CHECK(updates[0].page == page && !clipmap.IsStale(0, page));
    }

    // dirty는 stale로 약해지지 않고, dirty로 두면 stale이 풀린다.
    clipmap.MarkDirty(min, max);
    clipmap.MarkStale(render::VoxelAllLevels, min, max);
    CHECK(clipmap.IsDirty(0, IntVec3(0, 0, 0)) && !clipmap.IsStale(0, IntVec3(0, 0, 0)));
}

// 페이지 하나만 다시 만들 때가 된 것으로 둔다: 점유 페이지만, dirty는 그대로다.
TEST(VoxelConeTracing_MarksOnePageStale) {
    SystemAllocator allocator;
    render::VoxelConeTracingSettings settings;
    settings.levels = 1;
    render::VoxelClipmap clipmap(allocator);
    REQUIRE(clipmap.Configure(settings));
    // 페이지 한 변은 800 cm다. 상자는 페이지 (0, 0, 0)과 (1, 0, 0)에 든다.
    const render::VoxelBounds occupied{Vec3d(100.0, 100.0, 100.0), Vec3d(900.0, 200.0, 200.0)};
    clipmap.Update(Vec3d(), Span<const render::VoxelBounds>(&occupied, 1));
    const IntVec3 first(0, 0, 0);
    const IntVec3 second(1, 0, 0);
    Array<render::VoxelPageUpdate> updates(allocator);
    clipmap.TakeUpdates(1, updates);
    REQUIRE(updates.Size() == 1 && updates[0].page == first);
    clipmap.MarkPageStale(0, first);
    clipmap.MarkPageStale(0, second);
    clipmap.MarkPageStale(0, IntVec3(0, 1, 0));
    CHECK(clipmap.IsStale(0, first) && !clipmap.IsDirty(0, first));
    CHECK(clipmap.IsDirty(0, second) && !clipmap.IsStale(0, second));
    CHECK(!clipmap.IsStale(0, IntVec3(0, 1, 0)));
    // dirty 페이지가 먼저다.
    clipmap.TakeUpdates(1, updates);
    CHECK(updates.Size() == 1 && updates[0].page == second);
    clipmap.TakeUpdates(1, updates);
    CHECK(updates.Size() == 1 && updates[0].page == first && !clipmap.IsStale(0, first));
}

// 페이지마다의 수(windowCounts)로 점유하고, 표시(MarkPages)는 점유 페이지에만 남는다. 층이 여럿일
// 때처럼 dirty만 먼저 고르고 나서 남은 예산으로 stale을 고를 수 있다.
TEST(VoxelConeTracing_WindowCountsAndMarks) {
    SystemAllocator allocator;
    render::VoxelConeTracingSettings settings = SmallSettings();
    settings.levels = 2;
    render::VoxelClipmap clipmap(allocator);
    render::VoxelPageCounts counts(allocator);
    REQUIRE(clipmap.Configure(settings) && counts.Configure(settings));
    const double page = render::VoxelPageSizeOfLevel(settings, 0);
    const auto cell = [&](double x) noexcept {
        return render::VoxelBounds{Vec3d(x * page + 1.0, 1.0, 1.0),
                                   Vec3d(x * page + 2.0, 2.0, 2.0)};
    };
    const Vec3d camera(1.0, 1.0, 1.0);
    counts.MoveWindow(camera);
    REQUIRE(counts.NeedsRefill());
    // Refill을 기다리는 동안 Add는 표시만 남긴다.
    counts.Add(cell(0.0));
    counts.Add(cell(1.0));
    counts.Refill(cell(0.0));
    counts.Refill(cell(1.0));
    counts.FinishRefill();
    clipmap.Update(camera, {}, {}, counts.Counts());
    clipmap.MarkPages(counts.Marks());
    const IntVec3 first(0, 0, 0);
    const IntVec3 second(1, 0, 0);
    CHECK(clipmap.IsOccupied(0, first) && clipmap.IsOccupied(0, second));
    CHECK(!clipmap.IsOccupied(0, IntVec3(0, 1, 0)) && clipmap.IsOccupied(1, first));
    Array<render::VoxelPageUpdate> updates(allocator);
    clipmap.TakeUpdates(8, updates);
    REQUIRE(updates.Size() == 3);

    // 같은 페이지에 상자 하나가 더 들어왔다 나가도 점유는 남는다.
    counts.MoveWindow(camera);
    CHECK(!counts.NeedsRefill());
    counts.Add(cell(0.25));
    counts.Remove(cell(0.25));
    counts.MarkStale(cell(1.0));
    clipmap.Update(camera, {}, {}, counts.Counts());
    clipmap.MarkPages(counts.Marks());
    CHECK(clipmap.IsDirty(0, first) && clipmap.IsStale(0, second));
    // 단계 1의 페이지는 둘 다 받았다. dirty가 이긴다.
    CHECK(clipmap.IsDirty(1, first) && !clipmap.IsStale(1, first));
    updates.Clear();
    clipmap.AppendDirtyUpdates(8, updates);
    REQUIRE(updates.Size() == 2);
    CHECK(clipmap.IsStale(0, second));
    clipmap.AppendStaleUpdates(8, updates);
    REQUIRE(updates.Size() == 3);
    CHECK(updates[2].page == second && !clipmap.IsStale(0, second));

    // 모두 나가면 점유가 풀린다. 비점유 페이지는 표시해도 고르지 않는다.
    counts.MoveWindow(camera);
    counts.Remove(cell(0.0));
    counts.Remove(cell(1.0));
    clipmap.Update(camera, {}, {}, counts.Counts());
    clipmap.MarkPages(counts.Marks());
    clipmap.TakeUpdates(8, updates);
    CHECK(updates.IsEmpty() && !clipmap.IsOccupied(0, first) && !clipmap.IsOccupied(1, first));
}

// 분리축 판정: 상자를 지나는 삼각형은 겹치고, 평면이 상자 밖이거나 모서리 축으로 떨어진 삼각형은
// 겹치지 않으며, 면에 닿는 삼각형은 겹침이지만 경계 마커가 선다.
TEST(VoxelConeTracing_TriangleBoxOverlap) {
    const Vec3d center(0.5, 0.5, 0.5);
    render::VoxelOverlap overlap = render::VoxelTriangleOverlapsBox(
        Vec3d(-1.0, -1.0, 0.5), Vec3d(2.0, -1.0, 0.5), Vec3d(0.5, 2.0, 0.5), center, 0.5, 1.0e-4);
    CHECK(overlap.overlaps && !overlap.ambiguous);
    overlap = render::VoxelTriangleOverlapsBox(Vec3d(-1.0, -1.0, 1.5), Vec3d(2.0, -1.0, 1.5),
                                               Vec3d(0.5, 2.0, 1.5), center, 0.5, 1.0e-4);
    CHECK(!overlap.overlaps && !overlap.ambiguous);
    // 모서리 쪽으로 비껴간 기운 삼각형(AABB는 상자와 겹치지만 모서리 축이 가른다)이다.
    overlap = render::VoxelTriangleOverlapsBox(Vec3d(1.2, -0.5, 0.5), Vec3d(1.6, 0.1, 0.5),
                                               Vec3d(1.6, -0.5, 0.5), center, 0.5, 1.0e-4);
    CHECK(!overlap.overlaps);
    overlap = render::VoxelTriangleOverlapsBox(Vec3d(-1.0, -1.0, 1.0), Vec3d(2.0, -1.0, 1.0),
                                               Vec3d(0.5, 2.0, 1.0), center, 0.5, 1.0e-4);
    CHECK(overlap.overlaps && overlap.ambiguous);
}

// brick 참조 voxel화: z = 3.5 평면의 큰 삼각형 둘(사각형)은 z 층 3의 voxel을 모두 채우고 다른 층은
// 비운다.
TEST(VoxelConeTracing_VoxelizeReference) {
    SystemAllocator allocator;
    const Vec3d quad[6] = {Vec3d(-1.0, -1.0, 3.5), Vec3d(17.0, -1.0, 3.5), Vec3d(17.0, 17.0, 3.5),
                           Vec3d(-1.0, -1.0, 3.5), Vec3d(17.0, 17.0, 3.5), Vec3d(-1.0, 17.0, 3.5)};
    Array<uint8> opacity(allocator);
    Array<uint8> ambiguous(allocator);
    REQUIRE(opacity.TryResize(4096) && ambiguous.TryResize(4096));
    REQUIRE(render::ComputeVoxelizeReference(quad, 1.0e-4, opacity.View(), ambiguous.View()));
    uint32 filled = 0;
    bool onlyLayer3 = true;
    for (usize index = 0; index < 4096; ++index) {
        filled += opacity[index];
        onlyLayer3 = onlyLayer3 && (opacity[index] == 0 || index / 256 == 3);
    }

    CHECK(filled == 256 && onlyLayer3);
    CHECK(!render::ComputeVoxelizeReference(Span<const Vec3d>(quad, 4), 1.0e-4, opacity.View(),
                                            ambiguous.View()));
}

// VC2b 보조(36.5절): local → brick voxel 행렬은 world 변환을 페이지 최소 모서리 기준·voxel 크기
// 단위로 옮기고(큰 world 좌표에서도 값이 작다), brick 원점은 x 먼저 16 texel씩, 페이지 표는 점유
// 페이지만 brick을 갖고 toroidal 칸 순서다, MarkPageDirty는 창 안 점유 페이지만, 배치 비교는
// 예산·배율을 보지 않는다.
TEST(VoxelConeTracing_GpuHelpers) {
    const render::VoxelConeTracingSettings settings = SmallSettings();
    // 크기 2·z축 90° 회전·큰 이동(2^30 cm)이다. 단계 1(voxel 20 cm, 페이지 320 cm)의 페이지 p.
    const double far = 1073741824.0;
    const Mat4d localToWorld = Mat4d::Scale(Vec3d(2.0, 2.0, 2.0)) *
                               MakeRotation(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion()) *
                               Mat4d::Translation(Vec3d(far + 100.0, 50.0, -30.0));
    const IntVec3 page = render::VoxelPageOf(settings, 1, Vec3d(far + 100.0, 50.0, -30.0));
    const render::VoxelLocalToVoxel rows =
        render::ComputeVoxelLocalToVoxel(settings, 1, page, localToWorld);
    const Vec3d points[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(10.0, -5.0, 3.0), Vec3d(-7.0, 2.0, 9.0)};
    bool same = true;
    for (const Vec3d& point : points) {
        const Vec3d world = localToWorld.TransformPoint(point);
        const double pageSize = render::VoxelPageSizeOfLevel(settings, 1);
        const Vec3d expected((world.x - page.x * pageSize) / 20.0,
                             (world.y - page.y * pageSize) / 20.0,
                             (world.z - page.z * pageSize) / 20.0);
        const Vec4d p(point.x, point.y, point.z, 1.0);
        const Vec3d actual(Dot(rows.rows[0], p), Dot(rows.rows[1], p), Dot(rows.rows[2], p));
        same = same && math::Abs(actual.x - expected.x) < 1.0e-6 &&
               math::Abs(actual.y - expected.y) < 1.0e-6 &&
               math::Abs(actual.z - expected.z) < 1.0e-6;
        // 페이지 안 점이라 brick 좌표는 [0, 16)이다.
        same = same && actual.x >= 0.0 && actual.x < 16.0 && actual.y >= 0.0 && actual.y < 16.0 &&
               actual.z >= 0.0 && actual.z < 16.0;
    }

    CHECK(same);

    // pool 128 = 한 변 brick 8개.
    CHECK(render::VoxelBrickOrigin(settings, 0) == IntVec3(0, 0, 0));
    CHECK(render::VoxelBrickOrigin(settings, 9) == IntVec3(16, 16, 0));
    CHECK(render::VoxelBrickOrigin(settings, 511) == IntVec3(112, 112, 112));

    render::VoxelConeTracingSettings other = settings;
    other.brickUpdatesPerFrame = 64;
    other.emissiveMultiplier = 2.0f;
    CHECK(render::SameVoxelClipmapLayout(settings, other));
    other.pagesPerAxis = 6;
    CHECK(!render::SameVoxelClipmapLayout(settings, other));

    SystemAllocator allocator;
    render::VoxelClipmap clipmap(allocator);
    REQUIRE(clipmap.Configure(settings));
    CHECK(clipmap.PageTableTexelCount() == 2 * 64);
    const render::VoxelBounds occupied[] = {Box(10.0, 10.0, 10.0, 20.0, 20.0, 20.0)};
    clipmap.Update(Vec3d(0.0, 0.0, 0.0), occupied);
    Array<render::VoxelPageUpdate> updates(allocator);
    clipmap.TakeUpdates(1, updates);
    REQUIRE(updates.Size() == 1 && updates[0].level == 0);
    Array<uint32> table(allocator);
    REQUIRE(table.TryResize(clipmap.PageTableTexelCount()));
    REQUIRE(clipmap.FillPageTable(table.View()));
    // 페이지 (0, 0, 0)은 칸 0(toroidal — 0 mod 4)이고 brick 0, 단계 1 같은 페이지는 점유됐지만
    // 아직 brick이 없다.
    CHECK(table[0] == 0 && table[64] == render::VoxelNoBrick);
    uint32 bricks = 0;
    for (const uint32 texel : table) {
        bricks += texel != render::VoxelNoBrick ? 1u : 0u;
    }

    CHECK(bricks == 1);
    CHECK(!clipmap.FillPageTable(Span<uint32>(table.Data(), 3)));
    // 다시 dirty로 둔 페이지는 다음 갱신에 같은 brick으로 나온다. 비점유·창 밖은 그대로다.
    clipmap.MarkPageDirty(0, IntVec3(0, 0, 0));
    clipmap.MarkPageDirty(0, IntVec3(-1, 0, 0));
    clipmap.MarkPageDirty(0, IntVec3(50, 0, 0));
    CHECK(clipmap.IsDirty(0, IntVec3(0, 0, 0)) && !clipmap.IsDirty(0, IntVec3(-1, 0, 0)));
    clipmap.TakeUpdates(8, updates);
    REQUIRE(updates.Size() == 2);
    CHECK(updates[0].level == 0 && updates[0].brick == 0 && updates[1].level == 1);
}

// VC3a(36.4a절): cone 여섯은 단위 벡터이고 중심은 법선, 고리는 법선과 60°(가중치 cos 60° = 0.5)다
// — 법선이 −Z여도(ONB 부호 갈래) 같다.
TEST(VoxelConeTracing_ConeDirections) {
    const Vec3d normals[] = {Vec3d(0.0, 0.0, 1.0), Vec3d(0.0, 0.0, -1.0),
                             Vec3d(0.3, -0.5, 0.81).TryNormalize().Value()};
    for (const Vec3d& normal : normals) {
        Vec3d directions[render::VoxelConeCount];
        double weights[render::VoxelConeCount];
        render::VoxelConeDirections(normal, directions, weights);
        CHECK(math::Abs(Dot(directions[0], normal) - 1.0) < 1.0e-12 && weights[0] == 1.0);
        double total = 0.0;
        for (uint32 cone = 0; cone < render::VoxelConeCount; ++cone) {
            CHECK(math::Abs(directions[cone].Length() - 1.0) < 1.0e-12);
            total += weights[cone];
            if (cone > 0) {
                CHECK(math::Abs(Dot(directions[cone], normal) - 0.5) < 1.0e-12);
                CHECK(math::Abs(weights[cone] - 0.5) < 1.0e-12);
                // 이웃 고리 방향은 방위 72° 떨어진다(같은 방향이 없다).
                const Vec3d& next = directions[cone == render::VoxelConeCount - 1 ? 1 : cone + 1];
                CHECK(Dot(directions[cone], next) < 0.9);
            }
        }

        CHECK(math::Abs(total - 3.5) < 1.0e-12);
    }
}

// opacity trilinear는 꼭짓점마다 페이지 표 → brick → atlas로 읽는다: brick 안 voxel 중심은 그 값,
// brick 경계(서로 다른 brick의 두 voxel 사이)는 평균, brick 없는 페이지는 0, 반 voxel 줄인 창 밖은
// −1이다. 창 원점이 음수여도 toroidal 칸(원점 mod P)으로 찾는다.
TEST(VoxelConeTracing_OpacitySampling) {
    render::VoxelConeTracingSettings settings;
    settings.levels = 1;
    settings.pagesPerAxis = 2;
    settings.minVoxelSize = 10.0f;
    SystemAllocator allocator;
    Array<uint8> atlas(allocator);
    REQUIRE(atlas.TryResize(128u * 128u * 128u * 4u));
    for (usize index = 0; index < atlas.Size(); ++index) {
        atlas[index] = 0;
    }

    for (uint32 z = 0; z < 16; ++z) {
        for (uint32 y = 0; y < 16; ++y) {
            for (uint32 x = 0; x < 16; ++x) {
                SetAtlasVoxel(atlas, settings, 0, x, y, z, 255);
            }
        }
    }

    // 칸 (0, 0, 0)은 brick 0(꽉 참), 칸 (1, 0, 0)은 brick 1(빔), 나머지는 없음이다.
    uint32 table[8];
    for (uint32& texel : table) {
        texel = render::VoxelNoBrick;
    }

    table[0] = 0;
    table[1] = 1;
    IntVec3 origins[1] = {IntVec3(0, 0, 0)};
    render::VoxelOpacitySource source{settings, Span<const uint32>(table, 8), atlas.View(),
                                      Span<const IntVec3>(origins, 1)};
    CHECK(render::SampleVoxelOpacity(source, 0, Vec3d(5.0, 5.0, 5.0)) == 1.0);
    CHECK(math::Abs(render::SampleVoxelOpacity(source, 0, Vec3d(160.0, 5.0, 5.0)) - 0.5) < 1.0e-12);
    CHECK(render::SampleVoxelOpacity(source, 0, Vec3d(165.0, 5.0, 5.0)) == 0.0);
    CHECK(render::SampleVoxelOpacity(source, 0, Vec3d(5.0, 165.0, 5.0)) == 0.0);
    CHECK(render::SampleVoxelOpacity(source, 0, Vec3d(4.0, 5.0, 5.0)) == -1.0);
    CHECK(render::SampleVoxelOpacity(source, 0, Vec3d(316.0, 5.0, 5.0)) == -1.0);
    CHECK(render::SampleVoxelOpacity(source, 1, Vec3d(5.0, 5.0, 5.0)) == -1.0);
    // 창 원점 x = −1: 페이지 −1은 칸 1(brick 1 — 빔), 페이지 0은 칸 0(brick 0 — 꽉 참)이다.
    origins[0] = IntVec3(-1, 0, 0);
    CHECK(render::SampleVoxelOpacity(source, 0, Vec3d(-155.0, 5.0, 5.0)) == 0.0);
    CHECK(render::SampleVoxelOpacity(source, 0, Vec3d(5.0, 5.0, 5.0)) == 1.0);
}

// 바닥(z < 100 cm가 불투명)에서 위를 보는 표면은 열려 있고(V = 1), 바닥 안을 보는 표면은 거의
// 가려지며, 옆을 보는 표면은 아래로 기운 cone만 가려 그 사이다.
TEST(VoxelConeTracing_AmbientOcclusionTrace) {
    render::VoxelConeTracingSettings settings;
    settings.levels = 1;
    settings.pagesPerAxis = 4;
    settings.minVoxelSize = 10.0f;
    SystemAllocator allocator;
    Array<uint8> atlas(allocator);
    REQUIRE(atlas.TryResize(128u * 128u * 128u * 4u));
    for (usize index = 0; index < atlas.Size(); ++index) {
        atlas[index] = 0;
    }

    uint32 table[64];
    for (uint32& texel : table) {
        texel = render::VoxelNoBrick;
    }

    // z 페이지 0의 열여섯 페이지가 brick 0–15이고 voxel z 0–9(z < 100 cm)가 불투명이다.
    for (uint32 page = 0; page < 16; ++page) {
        table[page] = page;
        for (uint32 z = 0; z < 10; ++z) {
            for (uint32 y = 0; y < 16; ++y) {
                for (uint32 x = 0; x < 16; ++x) {
                    SetAtlasVoxel(atlas, settings, page, x, y, z, 255);
                }
            }
        }
    }

    const IntVec3 origins[1] = {IntVec3(0, 0, 0)};
    const render::VoxelOpacitySource source{settings, Span<const uint32>(table, 64), atlas.View(),
                                            Span<const IntVec3>(origins, 1)};
    const double up =
        render::TraceVoxelAmbientOcclusion(source, Vec3d(320.0, 320.0, 100.0), Vec3d(0, 0, 1));
    const double down =
        render::TraceVoxelAmbientOcclusion(source, Vec3d(320.0, 320.0, 100.0), Vec3d(0, 0, -1));
    const double side =
        render::TraceVoxelAmbientOcclusion(source, Vec3d(320.0, 320.0, 110.0), Vec3d(1, 0, 0));
    CHECK(up == 1.0);
    CHECK(down < 0.1);
    CHECK(side > down && side < up && side > 0.3);
}

// VC4a(36.4b절): slice 행렬은 brick voxel (x, y, z)의 중심을 축마다 타일 픽셀 (u, v) 중심과 slice
// 안 깊이 0.5로 보낸다(축 X: (y, z), Y: (z, x), Z: (x, y)) — translated world 원점이 멀어도 같다.
TEST(VoxelConeTracing_MaterialSliceMatrix) {
    const render::VoxelConeTracingSettings settings = SmallSettings();
    const Vec3d origin(1073741824.5, -300.0, 40.0);
    const IntVec3 page = render::VoxelPageOf(settings, 1, origin + Vec3d(10.0, 20.0, 30.0));
    const double voxel = render::VoxelSizeOfLevel(settings, 1);
    const double pageSize = render::VoxelPageSizeOfLevel(settings, 1);
    const uint32 voxelCoords[3] = {3, 7, 12};
    bool same = true;
    for (uint32 axis = 0; axis < render::VoxelMaterialAxisCount; ++axis) {
        const uint32 u = voxelCoords[(axis + 1) % 3];
        const uint32 v = voxelCoords[(axis + 2) % 3];
        const uint32 w = voxelCoords[axis];
        const Mat4d matrix =
            render::VoxelSliceTranslatedWorldToClip(settings, 1, page, axis, w, origin);
        const Vec3d world(page.x * pageSize + (voxelCoords[0] + 0.5) * voxel,
                          page.y * pageSize + (voxelCoords[1] + 0.5) * voxel,
                          page.z * pageSize + (voxelCoords[2] + 0.5) * voxel);
        const Vec4d clip = Vec4d::Point(world - origin) * matrix;
        // 픽셀 = (clip x + 1) × 8, (1 − clip y) × 8이다(16 픽셀 타일).
        const double pixelU = (clip.x + 1.0) * 8.0;
        const double pixelV = (1.0 - clip.y) * 8.0;
        same = same && math::Abs(pixelU - (u + 0.5)) < 1.0e-6 &&
               math::Abs(pixelV - (v + 0.5)) < 1.0e-6 && math::Abs(clip.z - 0.5) < 1.0e-6 &&
               clip.w == 1.0;
    }

    CHECK(same);
}

// VC4b(36.4b절): 바닥 voxel(albedo 128/255, 법선 위)에 위에서 오는 directional(색 2)의 주입
// radiance는 albedo × 2 × N·L이고, 그 위 지붕 voxel 층에 가린 바닥은 voxel 광선 가시성이 0이라
// 0이다. opacity가 없는 voxel은 0이다.
TEST(VoxelConeTracing_InjectionReference) {
    render::VoxelConeTracingSettings settings;
    settings.levels = 1;
    settings.pagesPerAxis = 2;
    settings.minVoxelSize = 10.0f;
    SystemAllocator allocator;
    Array<uint8> atlas(allocator);
    Array<uint8> albedo(allocator);
    Array<uint8> normal(allocator);
    Array<uint8> emissive(allocator);
    const usize texels = 128u * 128u * 128u;
    REQUIRE(atlas.TryResize(texels * 4) && albedo.TryResize(texels * 4) &&
            normal.TryResize(texels * 4) && emissive.TryResize(texels * 8));
    for (usize index = 0; index < texels * 4; ++index) {
        atlas[index] = 0;
        albedo[index] = 128;
        normal[index] = (index % 4) == 2 || (index % 4) == 3 ? 255 : 128;
    }

    for (usize index = 0; index < texels * 8; ++index) {
        emissive[index] = 0;
    }

    // brick 0: 바닥 층 z = 0 전체, 지붕 층 z = 10의 x 0–7이다.
    for (uint32 y = 0; y < 16; ++y) {
        for (uint32 x = 0; x < 16; ++x) {
            SetAtlasVoxel(atlas, settings, 0, x, y, 0, 255);
            if (x < 8) {
                SetAtlasVoxel(atlas, settings, 0, x, y, 10, 255);
            }
        }
    }

    uint32 table[8];
    for (uint32& texel : table) {
        texel = render::VoxelNoBrick;
    }

    table[0] = 0;
    const IntVec3 origins[1] = {IntVec3(0, 0, 0)};
    const render::VoxelOpacitySource source{settings, Span<const uint32>(table, 8), atlas.View(),
                                            Span<const IntVec3>(origins, 1)};
    const render::VoxelMaterialSource material{albedo.View(), normal.View(), emissive.View()};
    render::VoxelInjectLight sun;
    sun.kind = render::VoxelInjectKindDirectional;
    sun.direction = Vec3d(0.0, 0.0, 1.0);
    sun.color = Vec3d(2.0, 2.0, 2.0);
    const Span<const render::VoxelInjectLight> lights(&sun, 1);
    const Vec3d open = render::InjectVoxelRadianceReference(
        source, material, lights, 0, IntVec3(0, 0, 0), 0, IntVec3(12, 12, 0));
    const Vec3d covered = render::InjectVoxelRadianceReference(
        source, material, lights, 0, IntVec3(0, 0, 0), 0, IntVec3(2, 12, 0));
    const Vec3d empty = render::InjectVoxelRadianceReference(
        source, material, lights, 0, IntVec3(0, 0, 0), 0, IntVec3(12, 12, 5));
    const double expected = 128.0 / 255.0 * 2.0;
    CHECK(math::Abs(open.x - expected) < 1.0e-3 && math::Abs(open.z - expected) < 1.0e-3);
    CHECK(covered.x == 0.0 && covered.y == 0.0 && covered.z == 0.0);
    CHECK(empty.x == 0.0 && empty.y == 0.0 && empty.z == 0.0);
    // 가시성 자체: 지붕 아래는 0, 열린 곳은 1이다.
    CHECK(render::VoxelLightVisibility(source, 0, Vec3d(25.0, 125.0, 5.0), Vec3d(0, 0, 1),
                                       1200.0) == 0.0);
    CHECK(render::VoxelLightVisibility(source, 0, Vec3d(125.0, 125.0, 5.0), Vec3d(0, 0, 1),
                                       1200.0) == 1.0);
}

// 가시성 광선은 세밀한 단계 창을 벗어나면 더 넓은 단계에서 같은 점부터 이어 걷는다(36.6a절 BW5a).
// 단계 0(voxel 10 cm, 창 x 0–320)은 비었고 단계 1(voxel 20 cm, 창 x 0–640)의 페이지 (1, 0, 0)이
// 꽉 찼다: (100, 100, 100)에서 +X 광선은 단계 0 창 밖 x 320부터 단계 1의 벽을 만난다.
TEST(VoxelConeTracing_VisibilityContinuesOutsideFineWindow) {
    render::VoxelConeTracingSettings settings;
    settings.levels = 2;
    settings.pagesPerAxis = 2;
    settings.minVoxelSize = 10.0f;
    SystemAllocator allocator;
    Array<uint8> atlas(allocator);
    REQUIRE(atlas.TryResize(128u * 128u * 128u * 4u));
    for (usize index = 0; index < atlas.Size(); ++index) {
        atlas[index] = 0;
    }

    for (uint32 z = 0; z < 16; ++z) {
        for (uint32 y = 0; y < 16; ++y) {
            for (uint32 x = 0; x < 16; ++x) {
                SetAtlasVoxel(atlas, settings, 1, x, y, z, 255);
            }
        }
    }

    // 표는 단계마다 페이지 2³(단계 0 칸 0–7, 단계 1 칸 8–15)이고, 단계 1 칸 (1, 0, 0)만 brick
    // 1이다.
    uint32 table[16];
    for (uint32& texel : table) {
        texel = render::VoxelNoBrick;
    }

    table[8 + 1] = 1;
    const IntVec3 origins[2] = {IntVec3(0, 0, 0), IntVec3(0, 0, 0)};
    const render::VoxelOpacitySource source{settings, Span<const uint32>(table, 16), atlas.View(),
                                            Span<const IntVec3>(origins, 2)};
    CHECK(render::SampleVoxelOpacity(source, 0, Vec3d(330.0, 100.0, 100.0)) == -1.0);
    CHECK(render::SampleVoxelOpacity(source, 1, Vec3d(400.0, 100.0, 100.0)) == 1.0);
    // 창 밖에서 이어 걸어 벽에 막힌다(예전에는 창 밖에서 멈춰 1이었다).
    CHECK(render::VoxelLightVisibility(source, 0, Vec3d(100.0, 100.0, 100.0), Vec3d(1, 0, 0),
                                       1200.0) < 0.01);
    // 벽 앞에서 끝나는 광선과 반대 방향(단계 1도 비었다)은 열려 있다.
    CHECK(render::VoxelLightVisibility(source, 0, Vec3d(100.0, 100.0, 100.0), Vec3d(1, 0, 0),
                                       200.0) == 1.0);
    CHECK(render::VoxelLightVisibility(source, 0, Vec3d(100.0, 100.0, 100.0), Vec3d(-1, 0, 0),
                                       1200.0) == 1.0);
}

// 정적·동적 층 페이지 표 칸(36.6c절 BW5c): 두 층·한 층·없음을 짜고 풀며, 동적 층이 없는 칸은 정적
// brick 값 그대로다(지금 값 호환). 동적 층은 brick pool 뒤 ¼이다.
TEST(VoxelConeTracing_LayeredPageTableEntry) {
    CHECK(render::VoxelPageTableEntry(render::VoxelNoBrick, render::VoxelNoBrick) ==
          render::VoxelNoBrick);
    CHECK(render::VoxelPageTableEntry(7, render::VoxelNoBrick) == 7u);
    const uint32 both = render::VoxelPageTableEntry(7, 400);
    CHECK(render::VoxelStaticBrickOf(both) == 7u && render::VoxelDynamicBrickOf(both) == 400u);
    const uint32 dynamicOnly = render::VoxelPageTableEntry(render::VoxelNoBrick, 0);
    CHECK(render::VoxelStaticBrickOf(dynamicOnly) == render::VoxelNoBrick &&
          render::VoxelDynamicBrickOf(dynamicOnly) == 0u);
    CHECK(render::VoxelStaticBrickOf(render::VoxelNoBrick) == render::VoxelNoBrick &&
          render::VoxelDynamicBrickOf(render::VoxelNoBrick) == render::VoxelNoBrick);
    CHECK(render::VoxelStaticBrickOf(5) == 5u &&
          render::VoxelDynamicBrickOf(5) == render::VoxelNoBrick);
    // pool 128 = brick 512: 동적 층은 384부터, pool 256 = 4096 brick: 3072부터다.
    render::VoxelConeTracingSettings settings = SmallSettings();
    CHECK(render::VoxelDynamicFirstBrick(settings) == 384u);
    settings.brickPoolResolution = 256;
    CHECK(render::VoxelDynamicFirstBrick(settings) == 3072u);
}

// Configure 구간은 그 구간 brick만 준다(낮은 번호 먼저). pool 밖 구간은 거부한다.
TEST(VoxelConeTracing_ClipmapBrickRange) {
    SystemAllocator allocator;
    render::VoxelClipmap clipmap(allocator);
    const render::VoxelConeTracingSettings settings = SmallSettings();
    CHECK(!clipmap.Configure(settings, 500, 20));
    REQUIRE(clipmap.Configure(settings, 384, 128));
    CHECK(clipmap.FreeBrickCount() == 128);
    const render::VoxelBounds occupied[] = {Box(10.0, 10.0, 10.0, 20.0, 20.0, 20.0)};
    clipmap.Update(Vec3d(0.0, 0.0, 0.0), occupied);
    Array<render::VoxelPageUpdate> updates(allocator);
    clipmap.TakeUpdates(8, updates);
    REQUIRE(updates.Size() == 2);
    CHECK(updates[0].brick == 384u && updates[1].brick == 385u);
}

// 두 층 표본(36.6c절 BW5c): 두 층을 더하고, 동적 층을 읽은 표본만 합이 1을 넘으면 1로 정규화한다.
// 정적 층만이면 지금과 같다.
TEST(VoxelConeTracing_LayeredOpacitySampling) {
    render::VoxelConeTracingSettings settings;
    settings.levels = 1;
    settings.pagesPerAxis = 2;
    settings.minVoxelSize = 10.0f;
    SystemAllocator allocator;
    Array<uint8> atlas(allocator);
    REQUIRE(atlas.TryResize(128u * 128u * 128u * 4u));
    for (usize index = 0; index < atlas.Size(); ++index) {
        atlas[index] = 0;
    }

    // brick 0: 반 불투명(128), brick 400(동적): 꽉 참, brick 401(동적): 빔.
    for (uint32 z = 0; z < 16; ++z) {
        for (uint32 y = 0; y < 16; ++y) {
            for (uint32 x = 0; x < 16; ++x) {
                SetAtlasVoxel(atlas, settings, 0, x, y, z, 128);
                SetAtlasVoxel(atlas, settings, 400, x, y, z, 255);
            }
        }
    }

    uint32 table[8];
    for (uint32& texel : table) {
        texel = render::VoxelNoBrick;
    }

    const IntVec3 origins[1] = {IntVec3(0, 0, 0)};
    const render::VoxelOpacitySource source{settings, Span<const uint32>(table, 8), atlas.View(),
                                            Span<const IntVec3>(origins, 1)};
    const Vec3d inside(5.0, 5.0, 5.0);
    table[0] = 0;
    const double staticOnly = render::SampleVoxelOpacity(source, 0, inside);
    CHECK(math::Abs(staticOnly - 128.0 / 255.0) < 1.0e-12);
    table[0] = render::VoxelPageTableEntry(0, 401);
    CHECK(render::SampleVoxelOpacity(source, 0, inside) == staticOnly);
    table[0] = render::VoxelPageTableEntry(0, 400);
    CHECK(render::SampleVoxelOpacity(source, 0, inside) == 1.0);
    table[0] = render::VoxelPageTableEntry(render::VoxelNoBrick, 400);
    CHECK(render::SampleVoxelOpacity(source, 0, inside) == 1.0);
}

// 6방향 축소(36.6d절 BW5d — C11 9절): 단계 1 voxel (0, 0, 0)의 자식 2³ 가운데 x = 0 판이 빨강, x =
// 1 판이 초록(모두 불투명)이면 +X 면은 앞 판(빨강), −X 면은 초록, +Y 면은 두 판의 평균이다. 표본은
// 진행 방향 부호 쪽 면 셋을 |성분|으로 섞고, 영역 밖은 −1이다. 앞 판이 비면 뒤 판이 보인다.
TEST(VoxelConeTracing_DirectionalReduction) {
    render::VoxelConeTracingSettings settings = SmallSettings();
    settings.directional = true;
    SystemAllocator allocator;
    Array<uint8> atlas(allocator);
    Array<uint8> radiance(allocator);
    const usize texels = 128u * 128u * 128u;
    REQUIRE(atlas.TryResize(texels * 4) && radiance.TryResize(texels * 8));
    for (uint8& byte : atlas) {
        byte = 0;
    }

    for (uint8& byte : radiance) {
        byte = 0;
    }

    const auto setRadiance = [&](uint32 x, uint32 y, uint32 z, float r, float g) noexcept {
        const IntVec3 origin = render::VoxelBrickOrigin(settings, 0);
        const usize texel =
            (static_cast<usize>(origin.z + z) * 128u + (origin.y + y)) * 128u + (origin.x + x);
        const uint16 halves[3] = {Float16::FromFloat(r).bits, Float16::FromFloat(g).bits,
                                  Float16::FromFloat(0.0f).bits};
        for (usize channel = 0; channel < 3; ++channel) {
            radiance[texel * 8 + channel * 2] = static_cast<uint8>(halves[channel] & 0xFFu);
            radiance[texel * 8 + channel * 2 + 1] = static_cast<uint8>(halves[channel] >> 8);
        }
    };
    for (uint32 z = 0; z < 2; ++z) {
        for (uint32 y = 0; y < 2; ++y) {
            SetAtlasVoxel(atlas, settings, 0, 0, y, z, 255);
            SetAtlasVoxel(atlas, settings, 0, 1, y, z, 255);
            setRadiance(0, y, z, 1.0f, 0.0f);
            setRadiance(1, y, z, 0.0f, 1.0f);
        }
    }

    uint32 table[128];
    for (uint32& texel : table) {
        texel = render::VoxelNoBrick;
    }

    table[0] = 0;
    const IntVec3 origins[2] = {IntVec3(0, 0, 0), IntVec3(0, 0, 0)};
    render::VoxelOpacitySource source{settings, Span<const uint32>(table, 128), atlas.View(),
                                      Span<const IntVec3>(origins, 2)};
    Array<float> directional(allocator);
    REQUIRE(directional.TryResize(render::VoxelDirectionalTexelCount(settings) * 4));
    REQUIRE(render::BuildVoxelDirectionalReference(source, radiance.View(), directional.View()));
    const auto value = [&](uint32 face, usize channel) noexcept {
        return directional[render::VoxelDirectionalIndex(settings, 1, face, IntVec3(0, 0, 0)) * 4 +
                           channel];
    };
    CHECK(value(0, 0) == 1.0f && value(0, 1) == 0.0f && value(0, 3) == 1.0f);
    CHECK(value(1, 0) == 0.0f && value(1, 1) == 1.0f && value(1, 3) == 1.0f);
    CHECK(value(2, 0) == 0.5f && value(2, 1) == 0.5f && value(2, 3) == 1.0f);

    source.directional = directional.View();
    Vec3d color;
    const Vec3d center(10.0, 10.0, 10.0);
    CHECK(render::SampleVoxelDirectionalColor(source, 1, center, Vec3d(1, 0, 0), color) == 1.0);
    CHECK(color.x == 1.0 && color.y == 0.0);
    CHECK(render::SampleVoxelDirectionalColor(source, 1, center, Vec3d(-1, 0, 0), color) == 1.0);
    CHECK(color.x == 0.0 && color.y == 1.0);
    CHECK(render::SampleVoxelDirectionalColor(source, 1, center, Vec3d(1, 1, 0), color) == 1.0);
    CHECK(math::Abs(color.x - 0.75) < 1.0e-12 && math::Abs(color.y - 0.25) < 1.0e-12);
    CHECK(render::SampleVoxelDirectionalColor(source, 1, Vec3d(650.0, 10.0, 10.0), Vec3d(1, 0, 0),
                                              color) == -1.0);
    CHECK(render::SampleVoxelDirectionalColor(source, 0, center, Vec3d(1, 0, 0), color) == -1.0);

    // 앞 판(x = 0)을 비우면 +X 면도 뒤 판(초록)이 보인다.
    for (uint32 z = 0; z < 2; ++z) {
        for (uint32 y = 0; y < 2; ++y) {
            SetAtlasVoxel(atlas, settings, 0, 0, y, z, 0);
            setRadiance(0, y, z, 0.0f, 0.0f);
        }
    }

    REQUIRE(render::BuildVoxelDirectionalReference(source, radiance.View(), directional.View()));
    CHECK(value(0, 0) == 0.0f && value(0, 1) == 1.0f && value(0, 3) == 1.0f);
}

// GI 요청은 계획 14.3절 순서에서 다음 쓸 수 있는 방식으로 내려간다: VoxelConeTracing을 쓸 수 있으면
// Radia·RayTraced 요청이 그것이 되고, 장치가 못 하면 사유 NoDeviceSupport로 None이 된다.
TEST(VoxelConeTracing_LoweringOrder) {
    using render::DynamicGiMethod;
    using render::IndirectLightingLowering;
    render::PostSettings post;
    render::IndirectLightingCaps caps;
    caps.voxelConeTracingImplemented = true;
    caps.voxelConeTracingDevice = true;
    post.dynamicGlobalIlluminationMethod = DynamicGiMethod::Radia;
    render::IndirectLightingResolution resolved =
        render::ResolveIndirectLightingMethods(post, render::RenderPath::Deferred, caps);
    CHECK(resolved.gi == DynamicGiMethod::VoxelConeTracing &&
          resolved.giLowering == IndirectLightingLowering::NotImplemented);
    post.dynamicGlobalIlluminationMethod = DynamicGiMethod::RayTraced;
    resolved = render::ResolveIndirectLightingMethods(post, render::RenderPath::Deferred, caps);
    CHECK(resolved.gi == DynamicGiMethod::VoxelConeTracing &&
          resolved.giLowering == IndirectLightingLowering::NotImplemented);
    post.dynamicGlobalIlluminationMethod = DynamicGiMethod::VoxelConeTracing;
    resolved = render::ResolveIndirectLightingMethods(post, render::RenderPath::Deferred, caps);
    CHECK(resolved.gi == DynamicGiMethod::VoxelConeTracing &&
          resolved.giLowering == IndirectLightingLowering::None);
    caps.voxelConeTracingDevice = false;
    resolved = render::ResolveIndirectLightingMethods(post, render::RenderPath::Deferred, caps);
    CHECK(resolved.gi == DynamicGiMethod::None &&
          resolved.giLowering == IndirectLightingLowering::NoDeviceSupport);
    // 구현 전(지금 기본)은 NotImplemented로 None이다.
    resolved = render::ResolveIndirectLightingMethods(post, render::RenderPath::Deferred,
                                                      render::IndirectLightingCaps{});
    CHECK(resolved.gi == DynamicGiMethod::None &&
          resolved.giLowering == IndirectLightingLowering::NotImplemented);
}

// VC7a(36.4e절): 반투명 볼륨 froxel 격자는 slice(z) = log2(z × 0.01 + 1) × 4(끝 거리 8000 cm →
// 26)이고 역함수와 왕복한다. 격자는 ceil(크기 / 32)다. 셀 irradiance는 축 cone 여섯의 radiance 합 ×
// π / 6이라 아래만 radiance 바닥이면 −Z cone 하나의 몫이다.
TEST(VoxelConeTracing_TranslucencyVolume) {
    CHECK(render::VoxelTranslucencySliceOf(0.0) == 0.0);
    CHECK(math::Abs(render::VoxelTranslucencySliceDepth(4.0) - 100.0) < 1.0e-9);
    const double endSlice = render::VoxelTranslucencySliceOf(render::VoxelTranslucencyEndDistance);
    CHECK(endSlice > render::VoxelTranslucencySliceCount - 1.0 &&
          endSlice <= static_cast<double>(render::VoxelTranslucencySliceCount));
    const double depths[] = {0.0, 9.0, 100.0, 1234.5, 8000.0};
    for (const double depth : depths) {
        CHECK(
            math::Abs(render::VoxelTranslucencySliceDepth(render::VoxelTranslucencySliceOf(depth)) -
                      depth) < 1.0e-6 * (1.0 + depth));
    }

    CHECK(render::VoxelTranslucencyGridSize(IntVec2(1280, 720)) == IntVec2(40, 23));
    CHECK(render::VoxelTranslucencyGridSize(IntVec2(33, 1)) == IntVec2(2, 1));
    CHECK(render::VoxelTranslucencyGridSize(IntVec2(0, 64)) == IntVec2(0, 2));

    render::VoxelConeTracingSettings settings;
    settings.levels = 1;
    settings.pagesPerAxis = 4;
    settings.minVoxelSize = 10.0f;
    SystemAllocator allocator;
    Array<uint8> atlas(allocator);
    Array<uint8> radiance(allocator);
    REQUIRE(atlas.TryResize(128u * 128u * 128u * 4u));
    REQUIRE(radiance.TryResize(128u * 128u * 128u * 8u));
    for (usize index = 0; index < atlas.Size(); ++index) {
        atlas[index] = 0;
    }

    for (usize index = 0; index < radiance.Size(); ++index) {
        radiance[index] = 0;
    }

    uint32 table[64];
    for (uint32& texel : table) {
        texel = render::VoxelNoBrick;
    }

    // z 페이지 0의 열여섯 페이지가 brick 0–15이고 voxel z 0–9(z < 100 cm)가 불투명·radiance (2, 1,
    // 0.5)다.
    const uint16 color[3] = {Float16::FromFloat(2.0f).bits, Float16::FromFloat(1.0f).bits,
                             Float16::FromFloat(0.5f).bits};
    for (uint32 page = 0; page < 16; ++page) {
        table[page] = page;
        const IntVec3 origin = render::VoxelBrickOrigin(settings, page);
        for (uint32 z = 0; z < 10; ++z) {
            for (uint32 y = 0; y < 16; ++y) {
                for (uint32 x = 0; x < 16; ++x) {
                    SetAtlasVoxel(atlas, settings, page, x, y, z, 255);
                    const usize texel =
                        (static_cast<usize>(origin.z + z) * 128u + (origin.y + y)) * 128u +
                        (origin.x + x);
                    for (usize channel = 0; channel < 3; ++channel) {
                        memcpy(radiance.Data() + texel * 8 + channel * 2, &color[channel], 2);
                    }
                }
            }
        }
    }

    const IntVec3 origins[1] = {IntVec3(0, 0, 0)};
    const render::VoxelOpacitySource source{settings, Span<const uint32>(table, 64), atlas.View(),
                                            Span<const IntVec3>(origins, 1)};
    const Vec3d position(320.0, 320.0, 150.0);
    Vec3d down;
    Vec3d up;
    (void)render::TraceVoxelConeLight(source, radiance.View(), position, Vec3d(0, 0, -1), down);
    (void)render::TraceVoxelConeLight(source, radiance.View(), position, Vec3d(0, 0, 1), up);
    const Vec3d irradiance =
        render::TraceVoxelTranslucencyIrradiance(source, radiance.View(), position);
    CHECK(down.x > 1.0 && up.x == 0.0);
    CHECK(irradiance.x > 0.0 && irradiance.x < down.x);
    CHECK(math::Abs(irradiance.x * 2.0 - irradiance.y * 4.0) < 1.0e-9 * irradiance.x);
    // 옆 cone 넷은 축 위만 표본해 바닥에 닿지 않는다(높이 300 — −Z cone 걸음이 z 57에서 바닥을
    // 표본한다). 그러면 −Z 몫만이다.
    const Vec3d high(320.0, 320.0, 300.0);
    Vec3d highDown;
    (void)render::TraceVoxelConeLight(source, radiance.View(), high, Vec3d(0, 0, -1), highDown);
    const Vec3d highIrradiance =
        render::TraceVoxelTranslucencyIrradiance(source, radiance.View(), high);
    CHECK(highDown.x > 0.0);
    CHECK(math::Abs(highIrradiance.x - highDown.x * math::Pi<double> / 6.0) <=
          1.0e-12 + 1.0e-9 * highDown.x);
    // radiance가 없으면 0이다.
    const Vec3d dark =
        render::TraceVoxelTranslucencyIrradiance(source, Span<const uint8>(), position);
    CHECK(dark.x == 0.0 && dark.y == 0.0 && dark.z == 0.0);
}

// VC7b(36.4e절): 회전각은 n × golden angle mod 2π이고, 고리 한 칸(2π / 5)만큼 돌리면 고리 cone이 한
// 칸씩 밀린다(법선 cone·가중은 그대로).
TEST(VoxelConeTracing_TemporalRotation) {
    const double turn = 2.0 * math::Pi<double>;
    CHECK(render::VoxelTemporalRotation(0) == 0.0);
    CHECK(math::Abs(render::VoxelTemporalRotation(1) - render::VoxelTemporalGoldenAngle) < 1.0e-12);
    for (uint32 frame = 0; frame < 64; ++frame) {
        const double angle = render::VoxelTemporalRotation(frame);
        CHECK(angle >= 0.0 && angle < turn);
    }

    const Vec3d raw(0.3, -0.4, 0.866);
    const Vec3d normal = raw * (1.0 / raw.Length());
    Vec3d base[render::VoxelConeCount];
    Vec3d rotated[render::VoxelConeCount];
    double baseWeights[render::VoxelConeCount];
    double rotatedWeights[render::VoxelConeCount];
    render::VoxelConeDirections(normal, base, baseWeights);
    render::VoxelConeDirections(normal, rotated, rotatedWeights,
                                turn / static_cast<double>(render::VoxelConeCount - 1));
    CHECK((rotated[0] - base[0]).Length() < 1.0e-12);
    for (uint32 ring = 1; ring < render::VoxelConeCount; ++ring) {
        const uint32 next = ring + 1 < render::VoxelConeCount ? ring + 1 : 1;
        CHECK((rotated[ring] - base[next]).Length() < 1.0e-9);
        CHECK(rotatedWeights[ring] == baseWeights[ring]);
    }
}

// 태양 그림자 맵 가시성(36.6e절 BW5e — 셰이더 VoxelSunVisibility와 같은 식): 바로 위 태양, 창
// 중심의 voxel(법선 +Z, 깊이 축 z). 맵이 모두 비면 1, 모두 가리면 0, 광원 공간 x 반쪽을 가리면
// 0.5(점 16개 중 8개 — voxel 중심이 texel 경계), 기울어진 법선은 voxel 밖 점을 빼고 남은 점만 본다,
// 맵 밖· 맵 없는 단계·축 없음·남은 점 없음은 −1이다.
TEST(VoxelConeTracing_SunShadowVisibility) {
    const render::VoxelConeTracingSettings voxels;
    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    sun.direction = Vec3d(0.0, 0.0, 1.0);
    sun.tangent = Vec3d(0.0, 1.0, 0.0);
    const Vec3d camera(0.0, 0.0, 0.0);
    render::ShadowViewSetup setup = render::MakeVoxelSunShadow(sun, 0, 0, 0, voxels, camera);
    setup.placed = true;
    const uint32 atlasSize = setup.tileResolution;
    const render::VoxelSunLevel levels[] = {render::MakeVoxelSunLevel(setup, camera)};
    REQUIRE(levels[0].resolution == setup.innerResolution && levels[0].resolution % 2 == 0);
    SystemAllocator allocator;
    Array<float> depth(allocator);
    REQUIRE(depth.TryResize(static_cast<usize>(atlasSize) * atlasSize));
    const auto fill = [&](float value, uint32 fromX) noexcept {
        for (uint32 y = 0; y < atlasSize; ++y) {
            for (uint32 x = 0; x < atlasSize; ++x) {
                depth[static_cast<usize>(y) * atlasSize + x] = x >= fromX ? value : 1.0f;
            }
        }
    };
    render::VoxelSunShadowSource source;
    source.depth = depth.View();
    source.atlasSize = atlasSize;
    source.levels = Span<const render::VoxelSunLevel>(levels, 1);
    source.lightIndex = 0;
    const double voxel = render::VoxelSizeOfLevel(voxels, 0);
    const Vec3d center(0.0, 0.0, voxel * 0.5);
    const Vec3d up(0.0, 0.0, 1.0);
    fill(1.0f, 0);
    CHECK(render::VoxelSunVisibilityReference(source, 0, center, up, 2, 0.5, voxel) == 1.0);
    fill(0.0f, 0);
    CHECK(render::VoxelSunVisibilityReference(source, 0, center, up, 2, 0.5, voxel) == 0.0);
    // 광원 축 x = −world x다: 안쪽 영역 오른쪽 반(world x < 0)만 가린다.
    fill(0.0f, levels[0].innerX + levels[0].resolution / 2);
    CHECK(render::VoxelSunVisibilityReference(source, 0, center, up, 2, 0.5, voxel) == 0.5);

    // 기울어진 법선(깊이 0): u = x 성분이 양인 점은 voxel 밖으로 빠지고 남은 점만 본다.
    const Vec3d tilted(0.6, 0.0, 0.8);
    fill(1.0f, 0);
    CHECK(render::VoxelSunVisibilityReference(source, 0, center, tilted, 2, 0.0, voxel) == 1.0);
    fill(0.0f, 0);
    CHECK(render::VoxelSunVisibilityReference(source, 0, center, tilted, 2, 0.0, voxel) == 0.0);

    fill(1.0f, 0);
    const Vec3d far(1.0e6, 0.0, voxel * 0.5);
    CHECK(render::VoxelSunVisibilityReference(source, 0, far, up, 2, 0.5, voxel) == -1.0);
    CHECK(render::VoxelSunVisibilityReference(source, 1, center, up, 2, 0.5, voxel) == -1.0);
    CHECK(render::VoxelSunVisibilityReference(source, 0, center, up, render::VoxelSurfaceAxisNone,
                                              0.5, voxel) == -1.0);
    CHECK(render::VoxelSunVisibilityReference(source, 0, center, up, 2, 2.0, voxel) == -1.0);
    const render::VoxelSunLevel missing[] = {render::VoxelSunLevel{}};
    render::VoxelSunShadowSource empty = source;
    empty.levels = Span<const render::VoxelSunLevel>(missing, 1);
    CHECK(render::VoxelSunVisibilityReference(empty, 0, center, up, 2, 0.5, voxel) == -1.0);
}

} // namespace voxel_cone_tracing_tests_file

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/IndirectLighting.h>
#include <Renderer/VoxelConeTracing.h>
#include <TestSupport/Test.h>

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
    clipmap.TakeUpdates(8, updates);
    CHECK(updates.IsEmpty());
    clipmap.MarkDirty(Vec3d(-100.0, 0.0, 0.0), Vec3d(30.0, 30.0, 30.0));
    CHECK(clipmap.IsDirty(0, IntVec3(0, 0, 0)) && !clipmap.IsDirty(0, IntVec3(-1, 0, 0)));
    clipmap.TakeUpdates(8, updates);
    REQUIRE(updates.Size() == 2);
    CHECK(updates[0].brick == 0 && updates[1].level == 1 && updates[1].brick == 2);

    // 점유가 풀린 페이지는 brick을 돌려준다.
    clipmap.Update(Vec3d(0.0, 0.0, 0.0), Span<const render::VoxelBounds>(occupied, 1));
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
        render::ResolveIndirectLightingMethods(post, caps);
    CHECK(resolved.gi == DynamicGiMethod::VoxelConeTracing &&
          resolved.giLowering == IndirectLightingLowering::NotImplemented);
    post.dynamicGlobalIlluminationMethod = DynamicGiMethod::RayTraced;
    resolved = render::ResolveIndirectLightingMethods(post, caps);
    CHECK(resolved.gi == DynamicGiMethod::VoxelConeTracing &&
          resolved.giLowering == IndirectLightingLowering::NoRayScene);
    post.dynamicGlobalIlluminationMethod = DynamicGiMethod::VoxelConeTracing;
    resolved = render::ResolveIndirectLightingMethods(post, caps);
    CHECK(resolved.gi == DynamicGiMethod::VoxelConeTracing &&
          resolved.giLowering == IndirectLightingLowering::None);
    caps.voxelConeTracingDevice = false;
    resolved = render::ResolveIndirectLightingMethods(post, caps);
    CHECK(resolved.gi == DynamicGiMethod::None &&
          resolved.giLowering == IndirectLightingLowering::NoDeviceSupport);
    // 구현 전(지금 기본)은 NotImplemented로 None이다.
    resolved = render::ResolveIndirectLightingMethods(post, render::IndirectLightingCaps{});
    CHECK(resolved.gi == DynamicGiMethod::None &&
          resolved.giLowering == IndirectLightingLowering::NotImplemented);
}

} // namespace voxel_cone_tracing_tests_file

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector4.h>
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

// 분리축 판정: 상자를 지나는 삼각형은 겹치고, 평면이 상자 밖이거나 모서리 축으로 떨어진 삼각형은
// 겹치지 않으며, 면에 닿는 삼각형은 겹침이지만 경계 표지가 선다.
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

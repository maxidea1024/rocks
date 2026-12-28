#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderHeterogeneousVolumeDesc.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/SceneChangeList.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/HeterogeneousVolume.h>
#include <Renderer/HeterogeneousVolumeAvsm.h>
#include <Renderer/HeterogeneousVolumeShadow.h>
#include <Renderer/HeterogeneousVolumeVoxelGrid.h>
#include <Renderer/RenderHeterogeneousVolumeTable.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererSettings.h>
#include <TestSupport/Test.h>

// HV7b1·HV7b2 시험이다(Docs/Design/Renderer 47.5f절): 격자 CVar·판정, 격자 정하기(볼륨 고르기·
// bounds·최소 voxel·top 해상도), CPU 참조 만들기(칸 pack·Morton·half·할당·래스터·균질 합치기·두
// 볼륨 합·넘침·표본), 격자 면 설정과 격자 행진 list, majorant 격자, 디버그 보기 참조(DDA·표본
// 행진)다. GPU 결과는 Sandbox self-test 장면이 본다.
namespace rocks::test {

namespace heterogeneous_volume_voxel_grid_tests_file {

using platform::PlatformMath;
using render::HeterogeneousVolumeBounds;
using render::HeterogeneousVolumeGridReference;
using render::HeterogeneousVolumeGridReferenceView;
using render::HeterogeneousVolumeGridReferenceVolume;
using render::HeterogeneousVolumeReferenceMedium;
using render::HeterogeneousVolumeSettings;
using render::HeterogeneousVolumeViewItem;
using render::HeterogeneousVolumeVoxelGrid;
using render::HeterogeneousVolumeVoxelGridSource;

bool GridNear(double actual, double expected, double tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

// 시험 view(원점, +X를 본다, 90°, 1280 × 720 — 픽셀 폭 p = 1 ÷ 640)다.
render::RenderView MakeGridView() noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = math::HalfPi<double>;
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(1280, 720);
    desc.bufferSize = IntVec2(1280, 720);
    return render::MakeRenderView(desc).Value();
}

// 행 row, world box(중심·반 크기 — 구 반경 |반 크기|), 최소 voxel의 시전 볼륨이다.
HeterogeneousVolumeViewItem MakeItem(uint32 row, const Vec3d& center, const Vec3d& extent,
                                     float minimumVoxelSize, bool castShadow = true) noexcept {
    HeterogeneousVolumeViewItem item;
    item.row = row;
    item.desc.castShadow = castShadow;
    item.desc.minimumVoxelSize = minimumVoxelSize;
    item.desc.localBoundsOrigin = Vec3(center);
    item.desc.localBoundsExtent = Vec3(extent);
    item.worldBounds = HeterogeneousVolumeBounds{center, extent, extent.Length()};
    return item;
}

// 격자 하나를 정한다(view 하나).
HeterogeneousVolumeVoxelGrid& Setup(HeterogeneousVolumeVoxelGrid& grid,
                                    const HeterogeneousVolumeSettings& settings,
                                    const render::RenderView& view,
                                    const render::HeterogeneousVolumeView& volumes) noexcept {
    const HeterogeneousVolumeVoxelGridSource sources[] = {{&view, &volumes}};
    CHECK(render::SetupHeterogeneousVolumeVoxelGrid(
        settings, Span<const HeterogeneousVolumeVoxelGridSource>(sources, 1), grid));
    return grid;
}

// 참조 시험 격자다: world [0, 8]³, top 2³, bottom 4, 균질 문턱 threshold, bottom voxel 수 voxels.
void MakeBuildGrid(HeterogeneousVolumeVoxelGrid& grid, bool indirection, float threshold,
                   uint64 voxels) noexcept {
    grid.boundsMin = Vec3d(0.0, 0.0, 0.0);
    grid.boundsMax = Vec3d(8.0, 8.0, 8.0);
    grid.minimumVoxelSize = 1.0f;
    grid.topResolution = IntVec3(2, 2, 2);
    grid.options = render::HeterogeneousVolumeVoxelGridOptions{};
    grid.options.indirection = indirection;
    grid.options.homogeneousThreshold = threshold;
    grid.options.bottomVoxelCount = voxels;
}

// 만들기 view 하나다(평면 0 — 모든 칸이 frustum 안, p = 0 — 크기는 볼륨 최소 voxel·안 최소).
HeterogeneousVolumeGridReferenceView FlatView() noexcept {
    HeterogeneousVolumeGridReferenceView view;
    for (Vector4<double>& plane : view.planes) {
        plane = Vector4<double>(0.0, 0.0, 0.0, 0.0);
    }

    view.forward = Vec3d(1.0, 0.0, 0.0);
    return view;
}

HeterogeneousVolumeReferenceMedium Medium(const Vec3& extinction) noexcept {
    HeterogeneousVolumeReferenceMedium medium;
    medium.extinction = extinction;
    medium.albedo = Vec3(0.5f, 0.5f, 0.5f);
    medium.emission = Vec3(1.0f, 0.0f, 0.0f);
    return medium;
}

// 상수 매질(σ = 0.5)이다.
HeterogeneousVolumeReferenceMedium Constant(const Vec3&, const void*) noexcept {
    return Medium(Vec3(0.5f, 0.5f, 0.5f));
}

// x 경사 매질(σ = 0.25x + 0.1)이다.
HeterogeneousVolumeReferenceMedium Gradient(const Vec3& local, const void*) noexcept {
    const float value = 0.25f * local.x + 0.1f;
    return Medium(Vec3(value, value, value));
}

// 1이되 x < 1·y < 1·z < *context인 voxel(z 중심 0.5, 1.5, …)만 0인 매질이다(빈 voxel 수 조절).
HeterogeneousVolumeReferenceMedium Holes(const Vec3& local, const void* context) noexcept {
    const float limit = *static_cast<const float*>(context);
    const bool hole = local.x < 1.0f && local.y < 1.0f && local.z < limit;
    return Medium(hole ? Vec3(0.0f, 0.0f, 0.0f) : Vec3(1.0f, 1.0f, 1.0f));
}

// 참조 격자를 만든다(원점 0, view 하나).
void Build(const HeterogeneousVolumeVoxelGrid& grid,
           Span<const HeterogeneousVolumeGridReferenceVolume> volumes,
           HeterogeneousVolumeGridReference& out) noexcept {
    const HeterogeneousVolumeGridReferenceView views[] = {FlatView()};
    REQUIRE(render::BuildHeterogeneousVolumeGridReference(
        grid, Vec3d(0.0, 0.0, 0.0), Span<const HeterogeneousVolumeGridReferenceView>(views, 1),
        volumes, out));
}

float SampleX(const HeterogeneousVolumeVoxelGrid& grid,
              const HeterogeneousVolumeGridReference& reference, const Vec3d& at) noexcept {
    return render::SampleHeterogeneousVolumeGridReference(grid, reference, at).x;
}

// list 노드 수(노드 0에서 next를 따라간다)다.
uint32 NodeCount(const render::HeterogeneousVolumeAvsmList& list) noexcept {
    uint32 count = 0;
    for (uint32 index = 0; index != render::HeterogeneousVolumeAvsmNull &&
                           count < 2 * render::HeterogeneousVolumeAvsmMaxSampleCount;
         index = render::HeterogeneousVolumeAvsmNodeNext(list, index)) {
        ++count;
    }

    return count;
}

Vec3d GridProject(const render::HeterogeneousVolumeShadowFace& face,
                  const Vec3d& translated) noexcept {
    const Vec4d q = face.translatedWorldToShadow.TransformVector4(Vec4d::Point(translated));
    return Vec3d(q.x / q.w, q.y / q.w, q.z / q.w);
}

// 광선(start, 단위 direction, t ≥ 0)이 box [low, high] 안을 지나는 길이다(slab).
double BoxLength(const Vec3d& start, const Vec3d& direction, const Vec3d& low,
                 const Vec3d& high) noexcept {
    const double from[] = {start.x, start.y, start.z};
    const double along[] = {direction.x, direction.y, direction.z};
    const double lows[] = {low.x, low.y, low.z};
    const double highs[] = {high.x, high.y, high.z};
    double t0 = 0.0;
    double t1 = 1.0e30;
    for (int axis = 0; axis < 3; ++axis) {
        if (along[axis] == 0.0) {
            if (from[axis] < lows[axis] || from[axis] > highs[axis]) {
                return 0.0;
            }

            continue;
        }

        const double a = (lows[axis] - from[axis]) / along[axis];
        const double b = (highs[axis] - from[axis]) / along[axis];
        t0 = math::Max(t0, math::Min(a, b));
        t1 = math::Min(t1, math::Max(a, b));
    }

    return t1 > t0 ? t1 - t0 : 0.0;
}

Vec3d Unit(const Vec3d& value) noexcept {
    return value / value.Length();
}

} // namespace heterogeneous_volume_voxel_grid_tests_file

using namespace heterogeneous_volume_voxel_grid_tests_file;

// CVar 기본값(UE 같은 값)·대입, 판정(pipeline 1), 격자 옵션 clamp·int 변환·bottom voxel 수, 볼륨
// 최소 voxel(0.001 하한)이다.
TEST(Renderer_HeterogeneousVolumeVoxelGridSettings) {
    {
        test::config::ConfigFixture fixture(test::config::DevelopmentRules());
        config::ConfigContext& context = fixture.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        const HeterogeneousVolumeSettings volume = render::HeterogeneousVolumeSettingsFromCVars();
        CHECK(volume.shadowPipeline == 0 && volume.shadowGridStepSize == 2.0f &&
              volume.shadowShadingRate == 1.0f && volume.shadowOutOfFrustumShadingRate == 2 &&
              !volume.shadowGridJitter);
        CHECK(volume.orthoGrid && volume.orthoGridMaxBottomLevelMemoryMb == 128 &&
              volume.gridBottomLevelResolution == 4 && volume.gridHomogeneousAggregation &&
              volume.gridHomogeneousThreshold == 1.0e-3f);
        CHECK(volume.gridIndirection && volume.gridIndirectionResolution == 4 &&
              volume.gridMinVoxelSizeInFrustum == 0.1f &&
              volume.gridMinVoxelSizeOutsideFrustum == 100.0f);
        CHECK(!render::HeterogeneousVolumeShadowPipelineGrid(volume));
        const render::HeterogeneousVolumeVoxelGridOptions options =
            render::HeterogeneousVolumeVoxelGridOptionsOf(volume);
        // 128 MB ÷ 8 byte(UE sizeof(FVectorGridData))다.
        CHECK(options.bottomVoxelCount == 16000000u && options.shadingRateOutOfFrustum == 2.0f);
    }

    test::config::ConfigFixture fixture(test::config::DevelopmentRules());
    config::ConfigContext& context = fixture.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    const char* const assignments[][2] = {
        {"render.heterogeneous_volumes.shadows.pipeline", "1"},
        {"render.heterogeneous_volumes.shadows.step_size", "0.001"},
        {"render.heterogeneous_volumes.shadows.shading_rate", "0.01"},
        {"render.heterogeneous_volumes.shadows.out_of_frustum_shading_rate", "0"},
        {"render.heterogeneous_volumes.shadows.jitter", "1"},
        {"render.heterogeneous_volumes.ortho_grid", "0"},
        {"render.heterogeneous_volumes.ortho_grid.max_bottom_level_memory_in_megabytes", "0"},
        {"render.heterogeneous_volumes.tessellation.bottom_level_grid.resolution", "9"},
        {"render.heterogeneous_volumes.tessellation.bottom_level_grid.homogeneous_aggregation",
         "0"},
        {"render.heterogeneous_volumes.tessellation.indirection_grid", "0"},
        {"render.heterogeneous_volumes.tessellation.indirection_grid.resolution", "0"},
        {"render.heterogeneous_volumes.tessellation.minimum_voxel_size_in_frustum", "0"},
        {"render.heterogeneous_volumes.tessellation.minimum_voxel_size_outside_frustum", "0"}};
    for (const auto& assignment : assignments) {
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                      assignment[1]));
    }

    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    const HeterogeneousVolumeSettings volume = render::HeterogeneousVolumeSettingsFromCVars();
    CHECK(volume.shadowPipeline == 1 && volume.shadowGridJitter && !volume.orthoGrid &&
          !volume.gridHomogeneousAggregation && !volume.gridIndirection);
    CHECK(render::HeterogeneousVolumeShadowPipelineGrid(volume));
    const render::HeterogeneousVolumeVoxelGridOptions options =
        render::HeterogeneousVolumeVoxelGridOptionsOf(volume);
    CHECK(!options.orthoGrid && options.jitter && !options.homogeneousAggregation &&
          !options.indirection);
    CHECK(options.stepSize == 0.01f && options.shadingRateInFrustum == 0.1f &&
          options.shadingRateOutOfFrustum == 0.1f);
    CHECK(options.minVoxelSizeInFrustum == 0.01f && options.minVoxelSizeOutsideFrustum == 0.01f);
    // 해상도 clamp 1–4, 메모리 하한 1 MB(125000 voxel)다.
    CHECK(options.bottomLevelResolution == 4 && options.indirectionResolution == 1 &&
          options.bottomVoxelCount == 125000u);

    // 판정은 clamp(0, 1)이다.
    HeterogeneousVolumeSettings settings;
    settings.shadowPipeline = 7;
    CHECK(render::HeterogeneousVolumeShadowPipelineGrid(settings));
    settings.shadowPipeline = -1;
    CHECK(!render::HeterogeneousVolumeShadowPipelineGrid(settings));

    // 볼륨 최소 voxel: min축(2·반 크기 ÷ 해상도), 하한 0.001이다.
    CHECK(render::HeterogeneousVolumeMinimumVoxelSize(Vec3d(64.0, 32.0, 16.0),
                                                      IntVec3(128, 64, 8)) == 1.0f);
    CHECK(render::HeterogeneousVolumeMinimumVoxelSize(Vec3d(1.0e-4, 1.0, 1.0),
                                                      IntVec3(128, 1, 1)) == 0.001f);
}

// 격자 정하기: 빈 목록·ortho 격자 끔 → 빈 격자, castShadow 끈 볼륨 제외·첫 등장 순서, bounds 합,
// g(frustum 안 rate × 거리 × p, 밖 rate, 볼륨 최소 voxel, 안 최소 하한), R_top(c = 4·4, 끔 4,
// clamp 128·256), 원점·만들기 view 값이다.
TEST(Renderer_HeterogeneousVolumeVoxelGridSetup) {
    SystemAllocator allocator;
    const render::RenderView view = MakeGridView();
    HeterogeneousVolumeSettings settings;
    settings.shadowPipeline = 1;
    render::HeterogeneousVolumeView volumes(allocator);
    HeterogeneousVolumeVoxelGrid grid(allocator);
    CHECK(Setup(grid, settings, view, volumes).IsEmpty());

    // 앞 1000(구 반경 √3·100)에 볼륨 하나, castShadow 끈 볼륨 하나다.
    const Vec3d extent(100.0, 100.0, 100.0);
    REQUIRE(volumes.volumes.TryPushBack(MakeItem(4, Vec3d(1000.0, 0.0, 0.0), extent, 1.0f)));
    REQUIRE(volumes.volumes.TryPushBack(MakeItem(5, Vec3d(0.0, 3000.0, 0.0), extent, 1.0f, false)));
    Setup(grid, settings, view, volumes);
    REQUIRE(!grid.IsEmpty() && grid.volumes.Size() == 1 && grid.volumes[0].row == 4);
    CHECK(GridNear(grid.boundsMin.x, 900.0, 1.0e-9) && GridNear(grid.boundsMax.y, 100.0, 1.0e-9));
    // g = (1000 − 173.205) ÷ 640(rate 1)이고 R = ceil(200 ÷ (16 g)) = 10이다.
    const double distance = 1000.0 - extent.Length();
    CHECK(GridNear(grid.minimumVoxelSize, distance / 640.0, 1.0e-4));
    CHECK(grid.topResolution == IntVec3(10, 10, 10));
    REQUIRE(grid.views.Size() == 1);
    CHECK(grid.origin == view.cameraLocation);
    CHECK(GridNear(grid.views[0].pixelWidth, 1.0 / 640.0, 1.0e-12));
    CHECK(GridNear(grid.views[0].forward.x, 1.0, 1.0e-9));

    // indirection 끔이면 c = 4다(R = ceil(200 ÷ (4 g)) = 39).
    settings.gridIndirection = false;
    CHECK(Setup(grid, settings, view, volumes).topResolution == IntVec3(39, 39, 39));
    settings.gridIndirection = true;

    // 볼륨 최소 voxel이 크면 그 값이다(R = ceil(200 ÷ 800) = 1).
    volumes.volumes[0].desc.minimumVoxelSize = 50.0f;
    Setup(grid, settings, view, volumes);
    CHECK(grid.minimumVoxelSize == 50.0f && grid.topResolution == IntVec3(1, 1, 1));

    // 뒤(frustum 밖)면 rate 2이고 안 최소 하한이 없다(R = ceil(200 ÷ (16·2g)) = 5).
    volumes.volumes[0] = MakeItem(4, Vec3d(-1000.0, 0.0, 0.0), extent, 1.0f);
    Setup(grid, settings, view, volumes);
    CHECK(GridNear(grid.minimumVoxelSize, 2.0 * distance / 640.0, 1.0e-4));
    CHECK(grid.topResolution == IntVec3(5, 5, 5));

    // 가까우면 안 최소(0.1) 하한이다(R = ceil(20 ÷ 1.6) = 13).
    volumes.volumes[0] = MakeItem(4, Vec3d(50.0, 0.0, 0.0), Vec3d(10.0, 10.0, 10.0), 0.01f);
    Setup(grid, settings, view, volumes);
    CHECK(GridNear(grid.minimumVoxelSize, 0.1, 1.0e-7));
    CHECK(grid.topResolution == IntVec3(13, 13, 13));

    // 큰 격자는 (128, 128, 256)으로 자른다.
    volumes.volumes[0] =
        MakeItem(4, Vec3d(200000.0, 0.0, 0.0), Vec3d(100000.0, 100000.0, 100000.0), 0.01f);
    CHECK(Setup(grid, settings, view, volumes).topResolution == IntVec3(128, 128, 256));

    // ortho 격자 끔이면 빈 격자다.
    settings.orthoGrid = false;
    CHECK(Setup(grid, settings, view, volumes).IsEmpty());
    CHECK(grid.volumes.IsEmpty() && grid.views.IsEmpty());
}

// 경로 추적의 격자는 화면 밖의 볼륨과 castShadow를 끈 볼륨도 담고, 숨기거나 머티리얼이 없는 볼륨만
// 뺀다. 칸의 크기는 거리와 상관없다(Docs/Design/RayScene 13.8절).
TEST(Renderer_HeterogeneousVolumePathTracingGrid) {
    SystemAllocator allocator;
    render::RenderHeterogeneousVolumeTable table(allocator);
    const render::RenderView view = MakeGridView();
    HeterogeneousVolumeSettings settings;
    settings.orthoGrid = false;
    settings.gridMajorant = false;
    settings.gridMajorantMax = true;
    HeterogeneousVolumeVoxelGrid grid(allocator);
    REQUIRE(render::SetupHeterogeneousVolumePathTracingGrid(settings, table, view, 4.0f, grid));
    CHECK(grid.IsEmpty() && grid.volumes.IsEmpty() && grid.views.IsEmpty());

    render::RenderHeterogeneousVolumeAdd adds[4];
    const Vec3d places[] = {Vec3d(50000.0, 0.0, 0.0), Vec3d(-300.0, 0.0, 0.0),
                            Vec3d(0.0, 9000.0, 0.0), Vec3d(0.0, 0.0, 9000.0)};
    for (uint32 index = 0; index < 4; ++index) {
        adds[index].id = render::RenderHeterogeneousVolumeId{SlotHandle{index, 1}};
        adds[index].desc.localToWorld = Mat4d::Translation(places[index]);
        adds[index].desc.localBoundsExtent = Vec3(100.0f, 100.0f, 100.0f);
        adds[index].desc.minimumVoxelSize = 1.0f;
        adds[index].desc.material = render::RenderMaterialId{SlotHandle{1, 1}};
    }

    adds[1].desc.castShadow = false;
    adds[1].desc.minimumVoxelSize = 6.0f;
    adds[2].desc.visible = false;
    adds[3].desc.material = render::RenderMaterialId{};
    render::SceneChangeList changes;
    changes.heterogeneousVolumeAdds = adds;
    REQUIRE(table.Reserve(changes));
    table.Apply(changes);
    REQUIRE(render::SetupHeterogeneousVolumePathTracingGrid(settings, table, view, 5.0f, grid));
    REQUIRE(grid.volumes.Size() == 2 && grid.views.Size() == 1 && !grid.IsEmpty());
    CHECK(GridNear(grid.boundsMin.x, -400.0, 1.0e-6) &&
          GridNear(grid.boundsMax.x, 50100.0, 1.0e-6));
    CHECK(grid.minimumVoxelSize == math::Min(5.0f, settings.gridMinVoxelSizeOutsideFrustum));
    CHECK(grid.options.orthoGrid && grid.options.majorant && !grid.options.majorantMax);
    CHECK(grid.options.jitter == settings.jitter && grid.views[0].pixelWidth == 0.0);
    CHECK(grid.origin == view.cameraLocation);

    // 볼륨이 정한 크기는 설정보다 작아지지 않는 바닥이다.
    REQUIRE(render::SetupHeterogeneousVolumePathTracingGrid(settings, table, view, 0.5f, grid));
    CHECK(grid.minimumVoxelSize == 1.0f);

    // 같은 격자는 지문이 같고, 칸의 크기나 나누는 설정이 바뀌면 다르다.
    const uint64 contents = render::HeterogeneousVolumeVoxelGridContents(grid);
    REQUIRE(render::SetupHeterogeneousVolumePathTracingGrid(settings, table, view, 0.5f, grid));
    CHECK(render::HeterogeneousVolumeVoxelGridContents(grid) == contents);
    settings.jitter = !settings.jitter;
    REQUIRE(render::SetupHeterogeneousVolumePathTracingGrid(settings, table, view, 0.5f, grid));
    CHECK(render::HeterogeneousVolumeVoxelGridContents(grid) != contents);
    settings.jitter = !settings.jitter;
    REQUIRE(render::SetupHeterogeneousVolumePathTracingGrid(settings, table, view, 40.0f, grid));
    CHECK(render::HeterogeneousVolumeVoxelGridContents(grid) != contents);

    // 볼륨을 모두 빼면 다시 빈 격자다.
    const render::RenderHeterogeneousVolumeId removes[] = {adds[0].id, adds[1].id};
    render::SceneChangeList removal;
    removal.heterogeneousVolumeRemoves = removes;
    REQUIRE(table.Reserve(removal));
    table.Apply(removal);
    REQUIRE(render::SetupHeterogeneousVolumePathTracingGrid(settings, table, view, 4.0f, grid));
    CHECK(grid.IsEmpty() && grid.volumes.IsEmpty());
}

// CPU 참조 만들기: 칸 pack·Morton·half, 할당(r_i 정수 나눗셈·clamp 4·indirection 끔), 래스터(상수 →
// 균질 1칸 σ·√3 ÷ s 정확, 경사 → 64칸, 빈 voxel 4개 이상은 합치지 않음), 두 볼륨 합(해상도 다른
// 조합 — 47.5f절 결정), bottom 넘침, 표본(밖·빈 칸 0), jitter 거부다.
TEST(Renderer_HeterogeneousVolumeVoxelGridBuild) {
    SystemAllocator allocator;
    // 칸 값·Morton·half다.
    const uint32 cell = render::PackHeterogeneousVolumeGridCell(5u, 3u);
    CHECK(render::HeterogeneousVolumeGridCellIndex(cell) == 5u &&
          render::HeterogeneousVolumeGridCellResolution(cell) == 3u &&
          render::HeterogeneousVolumeGridCellAllocated(cell));
    CHECK(!render::HeterogeneousVolumeGridCellAllocated(render::PackHeterogeneousVolumeGridCell(
        render::HeterogeneousVolumeVoxelGridEmptyIndex, 4u)));
    CHECK(!render::HeterogeneousVolumeGridCellAllocated(
              render::HeterogeneousVolumeVoxelGridClearValue) &&
          render::HeterogeneousVolumeGridCellResolution(
              render::HeterogeneousVolumeVoxelGridClearValue) == 0u);
    CHECK(render::HeterogeneousVolumeMortonEncode3(IntVec3(1, 0, 0)) == 1u &&
          render::HeterogeneousVolumeMortonEncode3(IntVec3(0, 1, 0)) == 2u &&
          render::HeterogeneousVolumeMortonEncode3(IntVec3(0, 0, 1)) == 4u &&
          render::HeterogeneousVolumeMortonEncode3(IntVec3(3, 3, 3)) == 63u);
    CHECK(render::HeterogeneousVolumeMortonDecode3(
              render::HeterogeneousVolumeMortonEncode3(IntVec3(5, 2, 7))) == IntVec3(5, 2, 7));
    uint32 packed[2];
    render::PackHeterogeneousVolumeGridHalf3(Vec3(1.5f, -2.0f, 0.25f), packed);
    CHECK(render::UnpackHeterogeneousVolumeGridHalf3(packed[0], packed[1]) ==
          Vec3(1.5f, -2.0f, 0.25f));

    // 볼륨 [0, 4]³(local = world, s = √3 — 소멸 그대로)이다. 닫힌 겹침이라 칸 8개 모두 겹친다.
    const HeterogeneousVolumeViewItem item =
        MakeItem(0, Vec3d(2.0, 2.0, 2.0), Vec3d(2.0, 2.0, 2.0), 1.0f);
    HeterogeneousVolumeVoxelGrid grid(allocator);
    HeterogeneousVolumeGridReference reference(allocator);

    // 상수: 칸마다 크기 1 → r = 4, r_i = 4 ÷ 4 = 1, 균질 1칸(σ = 0.5, 발광 1, 산란 0.25)이다.
    MakeBuildGrid(grid, true, 1.0e-3f, 4096);
    const HeterogeneousVolumeGridReferenceVolume constant[] = {{&item, &Constant, nullptr}};
    Build(grid, Span<const HeterogeneousVolumeGridReferenceVolume>(constant, 1), reference);
    CHECK(reference.indirectionAllocated == 8 && reference.rasterTiles == 8 &&
          reference.bottomAllocated == 1);
    CHECK(render::HeterogeneousVolumeGridCellResolution(reference.top[0]) == 1u);
    CHECK(SampleX(grid, reference, Vec3d(1.0, 1.0, 1.0)) == 0.5f);
    CHECK(SampleX(grid, reference, Vec3d(3.9, 0.1, 2.0)) == 0.5f);
    CHECK(render::UnpackHeterogeneousVolumeGridHalf3(
              reference.emission[0], reference.emission[1]) == Vec3(1.0f, 0.0f, 0.0f));
    CHECK(
        render::UnpackHeterogeneousVolumeGridHalf3(reference.scattering[0], reference.scattering[1])
            .x == 0.25f);
    // 밖·σ가 0이라 할당하지 않은 칸은 0이다.
    CHECK(SampleX(grid, reference, Vec3d(9.0, 1.0, 1.0)) == 0.0f);
    CHECK(SampleX(grid, reference, Vec3d(6.0, 6.0, 6.0)) == 0.0f);

    // 경사: 64칸(자기 값)이다.
    const HeterogeneousVolumeGridReferenceVolume gradient[] = {{&item, &Gradient, nullptr}};
    Build(grid, Span<const HeterogeneousVolumeGridReferenceVolume>(gradient, 1), reference);
    CHECK(reference.bottomAllocated == 64);
    CHECK(GridNear(SampleX(grid, reference, Vec3d(0.5, 0.5, 0.5)), 0.225, 1.0e-3));
    CHECK(GridNear(SampleX(grid, reference, Vec3d(3.5, 2.5, 1.5)), 0.975, 1.0e-3));

    // 빈 voxel: 문턱을 크게 두면 3개는 합치고 4개는 합치지 않는다.
    MakeBuildGrid(grid, true, 1.0f, 4096);
    const float threeHoles = 3.0f;
    const float fourHoles = 4.0f;
    const HeterogeneousVolumeGridReferenceVolume three[] = {{&item, &Holes, &threeHoles}};
    Build(grid, Span<const HeterogeneousVolumeGridReferenceVolume>(three, 1), reference);
    CHECK(reference.bottomAllocated == 1);
    const HeterogeneousVolumeGridReferenceVolume four[] = {{&item, &Holes, &fourHoles}};
    Build(grid, Span<const HeterogeneousVolumeGridReferenceVolume>(four, 1), reference);
    CHECK(reference.bottomAllocated == 64);
    CHECK(SampleX(grid, reference, Vec3d(0.5, 0.5, 0.5)) == 0.0f);

    // 두 볼륨 합: 같은 해상도는 더한다(0.5 + 0.5).
    MakeBuildGrid(grid, true, 1.0e-3f, 4096);
    const HeterogeneousVolumeGridReferenceVolume twice[] = {{&item, &Constant, nullptr},
                                                            {&item, &Constant, nullptr}};
    Build(grid, Span<const HeterogeneousVolumeGridReferenceVolume>(twice, 2), reference);
    CHECK(reference.bottomAllocated == 1 && SampleX(grid, reference, Vec3d(1.0, 1.0, 1.0)) == 1.0f);
    // 64칸 뒤 균질 볼륨은 평균을 모든 칸에 더한다(0.225 + 0.5).
    const HeterogeneousVolumeGridReferenceVolume fineThenFlat[] = {{&item, &Gradient, nullptr},
                                                                   {&item, &Constant, nullptr}};
    Build(grid, Span<const HeterogeneousVolumeGridReferenceVolume>(fineThenFlat, 2), reference);
    CHECK(reference.bottomAllocated == 64);
    CHECK(GridNear(SampleX(grid, reference, Vec3d(0.5, 0.5, 0.5)), 0.725, 2.0e-3));
    // 1칸 뒤 경사 볼륨은 평균(0.6)을 더한다(0.5 + 0.6).
    const HeterogeneousVolumeGridReferenceVolume flatThenFine[] = {{&item, &Constant, nullptr},
                                                                   {&item, &Gradient, nullptr}};
    Build(grid, Span<const HeterogeneousVolumeGridReferenceVolume>(flatThenFine, 2), reference);
    CHECK(reference.bottomAllocated == 1);
    CHECK(GridNear(SampleX(grid, reference, Vec3d(3.5, 0.5, 0.5)), 1.1, 2.0e-3));

    // bottom 넘침: 64칸이 32 voxel에 들지 않으면 할당자 = 상한·빈 칸(표본 0)이다.
    MakeBuildGrid(grid, true, 1.0e-3f, 32);
    Build(grid, Span<const HeterogeneousVolumeGridReferenceVolume>(gradient, 1), reference);
    CHECK(reference.bottomAllocated == 32);
    CHECK(SampleX(grid, reference, Vec3d(0.5, 0.5, 0.5)) == 0.0f);

    // indirection 끔: 칸 해상도 = clamp(r, 1, 4), 균질이면 (b, 1)이다.
    MakeBuildGrid(grid, false, 1.0e-3f, 4096);
    Build(grid, Span<const HeterogeneousVolumeGridReferenceVolume>(constant, 1), reference);
    CHECK(reference.indirectionAllocated == 0 && reference.rasterTiles == 8 &&
          reference.bottomAllocated == 1);
    CHECK(render::HeterogeneousVolumeGridCellIndex(reference.top[0]) == 0u &&
          render::HeterogeneousVolumeGridCellResolution(reference.top[0]) == 1u);
    CHECK(SampleX(grid, reference, Vec3d(1.0, 1.0, 1.0)) == 0.5f);

    // r_i: 크기 0.5 → r = 8 → 2(칸마다 8), 크기 0.25 → r = 16 → 4(64 — clamp), 크기 3 → r = 2 →
    // 2 ÷ 4 = 0 → 1(정수 나눗셈)이다.
    const float sizes[] = {0.5f, 0.25f, 3.0f};
    const uint64 expected[] = {64, 512, 8};
    for (uint32 index = 0; index < 3; ++index) {
        HeterogeneousVolumeViewItem sized = item;
        sized.desc.minimumVoxelSize = sizes[index];
        const HeterogeneousVolumeGridReferenceVolume volume[] = {{&sized, &Constant, nullptr}};
        MakeBuildGrid(grid, true, 1.0e-3f, 4096);
        Build(grid, Span<const HeterogeneousVolumeGridReferenceVolume>(volume, 1), reference);
        CHECK(reference.indirectionAllocated == expected[index]);
    }

    // jitter·빈 격자는 InvalidArgument다.
    grid.options.jitter = true;
    const HeterogeneousVolumeGridReferenceView views[] = {FlatView()};
    CHECK(!render::BuildHeterogeneousVolumeGridReference(
        grid, Vec3d(0.0, 0.0, 0.0), Span<const HeterogeneousVolumeGridReferenceView>(views, 1),
        Span<const HeterogeneousVolumeGridReferenceVolume>(constant, 1), reference));
    grid.options.jitter = false;
    grid.topResolution = IntVec3(0, 0, 0);
    CHECK(!render::BuildHeterogeneousVolumeGridReference(
        grid, Vec3d(0.0, 0.0, 0.0), Span<const HeterogeneousVolumeGridReferenceView>(views, 1),
        Span<const HeterogeneousVolumeGridReferenceVolume>(constant, 1), reference));
}

// 격자 면 설정(directional 격자 box 면 하나 — cascade 설정 무시, point near 1·면 0만 평면)과 격자
// 행진 list(첫 표본·끝 노드 τ = T.x·교차 없음 (0, 1)·step 재계산)다.
TEST(Renderer_HeterogeneousVolumeVoxelGridShadow) {
    SystemAllocator allocator;
    const render::RenderView view = MakeGridView();
    const Vec3d camera = view.cameraLocation;
    HeterogeneousVolumeSettings settings;
    settings.shadowCascades = 3;
    settings.shadowNearClippingDistance = 5.0f;
    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    sun.direction = Vec3d(0.0, 0.0, 1.0);
    sun.castShadows = true;
    sun.castVolumetricShadow = true;
    render::HeterogeneousVolumeShadowSetupInput input;
    input.view = &view;
    input.light = &sun;
    input.voxelGrid = true;
    const Vec3d extent(50.0, 50.0, 50.0);
    input.globalBounds =
        HeterogeneousVolumeBounds{Vec3d(1000.0, 200.0, 300.0), extent, extent.Length()};
    auto sunSetup = render::SetupHeterogeneousVolumeShadowMap(settings, input);
    REQUIRE(sunSetup);
    REQUIRE(sunSetup.Value().faceCount == 1);
    CHECK(sunSetup.Value().directional && !sunSetup.Value().cascaded);
    const Vec3d atCenter =
        GridProject(sunSetup.Value().faces[0], input.globalBounds.origin - camera);
    CHECK(GridNear(atCenter.x, 0.5, 1.0e-6) && GridNear(atCenter.y, 0.5, 1.0e-6) &&
          GridNear(atCenter.z, 0.5, 1.0e-6));

    // point: near 1(설정 5가 아니다) — 면 방향 거리 1 점은 near 평면이라 표준 깊이 0이 UE
    // ScreenMatrix(깊이 × −0.5 + 0.5) 뒤 0.5다(near 5면 2.5). 면 0만 평면이다.
    render::RenderLightDesc point;
    point.kind = render::RenderLightKind::Point;
    point.position = Vec3d(300.0, -200.0, 100.0);
    point.attenuationRadius = 1000.0;
    input.light = &point;
    auto pointSetup = render::SetupHeterogeneousVolumeShadowMap(settings, input);
    REQUIRE(pointSetup);
    REQUIRE(pointSetup.Value().faceCount == 6);
    const Vec3d lightTranslated = point.position - camera;
    CHECK(GridNear(
        GridProject(pointSetup.Value().faces[0], lightTranslated + Vec3d(-1.0, 0.0, 0.0)).z, 0.5,
        1.0e-6));
    const Vector4<double>& face0 = pointSetup.Value().faces[0].plane;
    CHECK(face0.x != 0.0 || face0.y != 0.0 || face0.z != 0.0);
    for (uint32 face = 1; face < 6; ++face) {
        const Vector4<double>& plane = pointSetup.Value().faces[face].plane;
        CHECK(plane.x == 0.0 && plane.y == 0.0 && plane.z == 0.0 && plane.w == 0.0);
    }

    // 행진: [0, 8]³ 상수 σ = 0.5 격자(칸마다 균질 1칸)다.
    const HeterogeneousVolumeViewItem item =
        MakeItem(0, Vec3d(4.0, 4.0, 4.0), Vec3d(4.0, 4.0, 4.0), 1.0f);
    HeterogeneousVolumeVoxelGrid grid(allocator);
    MakeBuildGrid(grid, true, 1.0e-3f, 4096);
    HeterogeneousVolumeGridReference reference(allocator);
    const HeterogeneousVolumeGridReferenceVolume volumes[] = {{&item, &Constant, nullptr}};
    Build(grid, Span<const HeterogeneousVolumeGridReferenceVolume>(volumes, 1), reference);
    CHECK(reference.bottomAllocated == 8);

    // x축 광선(시작 −10): t ∈ [10, 18], Δ 2, 4 step(t = 10, 12, 14, 16), T = e⁻⁴, 매질이 고르니
    // 첫 표본과 끝 노드 둘이다.
    render::HeterogeneousVolumeGridMarchOptions options;
    options.stepSize = 2.0f;
    options.maxSampleCount = 8;
    const render::HeterogeneousVolumeGridMarch march =
        render::MarchHeterogeneousVolumeGridReference(grid, reference, Vec3d(-10.0, 1.0, 1.0),
                                                      Vec3d(1.0, 0.0, 0.0), 100.0, options);
    CHECK(march.steps == 4);
    CHECK(GridNear(march.transmittance.x, PlatformMath::Exp(-4.0), 1.0e-5));
    REQUIRE(NodeCount(march.list) == 2);
    const render::HeterogeneousVolumeAvsmSample first =
        render::HeterogeneousVolumeAvsmNodeSample(march.list, 0);
    const render::HeterogeneousVolumeAvsmSample last =
        render::HeterogeneousVolumeAvsmNodeSample(march.list, 1);
    CHECK(GridNear(first.x, 10.0, 1.0e-5) && GridNear(first.tau, PlatformMath::Exp(-1.0), 1.0e-3));
    CHECK(GridNear(last.x, 16.0, 1.0e-5) && GridNear(last.tau, PlatformMath::Exp(-4.0), 1.0e-3));

    // 격자를 지나지 않으면 노드 하나 (0, 1)이다.
    const render::HeterogeneousVolumeGridMarch miss = render::MarchHeterogeneousVolumeGridReference(
        grid, reference, Vec3d(-10.0, 20.0, 1.0), Vec3d(1.0, 0.0, 0.0), 100.0, options);
    REQUIRE(NodeCount(miss.list) == 1);
    const render::HeterogeneousVolumeAvsmSample empty =
        render::HeterogeneousVolumeAvsmNodeSample(miss.list, 0);
    CHECK(empty.x == 0.0f && empty.tau == 1.0f && miss.steps == 0);

    // 최대 step 수 2: Δ = 대각선(8√3) ÷ 2, 수 = ceil(8 ÷ Δ) = 2다.
    options.maxStepCount = 2;
    const render::HeterogeneousVolumeGridMarch coarse =
        render::MarchHeterogeneousVolumeGridReference(grid, reference, Vec3d(-10.0, 1.0, 1.0),
                                                      Vec3d(1.0, 0.0, 0.0), 100.0, options);
    CHECK(coarse.steps == 2);
    const double coarseStep = 8.0 * PlatformMath::Sqrt(3.0) / 2.0;
    CHECK(GridNear(coarse.transmittance.x, PlatformMath::Exp(-0.5 * coarseStep * 2.0), 1.0e-4));
}

// HV7b2 majorant(47.5f절): CVar 기본값(UE 같은 값)·대입, 칸 max(indirection 켬·끔 — 할당되지 않은
// 칸 0), 줄이기(x = 1·y > 1에서도 끝까지 — 47.5f절 결정, UE는 x > 1만 본다), 꺼짐 0 하나다.
TEST(Renderer_HeterogeneousVolumeVoxelGridMajorant) {
    {
        test::config::ConfigFixture fixture(test::config::DevelopmentRules());
        config::ConfigContext& context = fixture.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        const HeterogeneousVolumeSettings volume = render::HeterogeneousVolumeSettingsFromCVars();
        CHECK(volume.gridMajorant && !volume.gridMajorantMax && volume.debug == 0);
        const render::HeterogeneousVolumeVoxelGridOptions options =
            render::HeterogeneousVolumeVoxelGridOptionsOf(volume);
        CHECK(options.majorant && !options.majorantMax);
    }

    {
        test::config::ConfigFixture fixture(test::config::DevelopmentRules());
        config::ConfigContext& context = fixture.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        const char* const assignments[][2] = {
            {"render.heterogeneous_volumes.tessellation.majorant_grid", "0"},
            {"render.heterogeneous_volumes.tessellation.majorant_grid.max", "1"},
            {"render.heterogeneous_volumes.debug", "3"}};
        for (const auto& assignment : assignments) {
            REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                          assignment[1]));
        }

        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        const HeterogeneousVolumeSettings volume = render::HeterogeneousVolumeSettingsFromCVars();
        CHECK(!volume.gridMajorant && volume.gridMajorantMax && volume.debug == 3);
        const render::HeterogeneousVolumeVoxelGridOptions options =
            render::HeterogeneousVolumeVoxelGridOptionsOf(volume);
        CHECK(!options.majorant && options.majorantMax);
    }

    SystemAllocator allocator;
    HeterogeneousVolumeVoxelGrid grid(allocator);
    HeterogeneousVolumeGridReference reference(allocator);
    Array<float> majorant(allocator);
    // 빈 격자는 0 하나다.
    REQUIRE(render::BuildHeterogeneousVolumeGridMajorantReference(grid, reference, majorant));
    CHECK(majorant.Size() == 1 && majorant[0] == 0.0f);

    // 경사(σ = 0.25x + 0.1)는 칸 0만 할당된다: majorant = voxel 중심 x = 3.5의 0.975(half)다.
    const HeterogeneousVolumeViewItem item =
        MakeItem(0, Vec3d(2.0, 2.0, 2.0), Vec3d(2.0, 2.0, 2.0), 1.0f);
    const HeterogeneousVolumeGridReferenceVolume gradient[] = {{&item, &Gradient, nullptr}};
    const bool indirections[] = {true, false};
    for (const bool indirection : indirections) {
        MakeBuildGrid(grid, indirection, 1.0e-3f, 4096);
        Build(grid, Span<const HeterogeneousVolumeGridReferenceVolume>(gradient, 1), reference);
        REQUIRE(render::BuildHeterogeneousVolumeGridMajorantReference(grid, reference, majorant));
        REQUIRE(majorant.Size() == 8);
        CHECK(GridNear(majorant[0], 0.975, 1.0e-3));
        for (usize index = 1; index < majorant.Size(); ++index) {
            CHECK(majorant[index] == 0.0f);
        }
    }

    // 줄이기: 격자 (1, 2, 2)에서 칸 (0, 1, 1)(선형 3)만 값이 있다. 줄이기가 x = 1에서도 돌아 칸 0이
    // 최대(0.5)가 되고 다른 칸은 그대로다.
    const HeterogeneousVolumeViewItem corner =
        MakeItem(0, Vec3d(2.0, 6.0, 6.0), Vec3d(2.0, 2.0, 2.0), 1.0f);
    const HeterogeneousVolumeGridReferenceVolume constant[] = {{&corner, &Constant, nullptr}};
    MakeBuildGrid(grid, true, 1.0e-3f, 4096);
    grid.boundsMax = Vec3d(4.0, 8.0, 8.0);
    grid.topResolution = IntVec3(1, 2, 2);
    Build(grid, Span<const HeterogeneousVolumeGridReferenceVolume>(constant, 1), reference);
    REQUIRE(render::BuildHeterogeneousVolumeGridMajorantReference(grid, reference, majorant));
    REQUIRE(majorant.Size() == 4);
    CHECK(majorant[0] == 0.0f && majorant[3] == 0.5f);
    grid.options.majorantMax = true;
    REQUIRE(render::BuildHeterogeneousVolumeGridMajorantReference(grid, reference, majorant));
    CHECK(majorant[0] == 0.5f && majorant[1] == 0.0f && majorant[2] == 0.0f && majorant[3] == 0.5f);

    // 꺼짐은 0 하나다(칸 수 1).
    grid.options.majorant = false;
    CHECK(grid.MajorantCellCount() == 1u);
    REQUIRE(render::BuildHeterogeneousVolumeGridMajorantReference(grid, reference, majorant));
    CHECK(majorant.Size() == 1 && majorant[0] == 0.0f);
}

// HV7b2 디버그 보기(47.5f절): debug 기본값·방식 clamp, DDA 참조(상수 매질 exp(−σ·길이)와 1e−5 안 —
// 축 평행·대각선, 균질 1칸·bottom 4³, indirection 켬·끔), 빈 칸·box 밖 통과 1, 표본 step과 표본
// 행진 참조(jitter 시작·step 0)다.
TEST(Renderer_HeterogeneousVolumeVoxelGridDebug) {
    HeterogeneousVolumeSettings settings;
    CHECK(settings.debug == 0 && render::HeterogeneousVolumeVoxelGridDebugMode(settings) == -1);
    const int32 values[] = {1, 2, 9, 20, -3};
    const int32 modes[] = {0, 1, 8, 8, 0};
    for (usize index = 0; index < 5; ++index) {
        settings.debug = values[index];
        CHECK(render::HeterogeneousVolumeVoxelGridDebugMode(settings) == modes[index]);
    }

    SystemAllocator allocator;
    HeterogeneousVolumeVoxelGrid grid(allocator);
    HeterogeneousVolumeGridReference reference(allocator);
    // 볼륨 [0, 4]³(σ = 0.5)이 격자 [0, 8]³의 칸 0이다. 광선은 축 평행(y·z 성분 0 — 경계 t = ∞)과
    // 대각선이다.
    const HeterogeneousVolumeViewItem item =
        MakeItem(0, Vec3d(2.0, 2.0, 2.0), Vec3d(2.0, 2.0, 2.0), 1.0f);
    const HeterogeneousVolumeGridReferenceVolume constant[] = {{&item, &Constant, nullptr}};
    const Vec3d starts[] = {Vec3d(-1.0, 1.0, 1.0), Vec3d(-1.0, -0.5, -0.25)};
    const Vec3d directions[] = {Vec3d(1.0, 0.0, 0.0), Unit(Vec3d(1.0, 0.8, 0.6))};
    const bool flags[] = {true, false};
    for (const bool indirection : flags) {
        for (const bool aggregation : flags) {
            MakeBuildGrid(grid, indirection, 1.0e-3f, 4096);
            grid.options.homogeneousAggregation = aggregation;
            Build(grid, Span<const HeterogeneousVolumeGridReferenceVolume>(constant, 1), reference);
            CHECK(reference.bottomAllocated == (aggregation ? 1u : 64u));
            for (usize ray = 0; ray < 2; ++ray) {
                const Vec3 transmittance = render::TraceHeterogeneousVolumeGridReference(
                    grid, reference, starts[ray], directions[ray], 0.0, 100.0);
                const double expected =
                    PlatformMath::Exp(-0.5 * BoxLength(starts[ray], directions[ray],
                                                       Vec3d(0.0, 0.0, 0.0), Vec3d(4.0, 4.0, 4.0)));
                CHECK(GridNear(transmittance.x, expected, 1.0e-5));
                CHECK(GridNear(transmittance.z, expected, 1.0e-5));
            }
        }
    }

    // 빈 칸(y·z ∈ [4, 8])·box 밖은 1이다.
    MakeBuildGrid(grid, true, 1.0e-3f, 4096);
    Build(grid, Span<const HeterogeneousVolumeGridReferenceVolume>(constant, 1), reference);
    const Vec3d axis(1.0, 0.0, 0.0);
    CHECK(render::TraceHeterogeneousVolumeGridReference(
              grid, reference, Vec3d(-1.0, 6.0, 6.0), axis, 0.0, 100.0) == Vec3(1.0f, 1.0f, 1.0f));
    CHECK(render::TraceHeterogeneousVolumeGridReference(
              grid, reference, Vec3d(-1.0, 20.0, 1.0), axis, 0.0, 100.0) == Vec3(1.0f, 1.0f, 1.0f));

    // 표본 step = min축((8 ÷ (2·16)) ÷ |방향|)이다(축 평행 0.25, (1, 1, 1) 방향 0.25√3).
    const float step = render::HeterogeneousVolumeVoxelGridDebugStepSize(grid, axis);
    CHECK(step == 0.25f);
    CHECK(GridNear(
        render::HeterogeneousVolumeVoxelGridDebugStepSize(grid, Unit(Vec3d(1.0, 1.0, 1.0))),
        0.25 * PlatformMath::Sqrt(3.0), 1.0e-6));

    // 표본 행진: box [1, 9]에서 표본 x = 0, 0.25, …, 3.75(16개)가 σ = 0.5라 exp(−2)이고, 시작을
    // 반 step 옮겨도(x = 0.125, …, 3.875) 같다. step 0이면 걷지 않는다(1).
    const Vec3d start(-1.0, 1.0, 1.0);
    const double expected = PlatformMath::Exp(-2.0);
    CHECK(GridNear(render::MarchHeterogeneousVolumeGridSamplesReference(grid, reference, start,
                                                                        axis, 1.0, 9.0, step)
                       .x,
                   expected, 1.0e-5));
    CHECK(GridNear(render::MarchHeterogeneousVolumeGridSamplesReference(
                       grid, reference, start, axis, 1.0 + 0.5 * step, 9.0, step)
                       .x,
                   expected, 1.0e-5));
    CHECK(render::MarchHeterogeneousVolumeGridSamplesReference(
              grid, reference, start, axis, 1.0, 9.0, 0.0f) == Vec3(1.0f, 1.0f, 1.0f));
}

} // namespace rocks::test

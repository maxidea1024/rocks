#include "PolyteVirtualShadowSelfTest.h"

#include <stdio.h>

#if SANDBOX_POLYTE_BUILD
#include "PolyteShadowExpectation.h"
#include "PolyteShadowTestScenes.h"
#include "PolyteTestMesh.h"
#include "PolyteTestRenderer.h"
#include "PolyteTestShape.h"
#include "SandboxShaders.h"
#include "VirtualShadowPoolMatch.h"
#include "VirtualShadowTestStage.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <RenderBase/ShaderSet.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/PolyteGpu.h>
#include <Renderer/PolyteVirtualShadowGpu.h>
#include <Renderer/VirtualShadowCasters.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowPagesGpu.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/PolyteVisibilityLayout.h>
#endif

namespace sandbox {

using namespace rocks;

#if SANDBOX_POLYTE_BUILD
namespace {

using shader::ShaderFloat4;

constexpr uint32 ShadowFrames = VirtualShadowTestStage::MinFrames;
// voxel이 덮어야 하는 텍셀 가운데 적어도 이만큼에 하나는 CPU가 꼭 그려진다고 답할 수 있어야 한다.
constexpr uint32 BlockedShare = 2;
// page가 올라오는 동안 견주지 않는 texel은 본 것의 이만큼에 하나보다 많지 않다. 그런 구는
// 하나뿐이다.
constexpr uint32 LoadingShare = 4;
// 하드웨어와 compute가 다르게 그린 texel은 이만큼에 하나보다 드물다. 정점이 1/256 texel 격자의 딱
// 가운데에 놓이면 장치마다 다르게 반올림할 수 있어 0은 아니다.
constexpr uint32 DifferentShare = 5000;
// 한 구의 cluster가 두 방식으로 갈리는 모서리 길이(texel)다.
constexpr float MixedEdge = 24.0f;
// compute로 채울 수 있는 가장 긴 모서리다. 셰이더가 이보다 넓은 삼각형을 자르므로 설정도
// 여기까지다.
constexpr float LongestEdge = static_cast<float>(polyte_layout::PolyteSoftwareMaxPixels);
// page를 요청으로 올리는 시험이 이만큼의 프레임 안에 모두 자세해져야 한다. 단계마다 요청이 돌아오는
// 몇 프레임과 풀을 한 바퀴 보는 여덟 프레임이 걸린다.
constexpr uint32 MaxLoadingFrames = 240;
// 요청은 그린 다음 프레임에 읽고 그 뒤에 올린다. 이만큼 잇달아 올라온 page가 없으면 더 없는 것이다.
constexpr uint32 QuietFrames = 8;

constexpr uint32 MaxShadowInstances = PolyteShadowExpectation::MaxSpheres;

// 같은 장면을 그리는 방식 하나다. 첫 방식이 나머지와 견줄 기준이다.
struct ShadowRaster {
    const char* name = "";
    // PolyteSettings의 computeRaster와 minPixelsPerEdgeHardware다.
    bool compute = false;
    float hardwareEdge = 32.0f;
    // cluster 가운데 compute로 그리는 것의 몫이 이 사이다.
    float leastSoftware = 0.0f;
    float mostSoftware = 0.0f;
};

// 가까운 면에 걸친 cluster는 설정과 상관없이 하드웨어가 그리므로 compute도 온전히 1은 아니다.
constexpr ShadowRaster ShadowRasters[] = {{"hardware", false, LongestEdge, 0.0f, 0.0f},
                                          {"compute", true, LongestEdge, 0.9f, 1.0f},
                                          {"mixed", true, MixedEdge, 0.3f, 0.9f}};
class PolyteVirtualShadowRun {
public:
    PolyteVirtualShadowRun(PolyteTestLog& test, graphics::Device& device, Allocator& allocator,
                           render::ShaderSet& shaders) noexcept
        : test_(test), renderer_(test, device, allocator, shaders),
          stage_(test, renderer_, allocator), shadows_(allocator), scene_(allocator),
          chunks_{Array<render::VirtualShadowPolyteChunk>(allocator),
                  Array<render::VirtualShadowPolyteChunk>(allocator),
                  Array<render::VirtualShadowPolyteChunk>(allocator)},
          match_(allocator) {
    }

    bool Open(render::ShaderSet& shaders, PolyteTestMesh& triangles, PolyteTestMesh& voxels,
              const PolyteShadowMode& mode) noexcept;
    bool RunFrame() noexcept;
    // 같은 페이지를 요청하며 더 자세해질 것이 없을 때까지 그린 뒤 견준다.
    bool RunUntilDetailed() noexcept;
    // 새로 올라오는 page가 없을 때까지 더 그린 뒤, 제자리에서 변하는 구까지 견준다.
    bool RunUntilSettled() noexcept;
    // 페이지를 프레임마다 모두 다시 그리며 막는 물체에 가려진 것을 거르는지 본다. 그림은 거르지
    // 않은 것과 같고 그린 것은 줄어야 한다.
    bool RunOcclusion() noexcept;
    // 같은 페이지를 ShadowRasters의 방식마다 그린다. 저마다 구의 식과 견주고, 서로도 견준다.
    bool RunRasters() noexcept;
    void Close() noexcept;

private:
    bool AddScene() noexcept;
    bool BuildCasters() noexcept;
    bool AddPasses(const render::SceneGpuFrame& frame) noexcept;
    bool Draw() noexcept;
    PolyteShadowTally Compare() noexcept;
    // 같은 장면을 센 수가 돌아올 때까지 그리고 그 수를 준다.
    bool CountSteadyFrames(render::PolyteCullCounters& out) noexcept;
    // 막는 구들을 offset만큼 옮긴다.
    bool MoveOccluders(const Vec3d& offset) noexcept;
    Span<const PolyteShadowSphere> Spheres() const noexcept {
        return Span<const PolyteShadowSphere>(spheres_, instances_.Size());
    }

    PolyteTestLog& test_;
    // voxel 메시의 cluster다. Open에 준 메시의 것이다.
    const PolyteDag* voxelClusters_ = nullptr;
    PolyteTestRenderer renderer_;
    VirtualShadowTestStage stage_;
    render::PolyteVirtualShadowGpu shadows_;
    Array<ShaderFloat4> scene_;
    Span<const PolyteShadowInstance> instances_;
    PolyteShadowSphere spheres_[MaxShadowInstances];
    Array<render::VirtualShadowPolyteChunk> chunks_[VirtualShadowTestLightCount];
    PolyteShadowTally total_;
    // 자원을 묶지 못해 건너뛴 그리기 수다.
    uint32 drawFailures_ = 0;
    bool loadsOnDemand_ = false;
    // 올릴 page가 더 없다.
    bool settled_ = false;
    bool occludes_ = false;
    bool comparesRasters_ = false;
    float maxPixelsPerEdge_ = 1.0f;
    // 카메라가 멀어 방향광의 맵이 구에 닿지 않는다.
    bool skipsSun_ = false;
    // 막는 구들을 옮긴 거리다.
    Vec3d moved_;
    VirtualShadowPoolMatch match_;
    // 켜면 견줄 때 풀을 match_에도 넘긴다.
    bool matches_ = false;
};

bool PolyteVirtualShadowRun::Open(render::ShaderSet& shaders, PolyteTestMesh& triangles,
                                  PolyteTestMesh& voxels, const PolyteShadowMode& mode) noexcept {
    instances_ = mode.instances;
    voxelClusters_ = &voxels.Dag();
    loadsOnDemand_ = mode.loadsOnDemand;
    occludes_ = mode.occlusion;
    comparesRasters_ = mode.rasters;
    maxPixelsPerEdge_ = mode.maxPixelsPerEdge;
    skipsSun_ = mode.cameraOffset != Vec3d();
    stage_.SetCameraOffset(mode.cameraOffset);
    stage_.SetCoversEachSphere(mode.rasters);
    stage_.SetOcclusion(occludes_);
    if (loadsOnDemand_) {
        renderer_.SetSettings(render::PolyteSettings{});
    }

    return test_.Check(shadows_.Open(shaders, shaders::Host().SharedConstantSlots()).IsOk(),
                       "the virtual shadow raster shaders open") &&
           stage_.Open(shaders) && renderer_.Track(0, triangles) && renderer_.Track(1, voxels) &&
           (loadsOnDemand_ || renderer_.LoadEveryPage()) &&
           test_.Check(AddScene(), "the instances are written");
}

bool PolyteVirtualShadowRun::AddScene() noexcept {
    const Mat4d turn = MakeRotation(Quatd::FromUnitAxisAngle(Vec3d(0.6, 0.0, 0.8), 0.7));
    const Vec3d base = PolytePlace(0.0, 0.0);
    scene_.Clear();
    for (uint32 index = 0; index < instances_.Size(); ++index) {
        const PolyteShadowInstance& instance = instances_[index];
        const double size = math::Abs(instance.scale);
        PolyteShadowSphere& sphere = spheres_[index];
        sphere.center =
            base + instance.offset + (index < PolyteShadowOccluderCount ? moved_ : Vec3d());
        sphere.radius = 100.0 * size;
        sphere.still = instance.still;
        sphere.voxel = instance.mesh != 0;
        sphere.slack = instance.slack;
        sphere.offsetDisableDistance = instance.offsetDisableDistance;
        sphere.loading = loadsOnDemand_ && instance.offsetDisableDistance != 0.0;
        sphere.settled = settled_;
        // 구의 위쪽 절반이 섹션 0이다. 배율은 x만 뒤집으므로 위쪽은 돌기만 한다.
        sphere.openSide =
            instance.IsOpen() ? Vec3d(turn.At(2, 0), turn.At(2, 1), turn.At(2, 2)) : Vec3d();
        sphere.twoSided = instance.IsTwoSided();
        const Mat4d linear = Mat4d::Scale(Vec3d(instance.scale, size, size)) * turn;
        sphere.clusters = sphere.voxel ? voxelClusters_ : nullptr;
        sphere.hiddenSections = instance.IsOpen() ? 1u : 0u;
        for (uint32 axis = 0; axis < 3; ++axis) {
            sphere.axes[axis] = Vec3d(linear.At(axis, 0), linear.At(axis, 1), linear.At(axis, 2));
        }

        if (!AppendPolyteInstance(scene_, linear, sphere.center,
                                  renderer_.MeshRow(instance.mesh))) {
            return false;
        }

        // 섹션 표에서 이 구의 묶음이 시작하는 자리 + 1이다.
        ShaderFloat4& offsets = scene_[usize{index} * render::GpuSceneInstanceFloat4Count +
                                       render::GpuSceneWorldOffsetFloat4];
        offsets.w = static_cast<float>(
            static_cast<uint32>(instance.sections) * PolyteTestShape::SectionCount + 1);
        offsets.y =
            static_cast<float>(instance.offsetDisableDistance * instance.offsetDisableDistance);
    }

    renderer_.LinkAttachments(scene_);
    // 지역 광원의 묶음을 채우는 행이다. Polyte의 메시가 없어 셰이더가 버린다. 그려지면 견줄 때
    // 드러나게 첫 구의 자리에 둔다.
    for (uint32 row = 0; row < render::InstanceRun::BatchSize; ++row) {
        if (!AppendPolyteInstance(scene_, turn, spheres_[0].center, 0)) {
            return false;
        }
    }

    return true;
}

bool PolyteVirtualShadowRun::BuildCasters() noexcept {
    bool ok = true;
    for (uint32 light = 0; light < VirtualShadowTestLightCount; ++light) {
        const Span<const render::VirtualShadowMap> maps = stage_.MapsOf(light);
        Array<render::VirtualShadowPolyteChunk>& chunks = chunks_[light];
        chunks.Clear();
        // 첫 광원은 모두 낱개라 묶음 하나가 구간 64개로 차고, 나머지는 이웃 행을 잇는다.
        const bool joins = light != VirtualShadowTestLamp;
        for (uint32 row = 0; row < instances_.Size(); ++row) {
            const PolyteShadowSphere& sphere = spheres_[row];
            const uint32 touched =
                render::VirtualShadowMapsTouching(maps, sphere.center, sphere.radius);
            // 렌더러의 후보처럼 castShadow를 끈 섹션을 빼고 그린다(VirtualShadowCasters.cpp).
            const uint32 flags =
                polyte_layout::PolyteDrawsShadow |
                (instances_[row].sections == PolyteShadowSections::OpenNoShadow
                     ? polyte_layout::PolyteDrawsTwoSided
                     : 0u) |
                (sphere.still ? polyte_layout::PolyteDrawsStatic : 0u) |
                (sphere.offsetDisableDistance != 0.0
                     ? polyte_layout::PolyteDeforms | polyte_layout::PolyteOffsetByDistance
                     : 0u);
            if (touched == 0) {
                continue;
            }

            // 플래그가 같은 이웃 행은 chunk 하나로 잇는다. 맵은 닿는 것을 모두 넣는다. 상자는
            // 셰이더가 인스턴스마다 본다.
            if (joins && !chunks.IsEmpty() && chunks.Last().flags == flags &&
                row - chunks.Last().firstGpuRow < render::InstanceRun::BatchSize) {
                chunks.Last().slots |= uint64{1} << (row - chunks.Last().firstGpuRow);
                chunks.Last().maps |= touched;
                continue;
            }

            ok =
                ok &&
                chunks.TryPushBack(render::VirtualShadowPolyteChunk{row, flags, touched, 1}).IsOk();
        }

        ok = ok && chunks.IsEmpty() == (skipsSun_ && light == VirtualShadowTestSun);
        for (uint32 row = 0; row < render::InstanceRun::BatchSize && !joins; ++row) {
            ok = ok && chunks
                           .TryPushBack(render::VirtualShadowPolyteChunk{
                               static_cast<uint32>(instances_.Size()) + row,
                               polyte_layout::PolyteDrawsShadow, 1, 1})
                           .IsOk();
        }
    }

    return test_.Check(ok, "the casters of each light are listed");
}

bool PolyteVirtualShadowRun::AddPasses(const render::SceneGpuFrame& frame) noexcept {
    const render::PolyteSettings settings = renderer_.Polyte().Settings();
    shadows_.BeginFrame(frame, settings);
    const render::VirtualShadowPageBuffers* const pages = stage_.AddPages(frame);
    if (pages == nullptr) {
        return false;
    }

    // 어느 bin에도 셰이더가 없다.
    static constexpr uint32 NoColumns[PolyteShadowTestBins] = {};
    auto scene = render::UploadFloat4Buffer(frame.graph, scene_.View(), "PolyteTestScene");
    auto noValues = UploadNoInstanceValues(frame.graph);
    auto sections =
        render::UploadUintBuffer(frame.graph, PolyteShadowSectionStates(), "PolyteTestSections");
    if (!test_.Check(scene && noValues && sections, "the test inputs are made")) {
        return false;
    }

    render::PolyteVirtualShadowLight lights[VirtualShadowTestLightCount];
    for (uint32 light = 0; light < VirtualShadowTestLightCount; ++light) {
        lights[light].light = stage_.LightNumber(light);
        lights[light].chunks = chunks_[light].View();
    }

    render::PolyteVirtualShadowDrawInputs draws;
    draws.meshes = renderer_.Binding();
    draws.scene = scene.Value();
    draws.instanceGroups = noValues.Value();
    draws.instanceCustomData = noValues.Value();
    draws.sections = sections.Value();
    draws.maps = &stage_.Maps();
    draws.pages = pages;
    draws.pageManager = &stage_.Pages();
    draws.poolPages = VirtualShadowTestStage::PoolPages;
    draws.lights = Span<const render::PolyteVirtualShadowLight>(lights);
    draws.binColumns = Span<const uint32>(NoColumns);
    draws.bindings = &stage_.Bindings();
    draws.failures = &drawFailures_;
    draws.notesLodPending = true;
    return test_.Check(shadows_.AddDraws(frame, settings, draws).IsOk(),
                       "the shadow draws are recorded") &&
           stage_.EndPages(frame);
}

PolyteShadowTally PolyteVirtualShadowRun::Compare() noexcept {
    PolyteShadowTally tally;
    stage_.Compare(Spheres(), tally);
    if (matches_) {
        (void)stage_.VisitPages(match_);
    }

    (void)test_.Check(drawFailures_ == 0, "each draw binds its resources");
    if (tally.holes != 0 || tally.loading != 0) {
        printf("    %s %s: %u of %u voxel texels are holes and the mesh covers %u of them; %u of "
               "%u sampled texels are surely covered; %u texels may be loading, %u settled\n",
               test_.backend, test_.area, tally.holes, tally.voxels, tally.missed, tally.blocked,
               tally.probed, tally.loading, tally.settled);
    }

    // voxel은 가려진 양에 맞춰 칸을 솎으므로 메시에도 구멍이 있다(Docs/Design/Polyte 10.3.4절).
    (void)test_.Check(tally.missed == 0, "the voxels have only the holes of their mesh");
    (void)test_.Check(tally.loading * LoadingShare <= tally.texels + tally.loading,
                      "most texels are compared while pages load");
    total_.covered += tally.covered;
    total_.coveredStatic += tally.coveredStatic;
    total_.voxels += tally.voxels;
    total_.voxelsStatic += tally.voxelsStatic;
    total_.probed += tally.probed;
    total_.blocked += tally.blocked;
    total_.clamped += tally.clamped;
    total_.inside += tally.inside;
    total_.open += tally.open;
    total_.beyond += tally.beyond;
    total_.coarse += tally.coarse;
    total_.coarseStatic += tally.coarseStatic;
    return tally;
}

bool PolyteVirtualShadowRun::Draw() noexcept {
    return stage_.BeginFrame(Spheres()) && BuildCasters() &&
           renderer_.RunFrame(
               [this](const render::SceneGpuFrame& frame) noexcept { return AddPasses(frame); });
}

bool PolyteVirtualShadowRun::RunFrame() noexcept {
    const bool ok = Draw();
    if (ok) {
        (void)Compare();
    }

    return test_.Check(renderer_.EndFrame(), "the arena resets") && ok;
}

bool PolyteVirtualShadowRun::RunUntilDetailed() noexcept {
    stage_.HoldMarks();
    bool ok = true;
    bool waits = true;
    uint32 frames = 0;
    for (; ok && waits && frames < MaxLoadingFrames; ++frames) {
        ok = Draw();
        waits = ok && stage_.WaitsForDetail();
        if (ok && !waits) {
            // 견주는 층은 마지막에 요청한 페이지만이 아니다. 앞 프레임의 페이지는 성긴 채일 수
            // 있다.
            const PolyteShadowTally tally = Compare();
            (void)test_.Check(tally.covered > 10000 && tally.coveredStatic > 5000,
                              "the detailed spheres cover enough texels");
        }

        ok = test_.Check(renderer_.EndFrame(), "the arena resets") && ok;
    }

    printf("    %s %s: %u frames until the requested pages are detailed, %u Polyte pages\n",
           test_.backend, test_.area, frames,
           renderer_.Polyte().Streaming().Stats().streamingPages);
    return test_.Check(!waits, "the requested pages become detailed") && ok;
}

bool PolyteVirtualShadowRun::RunUntilSettled() noexcept {
    bool ok = true;
    uint32 quiet = 0;
    auto revision = renderer_.Binding()->revision;
    for (uint32 frame = 0; ok && quiet < QuietFrames && frame < MaxLoadingFrames; ++frame) {
        ok = Draw();
        ok = test_.Check(renderer_.EndFrame(), "the arena resets") && ok;
        quiet = renderer_.Binding()->revision == revision ? quiet + 1 : 0;
        revision = renderer_.Binding()->revision;
    }

    settled_ = true;
    if (!test_.Check(quiet == QuietFrames, "the page streaming settles") ||
        !test_.Check(AddScene(), "the settled instances are written") || !ok) {
        return false;
    }

    ok = Draw();
    if (ok) {
        // 막는 물체의 장면에는 제자리에서 변하는 구가 없다.
        bool moves = false;
        for (const PolyteShadowSphere& sphere : Spheres()) {
            moves = moves || sphere.loading;
        }

        (void)test_.Check((Compare().settled != 0) == moves, "the moving spheres are compared");
    }

    return test_.Check(renderer_.EndFrame(), "the arena resets") && ok;
}

bool PolyteVirtualShadowRun::CountSteadyFrames(render::PolyteCullCounters& out) noexcept {
    // 그린 다음 프레임에 요청하고 그다음 프레임에 읽는다. 첫 프레임은 앞 장면의 HZB를 볼 수 있다.
    constexpr uint32 Frames = 4;
    bool ok = true;
    for (uint32 frame = 0; ok && frame < Frames; ++frame) {
        ok = RunFrame();
    }

    out = shadows_.Culling().Counters();
    return ok;
}

bool PolyteVirtualShadowRun::MoveOccluders(const Vec3d& offset) noexcept {
    moved_ = offset;
    return test_.Check(AddScene(), "the occluders are moved");
}

bool PolyteVirtualShadowRun::RunOcclusion() noexcept {
    stage_.HoldMarks();
    stage_.SetRedrawsAll(true);
    render::PolyteCullCounters culled;
    render::PolyteCullCounters full;
    render::PolyteCullCounters again;
    if (!CountSteadyFrames(culled)) {
        return false;
    }

    stage_.SetOcclusion(false);
    if (!CountSteadyFrames(full)) {
        return false;
    }

    stage_.SetOcclusion(true);
    // 자리가 하나면 하나만 미루고 나머지는 그대로 그린다.
    shadows_.SetDeferredLimit(1);
    if (!CountSteadyFrames(again)) {
        return false;
    }

    printf("    %s %s: %u instances and %u clusters drawn, %u and %u without occlusion, %u "
           "instances deferred, %u with one place\n",
           test_.backend, test_.area, culled.instances, culled.visible, full.instances,
           full.visible, culled.postInstances, again.postInstances);
    (void)test_.Check(culled.instances < full.instances && culled.visible < full.visible,
                      "the occluders leave less to draw");
    (void)test_.Check(culled.postInstances > 1 && full.postInstances == 0,
                      "only the last occlusion textures defer instances");
    (void)test_.Check(again.postInstances > 1 && again.instances > culled.instances &&
                          again.instances <= full.instances,
                      "instances without a place are drawn at once");
    shadows_.SetDeferredLimit(NumericLimits<uint32>::Max());
    // 막던 것이 사라지는 프레임과 돌아오는 프레임이다. 지난 HZB가 틀린 답을 준다.
    const Vec3d places[] = {Vec3d(0.0, -900.0, 700.0), Vec3d(), Vec3d(300.0, 200.0, -50.0)};
    for (const Vec3d& place : places) {
        if (!MoveOccluders(place) || !RunFrame() || !RunFrame()) {
            return false;
        }
    }

    return true;
}

bool PolyteVirtualShadowRun::RunRasters() noexcept {
    stage_.HoldMarks();
    stage_.SetRedrawsAll(true);
    render::PolyteSettings settings = renderer_.Polyte().Settings();
    for (const ShadowRaster& raster : ShadowRasters) {
        settings.computeRaster = raster.compute;
        settings.minPixelsPerEdgeHardware = raster.hardwareEdge;
        settings.maxPixelsPerEdge = maxPixelsPerEdge_;
        renderer_.SetSettings(settings);
        render::PolyteCullCounters counters;
        if (!CountSteadyFrames(counters)) {
            return false;
        }

        const bool first = &raster == ShadowRasters;
        if (first) {
            match_.Begin();
        } else {
            match_.BeginOther();
        }

        // 두 방식의 경계는 한 texel짜리 틈이라 모든 texel을 본다.
        matches_ = true;
        stage_.SetDense(true);
        const bool ok = RunFrame();
        stage_.SetDense(false);
        matches_ = false;
        printf("    %s %s by %s: %u compute and %u hardware clusters (%u of voxels), %u of %u "
               "texels differ from the first\n",
               test_.backend, test_.area, raster.name, counters.softwareClusters,
               counters.hardwareClusters, counters.hardwareVoxels, first ? 0u : match_.Different(),
               first ? 0u : match_.Covered());
        const uint32 clusters = counters.softwareClusters + counters.hardwareClusters;
        const float software =
            static_cast<float>(counters.softwareClusters) / static_cast<float>(clusters);
        (void)test_.Check(clusters != 0 && software >= raster.leastSoftware &&
                              software <= raster.mostSoftware,
                          "the clusters take the rasters that the settings choose");
        (void)test_.Check(first || (match_.IsComplete() && match_.Covered() > 100000 &&
                                    match_.Different() <= match_.Covered() / DifferentShare),
                          "both rasters cover the same texels");
        if (!ok) {
            return false;
        }
    }

    return true;
}

void PolyteVirtualShadowRun::Close() noexcept {
    // 시험이 빈 채로 통과하지 않는다.
    (void)test_.Check(total_.blocked * BlockedShare >= total_.probed,
                      "the mesh decides most voxel texels");
    if (loadsOnDemand_) {
        (void)test_.Check(total_.coarseStatic != 0 && total_.coarse > total_.coarseStatic,
                          "both layers wait for pages at first");
    } else {
        // voxel뿐인 장면도 있다.
        (void)test_.Check(total_.covered + total_.voxels > 100000 &&
                              total_.coveredStatic + total_.voxelsStatic > 50000,
                          "the spheres cover enough texels");
        // 막는 물체의 장면에는 가까운 면보다 앞인 구가 없고 voxel은 거의 가려진다.
        (void)test_.Check(occludes_ || comparesRasters_ ||
                              (total_.voxels > 1000 && total_.clamped > 1000),
                          "the voxels and the clamped sphere cover enough texels");
        // 어느 장면이 무엇을 보는지는 PolyteShadowTestScenes.cpp에 있다.
        (void)test_.Check(!comparesRasters_ || total_.voxels > 100000 || total_.inside > 10000,
                          "the open spheres show their inner sides");
        (void)test_.Check(!comparesRasters_ || skipsSun_ ||
                              (total_.clamped > 10000 && total_.beyond > 1000 &&
                               (total_.voxels != 0 || total_.open > 10000)),
                          "the near plane, the far plane and the culled sides are seen");
        (void)test_.Check(total_.coarse == 0, "no page waits when every page is loaded");
    }

    shadows_.Release(renderer_.Device(), renderer_.Retired());
    stage_.Close();
    renderer_.Close();
}

} // namespace

uint32 RunPolyteVirtualShadowChecks(const char* name, graphics::Device& device,
                                    Allocator& allocator) noexcept {
    PolyteTestLog test;
    test.backend = name;
    test.area = "Polyte virtual shadows";
    // 셰이더가 같은 장치에서만 컴파일된다(VirtualShadowShaderTypeDescs.h).
    if (!render::PolyteCapsOf(device).supported) {
        printf("  [NOT RUN] %s Polyte virtual shadows: the device has no virtual shadows\n", name);
        return 0;
    }

    render::ShaderSet* const set = shaders::ActiveSet();
    if (!test.Check(set != nullptr, "the active engine shader set is ready")) {
        return test.failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    PolyteTestShape shape(allocator);
    PolyteTestMesh triangles(allocator);
    PolyteTestMesh voxels(allocator);
    PolyteVoxelSettings voxelSettings;
    voxelSettings.enabled = true;
    voxelSettings.level = 1;
    if (!test.Check(shape.MakeSphere(96, 192) && triangles.Build(shape, false) &&
                        voxels.BuildVoxels(shape, voxelSettings),
                    "the test meshes are built")) {
        return test.failures;
    }

    for (const PolyteShadowMode& mode : PolyteShadowModes()) {
        test.area = mode.area;
        PolyteVirtualShadowRun run(test, device, allocator, *set);
        if (run.Open(*set, triangles, voxels, mode)) {
            bool ok = true;
            for (uint32 frame = 0; ok && frame < ShadowFrames; ++frame) {
                ok = run.RunFrame();
            }

            if (ok && mode.loadsOnDemand) {
                (void)(run.RunUntilDetailed() && run.RunUntilSettled());
            } else if (ok && mode.occlusion) {
                (void)run.RunOcclusion();
            } else if (ok && mode.rasters) {
                (void)run.RunRasters();
            }
        }

        run.Close();
    }

    (void)test.Check(triangles.IsReleased() && voxels.IsReleased(),
                     "the renderer released every source");
    (void)test.Check(device.ValidationErrorCount() == validationBefore, "no validation errors");
    return test.failures;
}
#else
uint32 RunPolyteVirtualShadowChecks(const char* name, graphics::Device&, Allocator&) noexcept {
    printf("  [NOT RUN] %s Polyte virtual shadows: this build has no Polyte builder\n", name);
    return 0;
}
#endif

} // namespace sandbox

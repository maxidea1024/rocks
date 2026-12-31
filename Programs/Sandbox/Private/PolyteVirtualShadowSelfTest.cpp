#include "PolyteVirtualShadowSelfTest.h"

#include <stdio.h>

#if SANDBOX_POLYTE_BUILD
#include "PolyteShadowExpectation.h"
#include "PolyteTestMesh.h"
#include "PolyteTestRenderer.h"
#include "PolyteTestShape.h"
#include "SandboxShaders.h"
#include "VirtualShadowTestStage.h"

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
#endif

namespace sandbox {

using namespace rocks;

#if SANDBOX_POLYTE_BUILD
namespace {

using shader::ShaderFloat4;

constexpr uint32 ShadowFrames = VirtualShadowTestStage::MinFrames;
// voxel의 구멍은 이만큼에 하나보다 드물다.
constexpr uint32 HoleShare = 50;
// page를 요청으로 올리는 시험이 이만큼의 프레임 안에 모두 자세해져야 한다. 단계마다 요청이 돌아오는
// 몇 프레임과 풀을 한 바퀴 보는 여덟 프레임이 걸린다.
constexpr uint32 MaxLoadingFrames = 240;

// 가운데는 PolytePlace(0, 0)에서 잰 자리(cm)다.
struct ShadowInstance {
    Vec3d offset;
    // 반지름 100 cm 구의 배율이다. 음수면 거울로 뒤집는다.
    double scale = 1.0;
    // 0은 삼각형, 1은 거친 단계가 voxel인 구다.
    uint32 mesh = 0;
    bool still = false;
    double slack = 0.0;
    // 흔들림이 거리로 꺼지는 물체의 끄는 거리(cm)다. 방향광의 성긴 단계에서만 정적이다.
    double offsetDisableDistance = 0.0;
};

const ShadowInstance ShadowInstances[] = {
    {Vec3d(300.0, 100.0, -200.0), 1.0, 0, true},
    // 점광원에서 앞의 구를 조금 가린다.
    {Vec3d(150.0, 40.0, -60.0), 0.5, 0, false},
    {Vec3d(-350.0, 200.0, 50.0), 0.5, 0, false},
    {Vec3d(100.0, -450.0, 100.0), -1.0, 0, true},
    {Vec3d(500.0, 400.0, -100.0), 1.0, 1, true},
    {Vec3d(-200.0, -500.0, -300.0), 1.0, 1, false},
    // 거친 mip에서는 texel 몇 개뿐이다.
    {Vec3d(150.0, 250.0, 100.0), 0.15, 0, true},
    {Vec3d(-400.0, 0.0, 0.0) - VirtualShadowTestSunDirection * VirtualShadowTestHighDistance, 2.0,
     0, true, 0.2},
    // 단계 8에서는 흔들리고 9와 10에서는 서 있다.
    {Vec3d(-100.0, 550.0, -150.0), 0.9, 0, true, 0.0, 50.0}};
constexpr uint32 ShadowInstanceCount = sizeof(ShadowInstances) / sizeof(ShadowInstances[0]);
static_assert(ShadowInstanceCount <= PolyteShadowExpectation::MaxSpheres);

class PolyteVirtualShadowRun {
public:
    PolyteVirtualShadowRun(PolyteTestLog& test, graphics::Device& device, Allocator& allocator,
                           render::ShaderSet& shaders) noexcept
        : test_(test), renderer_(test, device, allocator, shaders),
          stage_(test, renderer_, allocator), shadows_(allocator), scene_(allocator),
          casters_{Array<render::VirtualShadowCaster>(allocator),
                   Array<render::VirtualShadowCaster>(allocator),
                   Array<render::VirtualShadowCaster>(allocator)} {
    }

    // loadsOnDemand면 그림자가 요청한 page만 올린다. 아니면 모두 올린 뒤에 시작한다.
    bool Open(render::ShaderSet& shaders, PolyteTestMesh& triangles, PolyteTestMesh& voxels,
              bool loadsOnDemand) noexcept;
    bool RunFrame() noexcept;
    // 같은 페이지를 요청하며 더 자세해질 것이 없을 때까지 그린 뒤 견준다.
    bool RunUntilDetailed() noexcept;
    void Close() noexcept;

private:
    bool AddScene() noexcept;
    bool BuildCasters() noexcept;
    bool AddPasses(const render::SceneGpuFrame& frame) noexcept;
    bool Draw() noexcept;
    PolyteShadowTally Compare() noexcept;

    PolyteTestLog& test_;
    PolyteTestRenderer renderer_;
    VirtualShadowTestStage stage_;
    render::PolyteVirtualShadowGpu shadows_;
    Array<ShaderFloat4> scene_;
    PolyteShadowSphere spheres_[ShadowInstanceCount];
    Array<render::VirtualShadowCaster> casters_[VirtualShadowTestLightCount];
    PolyteShadowTally total_;
    // 자원을 묶지 못해 건너뛴 그리기 수다.
    uint32 drawFailures_ = 0;
    bool loadsOnDemand_ = false;
};

bool PolyteVirtualShadowRun::Open(render::ShaderSet& shaders, PolyteTestMesh& triangles,
                                  PolyteTestMesh& voxels, bool loadsOnDemand) noexcept {
    loadsOnDemand_ = loadsOnDemand;
    if (loadsOnDemand) {
        renderer_.SetSettings(render::PolyteSettings{});
    }

    return test_.Check(shadows_.Open(shaders, shaders::Host().SharedConstantSlots()).IsOk(),
                       "the virtual shadow raster shaders open") &&
           stage_.Open(shaders) && renderer_.Track(0, triangles) && renderer_.Track(1, voxels) &&
           (loadsOnDemand || renderer_.LoadEveryPage()) &&
           test_.Check(AddScene(), "the instances are written");
}

bool PolyteVirtualShadowRun::AddScene() noexcept {
    const Mat4d turn = MakeRotation(Quatd::FromUnitAxisAngle(Vec3d(0.6, 0.0, 0.8), 0.7));
    const Vec3d base = PolytePlace(0.0, 0.0);
    for (uint32 index = 0; index < ShadowInstanceCount; ++index) {
        const ShadowInstance& instance = ShadowInstances[index];
        const double size = math::Abs(instance.scale);
        PolyteShadowSphere& sphere = spheres_[index];
        sphere.center = base + instance.offset;
        sphere.radius = 100.0 * size;
        sphere.still = instance.still;
        sphere.voxel = instance.mesh != 0;
        sphere.slack = instance.slack;
        sphere.offsetDisableDistance = instance.offsetDisableDistance;
        const Mat4d linear = Mat4d::Scale(Vec3d(instance.scale, size, size)) * turn;
        if (!AppendPolyteInstance(scene_, linear, sphere.center,
                                  renderer_.MeshRow(instance.mesh))) {
            return false;
        }

        // 모든 구의 섹션은 표의 처음부터다.
        ShaderFloat4& offsets = scene_[usize{index} * render::GpuSceneInstanceFloat4Count +
                                       render::GpuSceneWorldOffsetFloat4];
        offsets.w = 1.0f;
        offsets.y =
            static_cast<float>(instance.offsetDisableDistance * instance.offsetDisableDistance);
    }

    renderer_.LinkAttachments(scene_);
    return true;
}

bool PolyteVirtualShadowRun::BuildCasters() noexcept {
    bool ok = true;
    for (uint32 light = 0; light < VirtualShadowTestLightCount; ++light) {
        const Span<const render::VirtualShadowMap> maps = stage_.MapsOf(light);
        casters_[light].Clear();
        for (uint32 row = 0; row < ShadowInstanceCount; ++row) {
            const PolyteShadowSphere& sphere = spheres_[row];
            const uint32 touched =
                render::VirtualShadowMapsTouching(maps, sphere.center, sphere.radius);
            const uint32 flags =
                (sphere.still ? polyte_layout::PolyteDrawsStatic : 0u) |
                (sphere.offsetDisableDistance != 0.0
                     ? polyte_layout::PolyteDeforms | polyte_layout::PolyteOffsetByDistance
                     : 0u);
            ok = ok && (touched == 0 ||
                        casters_[light]
                            .TryPushBack(render::VirtualShadowCaster{row | flags, touched})
                            .IsOk());
        }

        ok = ok && !casters_[light].IsEmpty();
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

    // 섹션 둘이 모두 고정 기능 칸에 들고 숨지 않는다.
    constexpr uint32 Sections[PolyteTestShape::SectionCount] = {};
    auto scene = render::UploadFloat4Buffer(frame.graph, scene_.View(), "PolyteTestScene");
    auto noValues = UploadNoInstanceValues(frame.graph);
    auto sections =
        render::UploadUintBuffer(frame.graph, Span<const uint32>(Sections), "PolyteTestSections");
    if (!test_.Check(scene && noValues && sections, "the test inputs are made")) {
        return false;
    }

    render::PolyteVirtualShadowLight lights[VirtualShadowTestLightCount];
    for (uint32 light = 0; light < VirtualShadowTestLightCount; ++light) {
        lights[light].light = stage_.LightNumber(light);
        lights[light].casters = casters_[light].View();
    }

    render::PolyteVirtualShadowDrawInputs draws;
    draws.meshes = renderer_.Binding();
    draws.scene = scene.Value();
    draws.instanceGroups = noValues.Value();
    draws.instanceCustomData = noValues.Value();
    draws.sections = sections.Value();
    draws.maps = &stage_.Maps();
    draws.pages = pages;
    draws.poolPages = VirtualShadowTestStage::PoolPages;
    draws.lights = Span<const render::PolyteVirtualShadowLight>(lights);
    draws.bindings = &stage_.Bindings();
    draws.failures = &drawFailures_;
    return test_.Check(shadows_.AddDraws(frame, settings, draws).IsOk(),
                       "the shadow draws are recorded") &&
           stage_.EndPages(frame);
}

PolyteShadowTally PolyteVirtualShadowRun::Compare() noexcept {
    PolyteShadowTally tally;
    stage_.Compare(Span<const PolyteShadowSphere>(spheres_), tally);
    (void)test_.Check(drawFailures_ == 0, "each draw binds its resources");
    (void)test_.Check(tally.holes * HoleShare <= tally.voxels, "the voxels have few holes");
    total_.covered += tally.covered;
    total_.coveredStatic += tally.coveredStatic;
    total_.voxels += tally.voxels;
    total_.clamped += tally.clamped;
    total_.coarse += tally.coarse;
    total_.coarseStatic += tally.coarseStatic;
    return tally;
}

bool PolyteVirtualShadowRun::Draw() noexcept {
    return stage_.BeginFrame(Span<const PolyteShadowSphere>(spheres_)) && BuildCasters() &&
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

void PolyteVirtualShadowRun::Close() noexcept {
    // 시험이 빈 채로 통과하지 않는다.
    if (loadsOnDemand_) {
        (void)test_.Check(total_.coarseStatic != 0 && total_.coarse > total_.coarseStatic,
                          "both layers wait for pages at first");
    } else {
        (void)test_.Check(total_.covered > 100000 && total_.coveredStatic > 50000 &&
                              total_.voxels > 1000 && total_.clamped > 1000,
                          "the spheres cover enough texels");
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
    if (!test.Check(shape.MakeSphere(96, 192) && triangles.Build(96, 192) &&
                        voxels.BuildVoxels(shape, voxelSettings),
                    "the test meshes are built")) {
        return test.failures;
    }

    static constexpr bool LoadModes[] = {false, true};
    for (const bool loadsOnDemand : LoadModes) {
        test.area =
            loadsOnDemand ? "Polyte virtual shadows while pages load" : "Polyte virtual shadows";
        PolyteVirtualShadowRun run(test, device, allocator, *set);
        if (run.Open(*set, triangles, voxels, loadsOnDemand)) {
            bool ok = true;
            for (uint32 frame = 0; ok && frame < ShadowFrames; ++frame) {
                ok = run.RunFrame();
            }

            (void)(ok && loadsOnDemand && run.RunUntilDetailed());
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

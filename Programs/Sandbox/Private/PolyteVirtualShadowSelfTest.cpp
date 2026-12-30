#include "PolyteVirtualShadowSelfTest.h"

#include <stdio.h>

#if SANDBOX_POLYTE_BUILD
#include "PolyteShadowExpectation.h"
#include "PolyteTestMesh.h"
#include "PolyteTestRenderer.h"
#include "PolyteTestShape.h"
#include "SandboxShaders.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Vector4.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/LightGridGpu.h>
#include <Renderer/PolyteGpu.h>
#include <Renderer/PolyteVirtualShadowGpu.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/VirtualShadowCasters.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowPageRun.h>
#include <Renderer/VirtualShadowPagesGpu.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/VirtualShadowPageLayout.h>
#endif

namespace sandbox {

using namespace rocks;

#if SANDBOX_POLYTE_BUILD
namespace {

using namespace render::virtual_shadow_layout;
using render::RenderLightKind;
using shader::ShaderFloat4;

constexpr uint32 ShadowPoolPages = render::VirtualShadowMinPages;
// 새 요청이 풀에 모두 들어가도록 조금 적게 고른다.
constexpr uint32 ShadowPageBudget = 480;
constexpr uint32 ShadowFrames = 4;
constexpr uint32 MaxPageAge = 1000;
constexpr uint32 MaxMarkSide = 4;
// 거친 페이지에서는 이보다 작은 물체(texel)가 빠질 수 있다(5.2절). 문턱 4에 여유를 둔다.
constexpr double SmallCasterTexels = 8.0;
// 방향광의 가까운 면(512000 cm)보다 앞이다.
constexpr double HighCasterDistance = 600000.0;
// voxel의 구멍은 이만큼에 하나보다 드물다.
constexpr uint32 HoleShare = 50;

enum ShadowLight : uint32 {
    Lamp,
    Spot,
    Sun,
    ShadowLightCount
};

const Vec3d SunDirection(0.0, 0.6, -0.8);

// 가운데는 PolytePlace(0, 0)에서 잰 자리(cm)다.
struct ShadowInstance {
    Vec3d offset;
    // 반지름 100 cm 구의 배율이다. 음수면 거울로 뒤집는다.
    double scale = 1.0;
    // 0은 삼각형, 1은 거친 단계가 voxel인 구다.
    uint32 mesh = 0;
    bool still = false;
    double slack = 0.0;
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
    {Vec3d(-400.0, 0.0, 0.0) - SunDirection * HighCasterDistance, 2.0, 0, true, 0.2}};
constexpr uint32 ShadowInstanceCount = sizeof(ShadowInstances) / sizeof(ShadowInstances[0]);
static_assert(ShadowInstanceCount <= PolyteShadowExpectation::MaxSpheres);

class PolyteVirtualShadowRun {
public:
    PolyteVirtualShadowRun(PolyteTestLog& test, graphics::Device& device, Allocator& allocator,
                           render::ShaderSet& shaders) noexcept
        : test_(test), renderer_(test, device, allocator, shaders), shadows_(allocator),
          pages_(allocator), maps_(allocator),
          viewBlock_(allocator, shader::ShaderParameterLayoutOf<render::ViewConstants>(),
                     render::ConstantBlockLifetime::PerFrame),
          bindings_(shaders::Host().SharedConstantSlots()), scene_(allocator), marks_(allocator),
          casters_{Array<render::VirtualShadowCaster>(allocator),
                   Array<render::VirtualShadowCaster>(allocator),
                   Array<render::VirtualShadowCaster>(allocator)},
          records_(allocator), depths_(allocator) {
    }

    bool Open(render::ShaderSet& shaders, PolyteTestMesh& triangles,
              PolyteTestMesh& voxels) noexcept;
    bool RunFrame() noexcept;
    void Close() noexcept;

private:
    bool AddScene() noexcept;
    bool BuildLights() noexcept;
    bool BuildCasters() noexcept;
    bool BuildMarks() noexcept;
    bool CommitView() noexcept;
    bool AddPasses(const render::SceneGpuFrame& frame) noexcept;
    void Compare() noexcept;

    float Next(float low, float high) noexcept {
        return random_.NextFloatInRange(low, high);
    }

    PolyteTestLog& test_;
    PolyteTestRenderer renderer_;
    render::PolyteVirtualShadowGpu shadows_;
    render::VirtualShadowPagesGpu pages_;
    render::LightGridPipelines scans_;
    render::VirtualShadowMapList maps_;
    render::ConstantBlock viewBlock_;
    render::SharedConstantBindings bindings_;
    render::RenderView view_;
    RandomStream random_{9173};
    Array<ShaderFloat4> scene_;
    PolyteShadowSphere spheres_[ShadowInstanceCount];
    // 맵 목록이 준 광원의 번호다.
    uint32 lights_[ShadowLightCount] = {};
    Array<render::VirtualShadowPageMark> marks_;
    Array<render::VirtualShadowCaster> casters_[ShadowLightCount];
    Array<uint32> records_;
    Array<uint32> depths_;
    PolyteShadowTally total_;
};

bool PolyteVirtualShadowRun::Open(render::ShaderSet& shaders, PolyteTestMesh& triangles,
                                  PolyteTestMesh& voxels) noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.cameraLocation = PolytePlace(0.0, 0.0);
    desc.renderSize = IntVec2(64, 64);
    desc.bufferSize = desc.renderSize;
    desc.horizontalFov = 1.5f;
    desc.nearPlane = 10.0;
    auto view = render::MakeRenderView(desc);
    if (!test_.Check(view.IsOk(), "the view is made")) {
        return false;
    }

    view_ = view.Value();
    return test_.Check(shadows_.Open(shaders, shaders::Host().SharedConstantSlots()).IsOk(),
                       "the virtual shadow raster shaders open") &&
           test_.Check(pages_.Open(shaders).IsOk(), "the page shaders open") &&
           test_.Check(viewBlock_.Initialize().IsOk() && bindings_.Bind("View", &viewBlock_).IsOk(),
                       "the view constants are bound") &&
           renderer_.Track(0, triangles) && renderer_.Track(1, voxels) &&
           renderer_.LoadEveryPage() && test_.Check(AddScene(), "the instances are written");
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
        const Mat4d linear = Mat4d::Scale(Vec3d(instance.scale, size, size)) * turn;
        if (!AppendPolyteInstance(scene_, linear, sphere.center,
                                  renderer_.MeshRow(instance.mesh))) {
            return false;
        }

        // 모든 구의 섹션은 표의 처음부터다.
        scene_[usize{index} * render::GpuSceneInstanceFloat4Count +
               render::GpuSceneWorldOffsetFloat4]
            .w = 1.0f;
    }

    renderer_.LinkAttachments(scene_);
    return true;
}

bool PolyteVirtualShadowRun::BuildLights() noexcept {
    const Vec3d base = PolytePlace(0.0, 0.0);
    render::RenderLightDesc lamp;
    lamp.kind = RenderLightKind::Point;
    lamp.position = base + Vec3d(0.0, 0.0, 250.0);
    lamp.direction = Vec3d(0.0, 0.0, -1.0);
    lamp.tangent = Vec3d(1.0, 0.0, 0.0);
    lamp.attenuationRadius = 2000.0;
    lamp.castShadows = true;
    render::RenderLightDesc spot = lamp;
    spot.kind = RenderLightKind::Spot;
    spot.position = base + Vec3d(-900.0, 0.0, 300.0);
    spot.direction = Vec3d(0.96, 0.0, -0.28);
    spot.tangent = Vec3d(0.0, 1.0, 0.0);
    spot.cosOuterCone = 0.8f;
    render::RenderLightDesc sun = lamp;
    sun.kind = RenderLightKind::Directional;
    sun.direction = SunDirection;
    render::VirtualShadowSettings settings;
    settings.firstClipmapLevel = 8;
    settings.lastClipmapLevel = 10;
    maps_.Begin(settings);
    // 점광원은 가장 또렷한 mip부터, spot은 셋째 mip부터 둔다.
    const Result<uint32> added[ShadowLightCount] = {
        maps_.AddLocalLight(Lamp, lamp, 0.0, 250.0), maps_.AddLocalLight(Spot, spot, 2.0, 950.0),
        maps_.AddClipmap(Sun, 0, 1, sun, view_.cameraLocation)};
    bool ok = maps_.Finish().IsOk();
    for (uint32 light = 0; light < ShadowLightCount; ++light) {
        ok = ok && added[light].IsOk();
        lights_[light] = ok ? added[light].Value() : 0;
    }

    return test_.Check(ok, "the map list is built");
}

bool PolyteVirtualShadowRun::BuildCasters() noexcept {
    bool ok = true;
    for (uint32 light = 0; light < ShadowLightCount; ++light) {
        const Span<const render::VirtualShadowMap> maps =
            maps_.Maps().Slice(maps_.FirstMap(lights_[light]), maps_.MapCount(lights_[light]));
        casters_[light].Clear();
        for (uint32 row = 0; row < ShadowInstanceCount; ++row) {
            const PolyteShadowSphere& sphere = spheres_[row];
            const uint32 touched =
                render::VirtualShadowMapsTouching(maps, sphere.center, sphere.radius);
            const uint32 flags = sphere.still ? polyte_layout::PolyteDrawsStatic : 0u;
            ok = ok && (touched == 0 ||
                        casters_[light]
                            .TryPushBack(render::VirtualShadowCaster{row | flags, touched})
                            .IsOk());
        }

        ok = ok && !casters_[light].IsEmpty();
    }

    return test_.Check(ok, "the casters of each light are listed");
}

bool PolyteVirtualShadowRun::BuildMarks() noexcept {
    const Span<const render::VirtualShadowMap> maps = maps_.Maps();
    marks_.Clear();
    uint32 pages = 0;
    while (pages + MaxMarkSide * MaxMarkSide <= ShadowPageBudget) {
        const uint32 number = random_.NextUInt32Below(static_cast<uint32>(maps.Size()));
        const render::VirtualShadowMap& map = maps[number];
        const PolyteShadowSphere& sphere = spheres_[random_.NextUInt32Below(ShadowInstanceCount)];
        const Vec4d clip = render::VirtualShadowClipOf(map.projection, sphere.center);
        if (render::VirtualShadowMapsTouching(Span<const render::VirtualShadowMap>(&map, 1),
                                              sphere.center, sphere.radius) == 0 ||
            (!map.clipmap && clip.w <= sphere.radius)) {
            continue;
        }

        const uint32 mip =
            map.clipmap
                ? 0
                : map.firstMip + random_.NextUInt32Below(VirtualShadowMipCount - map.firstMip);
        const double pageTexels = static_cast<double>(VirtualShadowPageTexels << mip);
        const double reach =
            sphere.radius / render::VirtualShadowTexelSize(map.projection, clip.w) / pageTexels;
        const Vec2d center = render::VirtualShadowTexelOf(clip) * (1.0 / pageTexels);
        const int64 x = math::FloorToInt64(center.x + reach * Next(-1.1f, 1.1f));
        const int64 y = math::FloorToInt64(center.y + reach * Next(-1.1f, 1.1f));
        const int64 side = VirtualShadowMapPages >> mip;
        if (x < 0 || y < 0 || x >= side || y >= side) {
            continue;
        }

        // 작은 구가 빠질 수 있는 거친 요청은 하지 않는다.
        bool small = false;
        for (const PolyteShadowSphere& other : spheres_) {
            const double depth =
                math::Max(Dot(other.center - map.projection.origin, map.projection.axisZ), 1.0);
            const double texel = render::VirtualShadowTexelSize(map.projection, depth) *
                                 static_cast<double>(1u << mip);
            small = small || other.radius < texel * SmallCasterTexels;
        }

        render::VirtualShadowPageMark mark;
        mark.map = number;
        mark.mip = mip;
        mark.detail = small || random_.NextUInt32Below(2) == 0;
        mark.firstX = static_cast<uint32>(x);
        mark.firstY = static_cast<uint32>(y);
        const uint32 last = static_cast<uint32>(side) - 1;
        mark.lastX = math::Min(mark.firstX + random_.NextUInt32Below(MaxMarkSide), last);
        mark.lastY = math::Min(mark.firstY + random_.NextUInt32Below(MaxMarkSide), last);
        pages += (mark.lastX - mark.firstX + 1) * (mark.lastY - mark.firstY + 1);
        if (!test_.Check(marks_.TryPushBack(mark).IsOk(), "the marks allocate")) {
            return false;
        }
    }

    return true;
}

bool PolyteVirtualShadowRun::CommitView() noexcept {
    render::ViewConstants constants{};
    render::FillViewConstants(view_, view_, test_.frame, constants);
    return test_.Check(viewBlock_.SetStruct(constants).IsOk() &&
                           viewBlock_.Commit(renderer_.Device()).IsOk(),
                       "the view constants are committed");
}

bool PolyteVirtualShadowRun::AddPasses(const render::SceneGpuFrame& frame) noexcept {
    const render::PolyteSettings settings = renderer_.Polyte().Settings();
    pages_.RequestReadback(frame);
    shadows_.BeginFrame(frame, settings);
    render::VirtualShadowPagesInputs inputs;
    inputs.maps = &maps_;
    inputs.viewCount = 1;
    inputs.poolPages = ShadowPoolPages;
    inputs.maxPageAge = MaxPageAge;
    inputs.frame = test_.frame;
    inputs.scans = &scans_;
    if (!test_.Check(render::PrepareLightGridPipelines(frame.shaders, frame.cache, scans_).IsOk(),
                     "the scan pipelines are created") ||
        !test_.Check(pages_.BeginFrame(frame, inputs).IsOk(), "the frame begins")) {
        return false;
    }

    auto buffers = pages_.BeginView(frame, 0, view_.cameraLocation);
    if (!test_.Check(buffers.IsOk() && pages_.FinishView(frame, marks_.View()).IsOk(),
                     "the pages are given")) {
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

    render::PolyteVirtualShadowLight lights[ShadowLightCount];
    for (uint32 light = 0; light < ShadowLightCount; ++light) {
        lights[light].light = lights_[light];
        lights[light].casters = casters_[light].View();
    }

    render::PolyteVirtualShadowDrawInputs draws;
    draws.meshes = renderer_.Binding();
    draws.scene = scene.Value();
    draws.instanceGroups = noValues.Value();
    draws.instanceCustomData = noValues.Value();
    draws.sections = sections.Value();
    draws.maps = &maps_;
    draws.pages = &buffers.Value();
    draws.poolPages = ShadowPoolPages;
    draws.lights = Span<const render::PolyteVirtualShadowLight>(lights);
    draws.bindings = &bindings_;
    return test_.Check(shadows_.AddDraws(frame, settings, draws).IsOk(),
                       "the shadow draws are recorded") &&
           test_.Check(pages_.MergeView(frame).IsOk() && pages_.EndFrame(frame).IsOk(),
                       "the frame ends");
}

void PolyteVirtualShadowRun::Compare() noexcept {
    const uint32 row = render::VirtualShadowPoolRowPages(ShadowPoolPages);
    const usize width = usize{row} * VirtualShadowPageTexels;
    const usize layerTexels = width * ((ShadowPoolPages + row - 1) / row) * VirtualShadowPageTexels;
    const bool read =
        records_.TryResize(usize{ShadowPoolPages} * VirtualShadowRecordWords).IsOk() &&
        depths_.TryResize(layerTexels * VirtualShadowPoolLayers).IsOk() &&
        renderer_.ReadWords(pages_.Records(), 0, Span<uint32>(records_.Data(), records_.Size())) &&
        renderer_.ReadTexture(pages_.Depths(), Span<uint8>(reinterpret_cast<uint8*>(depths_.Data()),
                                                           depths_.Size() * sizeof(uint32)));
    if (!test_.Check(read, "the pool reads back")) {
        return;
    }

    const Span<const render::VirtualShadowMap> maps = maps_.Maps();
    PolyteShadowTally tally;
    uint32 used = 0;
    uint32 broken = 0;
    // 요청한 페이지가 모두 풀에 있는가를 표시마다 센다.
    usize wanted = 0;
    for (const render::VirtualShadowPageMark& mark : marks_) {
        wanted += usize{mark.lastX - mark.firstX + 1} * (mark.lastY - mark.firstY + 1);
    }

    for (uint32 page = 0; page < ShadowPoolPages; ++page) {
        const uint32* const record = &records_[usize{page} * VirtualShadowRecordWords];
        const uint32 number = record[VirtualShadowRecordMap];
        if (number == VirtualShadowNone) {
            continue;
        }

        const uint32 state = record[VirtualShadowRecordState];
        const uint32 x = state & 0xffu;
        const uint32 y = state >> VirtualShadowRecordPageYShift & 0xffu;
        const uint32 mip = state >> VirtualShadowRecordMipShift & 0xfu;
        if (number >= maps.Size() || mip >= VirtualShadowMipCount) {
            ++broken;
            continue;
        }

        ++used;
        for (const render::VirtualShadowPageMark& mark : marks_) {
            wanted -= mark.map == number && mark.mip == mip && x >= mark.firstX &&
                              x <= mark.lastX && y >= mark.firstY && y <= mark.lastY
                          ? 1u
                          : 0u;
        }

        const PolyteShadowExpectation expected(maps[number], mip,
                                               Span<const PolyteShadowSphere>(spheres_));
        for (uint32 layer = 0; layer < VirtualShadowPoolLayers; ++layer) {
            const uint32* const texels =
                &depths_[layerTexels * layer + usize{page / row} * VirtualShadowPageTexels * width +
                         usize{page % row} * VirtualShadowPageTexels];
            expected.Compare(IntVec2(static_cast<int32>(x), static_cast<int32>(y)), layer, texels,
                             width, tally);
        }
    }

    printf("    %s Polyte virtual shadows: %u pages, %u texels, %u covered (%u static), %u voxels "
           "with %u holes, %u in front of the near plane, wrong %u\n",
           test_.backend, used, tally.texels, tally.covered, tally.coveredStatic, tally.voxels,
           tally.holes, tally.clamped, tally.wrong);
    (void)test_.Check(broken == 0 && wanted == 0, "each requested page is in the pool");
    (void)test_.Check(tally.wrong == 0, "the depth of each page matches the spheres");
    (void)test_.Check(tally.holes * HoleShare <= tally.voxels, "the voxels have few holes");
    total_.covered += tally.covered;
    total_.coveredStatic += tally.coveredStatic;
    total_.voxels += tally.voxels;
    total_.clamped += tally.clamped;
}

bool PolyteVirtualShadowRun::RunFrame() noexcept {
    pages_.Collect(renderer_.Device());
    bool ok = BuildLights() && BuildCasters() && BuildMarks() && CommitView();
    ok = ok && renderer_.RunFrame([this](const render::SceneGpuFrame& frame) noexcept {
        return AddPasses(frame);
    });
    if (ok) {
        Compare();
    }

    return test_.Check(renderer_.EndFrame(), "the arena resets") && ok;
}

void PolyteVirtualShadowRun::Close() noexcept {
    // 시험이 빈 채로 통과하지 않는다.
    (void)test_.Check(total_.covered > 100000 && total_.coveredStatic > 50000 &&
                          total_.voxels > 1000 && total_.clamped > 1000,
                      "the spheres cover enough texels");
    shadows_.Release(renderer_.Device(), renderer_.Retired());
    pages_.Release(renderer_.Device(), renderer_.Retired());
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

    {
        PolyteVirtualShadowRun run(test, device, allocator, *set);
        if (run.Open(*set, triangles, voxels)) {
            bool ok = true;
            for (uint32 frame = 0; ok && frame < ShadowFrames; ++frame) {
                ok = run.RunFrame();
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

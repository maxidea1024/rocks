#include "VirtualShadowTestStage.h"

#if SANDBOX_POLYTE_BUILD
#include "SandboxShaders.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Core/Move.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/VirtualShadowScreen.h>
#include <Renderer/VirtualShadowCasters.h>
#include <Renderer/VirtualShadowProjection.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <Shared/VirtualShadowPageLayout.h>
#include <stdio.h>

namespace sandbox {

using namespace rocks;

namespace virtual_shadow_test_stage {

using namespace render::virtual_shadow_layout;

// 새 요청이 풀에 모두 들어가도록 조금 적게 고른다.
constexpr uint32 PageBudget = 480;
constexpr uint32 MaxPageAge = 1000;
constexpr uint32 MaxMarkSide = 4;
// 거친 페이지에서 빠질 수 있는 물체의 반지름(texel)이다(Docs/Design/VirtualShadows 5.2절). 움직이는
// 보통 메시의 문턱 16(VirtualShadowOverlap.rsh)에 float의 여유를 더했다. Polyte의 문턱은 더 작다.
constexpr double SmallCasterTexels = 16.1;
// 셰이더가 보는 물체의 반지름은 구를 감싸는 상자의 대각선의 반이다.
constexpr double BoxRadius = 1.7320508;
// VirtualShadowSettings::normalBias다.
constexpr float NormalBias = 0.5f;
// 점광원과 방향광이 움직이는 마지막 프레임이다(첫 프레임은 0). 그 뒤로는 가만히 있다. 몇 번을 이어
// 움직이면 정적 층을 쓰지 않고, 멈추면 다시 쓴다.
constexpr uint32 LastMovingFrame = 4;
static_assert(LastMovingFrame > render::VirtualShadowUncachedChanges &&
              LastMovingFrame + 1 < VirtualShadowTestStage::MinFrames);
// 한 프레임에 점광원이 옮겨 가는 거리(cm)와 방향광이 도는 양이다. 멀리 있는 물체(600000 cm)도
// clipmap 안에 남을 만큼 작다.
constexpr double LampStep = 5.0;
constexpr double SunStep = 0.0001;

// 거친 페이지에 그려지지 않을 수 있는 구인가다. 셰이더(VirtualShadowProjectedRadius)처럼 원근의
// 크기를 광원까지의 거리로 잰다. 면의 깊이로 재면 옆으로 벗어난 구를 크게 본다.
bool MayBeSkipped(const render::VirtualShadowMap& map, uint32 mip,
                  const PolyteShadowSphere& sphere) noexcept {
    if (sphere.missing ||
        render::VirtualShadowMapsTouching(Span<const render::VirtualShadowMap>(&map, 1),
                                          sphere.center, sphere.radius) == 0) {
        return false;
    }

    const double distance =
        map.clipmap ? 1.0 : math::Max((sphere.center - map.projection.origin).Length(), 1.0);
    const double texel =
        render::VirtualShadowTexelSize(map.projection, distance) * static_cast<double>(1u << mip);
    return sphere.radius * BoxRadius < texel * SmallCasterTexels;
}

class SphereCheck final : public VirtualShadowPageCheck {
public:
    SphereCheck(Span<const PolyteShadowSphere> spheres, PolyteShadowTally& tally) noexcept
        : spheres_(spheres), tally_(tally) {
    }

    void Check(const VirtualShadowTestPage& page) noexcept override {
        const PolyteShadowExpectation expected(page.map, page.mip, spheres_);
        expected.Compare(page.page, page.layer, page.texels, page.rowTexels, tally_);
    }

private:
    Span<const PolyteShadowSphere> spheres_;
    PolyteShadowTally& tally_;
};

} // namespace virtual_shadow_test_stage

VirtualShadowTestStage::VirtualShadowTestStage(PolyteTestLog& log, PolyteTestRenderer& renderer,
                                               Allocator& allocator) noexcept
    : test_(log), renderer_(renderer), pages_(allocator), maps_(allocator),
      viewBlock_(allocator, shader::ShaderParameterLayoutOf<render::ViewConstants>(),
                 render::ConstantBlockLifetime::PerFrame),
      bindings_(shaders::Host().SharedConstantSlots()), marks_(allocator), records_(allocator),
      depths_(allocator) {
}

bool VirtualShadowTestStage::Open(render::ShaderSet& shaders) noexcept {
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
    return test_.Check(pages_.Open(shaders).IsOk(), "the page shaders open") &&
           test_.Check(viewBlock_.Initialize().IsOk() && bindings_.Bind("View", &viewBlock_).IsOk(),
                       "the view constants are bound");
}

render::VirtualShadowScreen VirtualShadowTestStage::Screen() const noexcept {
    return render::VirtualShadowScreenOf(view_, virtual_shadow_test_stage::NormalBias);
}

bool VirtualShadowTestStage::BeginFrame(Span<const PolyteShadowSphere> spheres) noexcept {
    pages_.Collect(renderer_.Device());
    return BuildLights() && BuildMarks(spheres) && CommitView();
}

bool VirtualShadowTestStage::BuildLights() noexcept {
    using namespace virtual_shadow_test_stage;
    const Vec3d base = PolytePlace(0.0, 0.0);
    const double moved = math::Min(frames_++, LastMovingFrame);
    render::RenderLightDesc lamp;
    lamp.kind = render::RenderLightKind::Point;
    lamp.position = base + Vec3d(0.0, 0.0, 250.0);
    // 광원의 direction은 빛이 오는 쪽이다.
    lamp.direction = Vec3d(0.0, 0.0, 1.0);
    lamp.tangent = Vec3d(1.0, 0.0, 0.0);
    lamp.attenuationRadius = 2000.0;
    lamp.castShadows = true;
    render::RenderLightDesc spot = lamp;
    spot.kind = render::RenderLightKind::Spot;
    spot.position = base + Vec3d(-900.0, 0.0, 300.0);
    spot.direction = Vec3d(-0.96, 0.0, 0.28);
    spot.tangent = Vec3d(0.0, 1.0, 0.0);
    spot.cosOuterCone = 0.8f;
    render::RenderLightDesc sun = lamp;
    sun.kind = render::RenderLightKind::Directional;
    sun.direction = VirtualShadowTestSunDirection * -1.0;
    // spot은 늘 가만히 있다.
    lamp.position.x += moved * LampStep;
    sun.direction = (sun.direction + Vec3d(0.0, moved * SunStep, 0.0)).NormalizedOr(sun.direction);
    render::VirtualShadowSettings settings;
    settings.firstClipmapLevel = 8;
    settings.lastClipmapLevel = 10;
    maps_.Begin(settings);
    // 점광원은 가장 또렷한 mip부터, spot은 셋째 mip부터 둔다.
    const Result<uint32> added[VirtualShadowTestLightCount] = {
        maps_.AddLocalLight(VirtualShadowTestLamp, lamp, 0.0, 250.0),
        maps_.AddLocalLight(VirtualShadowTestSpot, spot, 2.0, 950.0),
        maps_.AddClipmap(VirtualShadowTestSun, 0, 1, sun, view_.cameraLocation)};
    bool ok = maps_.Finish().IsOk();
    for (uint32 light = 0; light < VirtualShadowTestLightCount; ++light) {
        ok = ok && added[light].IsOk();
        lights_[light] = ok ? added[light].Value() : 0;
    }

    return test_.Check(ok, "the map list is built");
}

bool VirtualShadowTestStage::BuildMarks(Span<const PolyteShadowSphere> spheres) noexcept {
    using namespace virtual_shadow_test_stage;
    const Span<const render::VirtualShadowMap> maps = maps_.Maps();
    marks_.Clear();
    uint32 pages = 0;
    while (pages + MaxMarkSide * MaxMarkSide <= PageBudget) {
        const uint32 number = random_.NextUInt32Below(static_cast<uint32>(maps.Size()));
        const render::VirtualShadowMap& map = maps[number];
        const PolyteShadowSphere& sphere =
            spheres[random_.NextUInt32Below(static_cast<uint32>(spheres.Size()))];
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
        for (const PolyteShadowSphere& other : spheres) {
            small = small || MayBeSkipped(map, mip, other);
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

bool VirtualShadowTestStage::CommitView() noexcept {
    render::ViewConstants constants{};
    render::FillViewConstants(view_, view_, test_.frame, constants);
    return test_.Check(viewBlock_.SetStruct(constants).IsOk() &&
                           viewBlock_.Commit(renderer_.Device()).IsOk(),
                       "the view constants are committed");
}

const render::VirtualShadowPageBuffers*
VirtualShadowTestStage::AddPages(const render::SceneGpuFrame& frame) noexcept {
    pages_.RequestReadback(frame);
    render::VirtualShadowPagesInputs inputs;
    inputs.maps = &maps_;
    inputs.viewCount = 1;
    inputs.poolPages = PoolPages;
    inputs.maxPageAge = virtual_shadow_test_stage::MaxPageAge;
    inputs.frame = test_.frame;
    inputs.scans = &scans_;
    if (!test_.Check(render::PrepareLightGridPipelines(frame.shaders, frame.cache, scans_).IsOk(),
                     "the scan pipelines are created") ||
        !test_.Check(pages_.BeginFrame(frame, inputs).IsOk(), "the page frame begins")) {
        return nullptr;
    }

    auto buffers = pages_.BeginView(frame, 0, Screen());
    if (!test_.Check(buffers.IsOk() && pages_.FinishView(frame, marks_.View()).IsOk(),
                     "the pages are given")) {
        return nullptr;
    }

    buffers_ = buffers.Value();
    return &buffers_;
}

bool VirtualShadowTestStage::EndPages(const render::SceneGpuFrame& frame) noexcept {
    return test_.Check(pages_.MergeView(frame).IsOk() && pages_.EndFrame(frame).IsOk(),
                       "the page frame ends");
}

uint32 VirtualShadowTestStage::VisitPages(VirtualShadowPageCheck& check) noexcept {
    using namespace virtual_shadow_test_stage;
    const uint32 row = render::VirtualShadowPoolRowPages(PoolPages);
    const usize width = usize{row} * VirtualShadowPageTexels;
    const usize layerTexels = width * ((PoolPages + row - 1) / row) * VirtualShadowPageTexels;
    const bool read =
        records_.TryResize(usize{PoolPages} * VirtualShadowRecordWords).IsOk() &&
        depths_.TryResize(layerTexels * VirtualShadowPoolLayers).IsOk() &&
        renderer_.ReadWords(pages_.Records(), 0, Span<uint32>(records_.Data(), records_.Size())) &&
        renderer_.ReadTexture(pages_.Depths(), Span<uint8>(reinterpret_cast<uint8*>(depths_.Data()),
                                                           depths_.Size() * sizeof(uint32)));
    if (!test_.Check(read, "the pool reads back")) {
        return 0;
    }

    const Span<const render::VirtualShadowMap> maps = maps_.Maps();
    uint32 used = 0;
    uint32 broken = 0;
    // 요청한 페이지가 모두 풀에 있는가를 표시마다 센다.
    usize wanted = 0;
    for (const render::VirtualShadowPageMark& mark : marks_) {
        wanted += usize{mark.lastX - mark.firstX + 1} * (mark.lastY - mark.firstY + 1);
    }

    for (uint32 page = 0; page < PoolPages; ++page) {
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

        for (uint32 layer = 0; layer < VirtualShadowPoolLayers; ++layer) {
            // 정적 층을 쓰지 않는 맵은 그 층을 그리지도 지우지도 않는다.
            if (layer == VirtualShadowPoolStaticLayer && !maps[number].usesStaticLayer) {
                ++uncachedPages_;
                continue;
            }

            const uint32* const texels =
                &depths_[layerTexels * layer + usize{page / row} * VirtualShadowPageTexels * width +
                         usize{page % row} * VirtualShadowPageTexels];
            check.Check({maps[number], mip, IntVec2(static_cast<int32>(x), static_cast<int32>(y)),
                         layer, texels, width});
        }
    }

    (void)test_.Check(broken == 0 && wanted == 0, "each requested page is in the pool");
    return used;
}

void VirtualShadowTestStage::Compare(Span<const PolyteShadowSphere> spheres,
                                     PolyteShadowTally& tally) noexcept {
    virtual_shadow_test_stage::SphereCheck check(spheres, tally);
    const uint32 used = VisitPages(check);

    printf("    %s %s: %u pages, %u texels, %u covered (%u static), %u voxels with %u holes, "
           "%u in front of the near plane, wrong %u\n",
           test_.backend, test_.area, used, tally.texels, tally.covered, tally.coveredStatic,
           tally.voxels, tally.holes, tally.clamped, tally.wrong);
    (void)test_.Check(tally.wrong == 0, "the depth of each page matches the spheres");
}

void VirtualShadowTestStage::Close() noexcept {
    (void)test_.Check(uncachedPages_ != 0, "the moving lights drew pages without a static layer");
    pages_.Release(renderer_.Device(), renderer_.Retired());
}

} // namespace sandbox
#endif

#include "VirtualShadowTestStage.h"
#include "VirtualShadowTestSettings.h"

#if SANDBOX_POLYTE_BUILD
#include "SandboxShaders.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Core/Move.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/PolyteGpu.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/VirtualShadowScreen.h>
#include <Renderer/VirtualShadowCasters.h>
#include <Renderer/VirtualShadowCoarsePages.h>
#include <Renderer/VirtualShadowDetail.h>
#include <Renderer/VirtualShadowProjection.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <Renderer/VirtualShadowSettings.h>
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
// 구마다 맵마다 하나씩 먼저 하는 요청의 가장 긴 변과, 맵 밖을 골랐을 때 다시 고르는 횟수다. 구
// MaxSpheres개가 맵 다섯에 닿아도 PageBudget 안이다.
constexpr uint32 SmallMarkSide = 2;
constexpr uint32 MarkAttempts = 8;
static_assert(PolyteShadowExpectation::MaxSpheres * 5 * SmallMarkSide * SmallMarkSide <=
              PageBudget);
// 거친 페이지에서 빠질 수 있는 물체의 반지름(texel)이다(Docs/Design/VirtualShadows 5.2절). 움직이는
// 보통 메시의 문턱 16(VirtualShadowOverlap.rsh)에 float의 여유를 더했다. Polyte의 문턱은 더 작다.
constexpr double SmallCasterTexels = 16.1;
// 셰이더가 보는 물체의 반지름은 구를 감싸는 상자의 대각선의 반이다.
constexpr double BoxRadius = 1.7320508;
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
    SphereCheck(Span<const PolyteShadowSphere> spheres, PolyteShadowTally& tally,
                bool dense) noexcept
        : spheres_(spheres), tally_(tally), dense_(dense) {
    }

    void Check(const VirtualShadowTestPage& page) noexcept override {
        // 동적 층은 정적 층을 복사해 시작한다.
        const bool fixed = page.layer == VirtualShadowPoolStaticLayer;
        const uint32 coarse =
            VirtualShadowStaticLodPending | (fixed ? 0u : VirtualShadowDynamicLodPending);
        if ((page.state & coarse) != 0) {
            ++tally_.coarse;
            tally_.coarseStatic += fixed ? 1u : 0u;
            return;
        }

        const PolyteShadowExpectation expected(page.map, page.mip, spheres_);
        expected.Compare(page, tally_, dense_);
    }

private:
    Span<const PolyteShadowSphere> spheres_;
    PolyteShadowTally& tally_;
    bool dense_;
};

} // namespace virtual_shadow_test_stage

VirtualShadowTestStage::VirtualShadowTestStage(PolyteTestLog& log, PolyteTestRenderer& renderer,
                                               Allocator& allocator) noexcept
    : test_(log), renderer_(renderer), pages_(allocator), maps_(allocator),
      viewBlock_(allocator, shader::ShaderParameterLayoutOf<render::ViewConstants>(),
                 render::ConstantBlockLifetime::PerFrame),
      bindings_(shaders::Host().SharedConstantSlots()), marks_(allocator), cells_(allocator),
      records_(allocator), depths_(allocator) {
}

bool VirtualShadowTestStage::Open(render::ShaderSet& shaders) noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.cameraLocation = PolytePlace(0.0, 0.0) + cameraOffset_;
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
    return render::VirtualShadowScreenOf(view_, PlainVirtualShadowSettings());
}

bool VirtualShadowTestStage::BeginFrame(Span<const PolyteShadowSphere> spheres) noexcept {
    pages_.Collect(renderer_.Device());
    return BuildLights() && (holdsMarks_ || BuildMarks(spheres)) && CommitView();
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
    render::VirtualShadowSettings settings = PlainVirtualShadowSettings();
    settings.firstClipmapLevel = 8;
    settings.lastClipmapLevel = 10;
    maps_.Begin(settings);
    // 점광원은 가장 또렷한 mip부터, spot은 셋째 mip부터 둔다. 모든 구를 요청하는 장면은 점광원을
    // 한 단계 거칠게 시작해, compute로 그릴 수 있는 크기의 삼각형이 많게 한다.
    const double lampMip = coversEachSphere_ ? 1.0 : 0.0;
    const Result<uint32> added[VirtualShadowTestLightCount] = {
        maps_.AddLocalLight(VirtualShadowTestLamp, lamp, lampMip, 250.0),
        maps_.AddLocalLight(VirtualShadowTestSpot, spot, 2.0, 950.0),
        maps_.AddClipmap(VirtualShadowTestSun, 0, 1, sun, view_.cameraLocation)};
    if (added[VirtualShadowTestSun]) {
        // 단계 8–10의 문턱이 32, 64, 128 cm다.
        maps_.SetWorldOffsetShift(
            added[VirtualShadowTestSun].Value(),
            render::VirtualShadowWorldOffsetShift(0.0, settings.worldOffsetLodBias));
        if (endsDynamicDepth_) {
            maps_.SetDynamicDepthEnd(added[VirtualShadowTestSun].Value(), dynamicDepthBias_);
        }
    }

    bool ok = maps_.Finish().IsOk();
    for (uint32 light = 0; light < VirtualShadowTestLightCount; ++light) {
        ok = ok && added[light].IsOk();
        lights_[light] = ok ? added[light].Value() : 0;
    }

    return test_.Check(ok, "the map list is built");
}

bool VirtualShadowTestStage::BuildMarks(Span<const PolyteShadowSphere> spheres) noexcept {
    using namespace virtual_shadow_test_stage;
    const uint32 maps = static_cast<uint32>(maps_.Maps().Size());
    marks_.Clear();
    cells_.Clear();
    uint32 pages = 0;
    for (uint32 pair = 0; coversEachSphere_ && pair < maps * spheres.Size(); ++pair) {
        for (uint32 attempt = 0; attempt < MarkAttempts; ++attempt) {
            const uint32 before = pages;
            if (!AddMark(pair % maps, spheres, pair / maps, SmallMarkSide, pages)) {
                return false;
            }

            if (pages != before) {
                break;
            }
        }
    }

    while (pages + MaxMarkSide * MaxMarkSide <= PageBudget) {
        const uint32 number = random_.NextUInt32Below(maps);
        const uint32 sphere = random_.NextUInt32Below(static_cast<uint32>(spheres.Size()));
        if (!AddMark(number, spheres, sphere, MaxMarkSide, pages)) {
            return false;
        }
    }

    return true;
}

bool VirtualShadowTestStage::AddMark(uint32 number, Span<const PolyteShadowSphere> spheres,
                                     uint32 target, uint32 maxSide, uint32& pages) noexcept {
    using namespace virtual_shadow_test_stage;
    const render::VirtualShadowMap& map = maps_.Maps()[number];
    const PolyteShadowSphere& sphere = spheres[target];
    const Vec4d clip = render::VirtualShadowClipOf(map.projection, sphere.center);
    if (render::VirtualShadowMapsTouching(Span<const render::VirtualShadowMap>(&map, 1),
                                          sphere.center, sphere.radius) == 0 ||
        (!map.clipmap && clip.w <= sphere.radius)) {
        return true;
    }

    const uint32 mip =
        map.clipmap ? 0
                    : map.firstMip + random_.NextUInt32Below(VirtualShadowMipCount - map.firstMip);
    const double pageTexels = static_cast<double>(VirtualShadowPageTexels << mip);
    const double reach =
        sphere.radius / render::VirtualShadowTexelSize(map.projection, clip.w) / pageTexels;
    const Vec2d center = render::VirtualShadowTexelOf(clip) * (1.0 / pageTexels);
    const int64 x = math::FloorToInt64(center.x + reach * Next(-1.1f, 1.1f));
    const int64 y = math::FloorToInt64(center.y + reach * Next(-1.1f, 1.1f));
    const int64 side = VirtualShadowMapPages >> mip;
    if (x < 0 || y < 0 || x >= side || y >= side) {
        return true;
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
    mark.lastX = math::Min(mark.firstX + random_.NextUInt32Below(maxSide), last);
    mark.lastY = math::Min(mark.firstY + random_.NextUInt32Below(maxSide), last);
    pages += (mark.lastX - mark.firstX + 1) * (mark.lastY - mark.firstY + 1);
    return test_.Check(marks_.TryPushBack(mark).IsOk() && AddCells(mark), "the marks allocate");
}

// 요청한 페이지의 칸을 켠다. 표시 셋 가운데 하나는 일부만 켜서, 거르는 pass가 켠 칸에 닿는 것을
// 빠뜨리지 않는지 본다.
bool VirtualShadowTestStage::AddCells(const render::VirtualShadowPageMark& mark) noexcept {
    using namespace virtual_shadow_test_stage;
    // 거친 페이지의 칸은 셰이더가 모두 켠다.
    if (!mark.detail || !render::CullsByVirtualShadowMask(maps_.Maps()[mark.map])) {
        return true;
    }

    render::VirtualShadowCellMark cells;
    cells.map = mark.map;
    cells.firstX = mark.firstX * VirtualShadowMaskCells;
    cells.firstY = mark.firstY * VirtualShadowMaskCells;
    cells.lastX = mark.lastX * VirtualShadowMaskCells + VirtualShadowMaskCells - 1;
    cells.lastY = mark.lastY * VirtualShadowMaskCells + VirtualShadowMaskCells - 1;
    if (random_.NextUInt32Below(3) == 0) {
        cells.firstX += random_.NextUInt32Below(cells.lastX - cells.firstX + 1);
        cells.firstY += random_.NextUInt32Below(cells.lastY - cells.firstY + 1);
        cells.lastX -= random_.NextUInt32Below(cells.lastX - cells.firstX + 1);
        cells.lastY -= random_.NextUInt32Below(cells.lastY - cells.firstY + 1);
    }

    return cells_.TryPushBack(cells).IsOk();
}

uint64 VirtualShadowTestStage::LitCells(const render::VirtualShadowMap& map, uint32 pageX,
                                        uint32 pageY) const noexcept {
    using namespace virtual_shadow_test_stage;
    if (!render::CullsByVirtualShadowMask(map)) {
        return NumericLimits<uint64>::Max();
    }

    const uint32 number = static_cast<uint32>(&map - maps_.Maps().Data());
    for (const render::VirtualShadowPageMark& mark : marks_) {
        if (!mark.detail && mark.map == number && pageX >= mark.firstX && pageX <= mark.lastX &&
            pageY >= mark.firstY && pageY <= mark.lastY) {
            return NumericLimits<uint64>::Max();
        }
    }

    uint64 bits = 0;
    for (const render::VirtualShadowCellMark& mark : cells_) {
        for (uint32 cell = 0; cell < VirtualShadowMaskCells * VirtualShadowMaskCells; ++cell) {
            const uint32 x = pageX * VirtualShadowMaskCells + cell % VirtualShadowMaskCells;
            const uint32 y = pageY * VirtualShadowMaskCells + cell / VirtualShadowMaskCells;
            const bool lit = mark.map == number && x >= mark.firstX && x <= mark.lastX &&
                             y >= mark.firstY && y <= mark.lastY;
            bits |= lit ? uint64{1} << cell : 0u;
        }
    }

    return bits;
}

bool VirtualShadowTestStage::IsLit(const render::VirtualShadowMap& map,
                                   const Vec2d& texel) const noexcept {
    using namespace virtual_shadow_test_stage;
    if (!render::CullsByVirtualShadowMask(map)) {
        return true;
    }

    // 셰이더가 이웃 texel을 읽을 수 있다.
    constexpr double Last = VirtualShadowMapTexels - 1.0;
    for (uint32 corner = 0; corner < 4; ++corner) {
        const uint32 x = static_cast<uint32>(
                             math::Clamp(texel.x + ((corner & 1u) != 0 ? 1.0 : -1.0), 0.0, Last)) /
                         VirtualShadowMaskCellTexels;
        const uint32 y = static_cast<uint32>(
                             math::Clamp(texel.y + ((corner & 2u) != 0 ? 1.0 : -1.0), 0.0, Last)) /
                         VirtualShadowMaskCellTexels;
        const uint32 cell =
            y % VirtualShadowMaskCells * VirtualShadowMaskCells + x % VirtualShadowMaskCells;
        if ((LitCells(map, x / VirtualShadowMaskCells, y / VirtualShadowMaskCells) >> cell & 1u) ==
            0) {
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
    inputs.redrawAll = redrawsAll_;
    inputs.occlusion = occlusion_;
    const render::PolyteBinding* const meshes = renderer_.Binding();
    inputs.polyteRevision = meshes == nullptr ? 0u : meshes->revision;
    inputs.invalidateOnLodDelta = true;
    if (!test_.Check(render::PrepareLightGridPipelines(frame.shaders, frame.cache, scans_).IsOk(),
                     "the scan pipelines are created") ||
        !test_.Check(pages_.BeginFrame(frame, inputs).IsOk(), "the page frame begins")) {
        return nullptr;
    }

    auto buffers = pages_.BeginView(frame, 0, Screen());
    if (!test_.Check(buffers.IsOk() &&
                         pages_.FinishView(frame, marks_.View(), cells_.View()).IsOk(),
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

bool VirtualShadowTestStage::ReadRecords() noexcept {
    using namespace virtual_shadow_test_stage;
    return records_.TryResize(usize{PoolPages} * VirtualShadowRecordWords).IsOk() &&
           renderer_.ReadWords(pages_.Records(), 0, Span<uint32>(records_.Data(), records_.Size()));
}

bool VirtualShadowTestStage::WaitsForDetail() noexcept {
    using namespace virtual_shadow_test_stage;
    if (!test_.Check(ReadRecords(), "the page records read back")) {
        return false;
    }

    for (uint32 page = 0; page < PoolPages; ++page) {
        const uint32* const record = &records_[usize{page} * VirtualShadowRecordWords];
        const uint32 state = record[VirtualShadowRecordState];
        if (record[VirtualShadowRecordMap] == VirtualShadowNone ||
            (state & (VirtualShadowStaticLodPending | VirtualShadowDynamicLodPending)) == 0) {
            continue;
        }

        const uint32 x = state & 0xffu;
        const uint32 y = state >> VirtualShadowRecordPageYShift & 0xffu;
        const uint32 mip = state >> VirtualShadowRecordMipShift & 0xfu;
        for (const render::VirtualShadowPageMark& mark : marks_) {
            if (mark.map == record[VirtualShadowRecordMap] && mark.mip == mip && x >= mark.firstX &&
                x <= mark.lastX && y >= mark.firstY && y <= mark.lastY) {
                return true;
            }
        }
    }

    return false;
}

uint32 VirtualShadowTestStage::VisitPages(VirtualShadowPageCheck& check) noexcept {
    using namespace virtual_shadow_test_stage;
    const uint32 row = render::VirtualShadowPoolRowPages(PoolPages);
    const usize width = usize{row} * VirtualShadowPageTexels;
    const usize layerTexels = width * ((PoolPages + row - 1) / row) * VirtualShadowPageTexels;
    const bool read =
        ReadRecords() && depths_.TryResize(layerTexels * VirtualShadowPoolLayers).IsOk() &&
        renderer_.ReadTexture(pages_.Depths(), Span<uint8>(reinterpret_cast<uint8*>(depths_.Data()),
                                                           depths_.Size() * sizeof(uint32)));
    if (!test_.Check(read, "the pool reads back")) {
        return 0;
    }

    const Span<const render::VirtualShadowMap> maps = maps_.Maps();
    uint32 used = 0;
    uint32 broken = 0;
    // 요청했는데 그릴 준비가 되지 않은 층의 수다. 그렸는지는 깊이로 견준다.
    uint32 unprepared = 0;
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
        bool requested = false;
        for (const render::VirtualShadowPageMark& mark : marks_) {
            const bool covers = mark.map == number && mark.mip == mip && x >= mark.firstX &&
                                x <= mark.lastX && y >= mark.firstY && y <= mark.lastY;
            wanted -= covers ? 1u : 0u;
            requested = requested || covers;
        }

        for (uint32 layer = 0; layer < VirtualShadowPoolLayers; ++layer) {
            // 정적 층을 쓰지 않는 맵은 그 층을 그리지도 지우지도 않는다.
            if (layer == VirtualShadowPoolStaticLayer && !maps[number].usesStaticLayer) {
                ++uncachedPages_;
                continue;
            }

            // 이번에 요청하지 않은 페이지의 버려진 층에는 지난 물체가 남아 있다. 다음에 요청하면
            // 지우고 다시 그리므로 아무도 읽지 않는다. 받는 곳 mask로 거르는 맵에서 화소가 읽는
            // 페이지는 그린 층도 늘 버려진 것으로 적는다.
            const uint32 valid = layer == VirtualShadowPoolStaticLayer ? VirtualShadowStaticValid
                                                                       : VirtualShadowDynamicValid;
            if ((state & valid) == 0) {
                if (!requested) {
                    continue;
                }

                const bool partial = render::CullsByVirtualShadowMask(maps[number]) &&
                                     (state & VirtualShadowCoarseRequest) == 0;
                unprepared += partial ? 0u : 1u;
            }

            const uint32* const texels =
                &depths_[layerTexels * layer + usize{page / row} * VirtualShadowPageTexels * width +
                         usize{page % row} * VirtualShadowPageTexels];
            // 정적 층은 거르지 않는다. 지난 프레임에 그린 페이지는 켠 칸이 없어 견주지 않는다.
            const uint64 cells = layer == VirtualShadowPoolStaticLayer
                                     ? NumericLimits<uint64>::Max()
                                     : LitCells(maps[number], x, y);
            check.Check({maps[number], mip, IntVec2(static_cast<int32>(x), static_cast<int32>(y)),
                         layer, texels, width, state, cells, requested});
        }
    }

    (void)test_.Check(broken == 0 && wanted == 0, "each requested page is in the pool");
    (void)test_.Check(unprepared == 0, "each layer of a requested page is prepared");
    return used;
}

void VirtualShadowTestStage::Compare(Span<const PolyteShadowSphere> spheres,
                                     PolyteShadowTally& tally) noexcept {
    virtual_shadow_test_stage::SphereCheck check(spheres, tally, dense_);
    const uint32 used = VisitPages(check);

    printf("    %s %s: %u pages, %u texels, %u covered (%u static), %u voxels with %u holes, "
           "%u in front of the near plane, %u coarse layers (%u static), wrong %u\n",
           test_.backend, test_.area, used, tally.texels, tally.covered, tally.coveredStatic,
           tally.voxels, tally.holes, tally.clamped, tally.coarse, tally.coarseStatic, tally.wrong);
    (void)test_.Check(tally.wrong == 0, "the depth of each page matches the spheres");
}

void VirtualShadowTestStage::Close() noexcept {
    (void)test_.Check(uncachedPages_ != 0, "the moving lights drew pages without a static layer");
    pages_.Release(renderer_.Device(), renderer_.Retired());
}

} // namespace sandbox
#endif

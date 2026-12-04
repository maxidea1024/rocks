#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/Renderer.h>
#include <Renderer/ShadowSetup.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// RS3a 렌더러 그림자 프레임 시험이다(Docs/Design/Renderer 26.2–26.4절): 그림자 directional 하나
// (priority 우선, 나머지 계수), view마다 CSM(분할 화면 두 view), 공유 local(spot 하나·point 면
// 여섯), castShadows 거짓은 그림자 없음, local 상한, atlas 배치와 범위 표.
using namespace rocks;

namespace renderer_shadows_tests_file {

using render::RenderLightAdd;
using render::RenderLightDesc;
using render::RenderLightId;
using render::ShadowViewKind;

namespace {

RenderLightId Light(uint32 index) noexcept {
    return RenderLightId{SlotHandle{index, 1}};
}

RenderLightDesc Sun(int32 priority, bool castShadows) noexcept {
    RenderLightDesc light;
    light.kind = render::RenderLightKind::Directional;
    light.direction = Vec3d(0.0, 0.0, 1.0);
    light.tangent = Vec3d(1.0, 0.0, 0.0);
    light.color = Vec3d(1.0, 1.0, 1.0);
    light.forwardShadingPriority = priority;
    light.castShadows = castShadows;
    return light;
}

RenderLightDesc Local(render::RenderLightKind kind, const Vec3d& position,
                      bool castShadows) noexcept {
    RenderLightDesc light;
    light.kind = kind;
    light.position = position;
    light.direction = Vec3d(-1.0, 0.0, 0.0);
    light.tangent = Vec3d(0.0, 0.0, 1.0);
    light.color = Vec3d(1.0, 1.0, 1.0);
    light.attenuationRadius = 400.0;
    light.castShadows = castShadows;
    if (kind == render::RenderLightKind::Spot) {
        light.cosOuterCone = 0.7f;
        light.invCosConeDifference = 10.0f;
    }

    return light;
}

render::ViewDesc View(uint32 index, int32 x) noexcept {
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{index, 1}};
    view.horizontalFov = math::HalfPi<double>;
    view.nearPlane = 10.0;
    view.renderSize = IntVec2(640, 720);
    view.bufferSize = IntVec2(1280, 720);
    view.viewRectMin = IntVec2(x, 0);
    return view;
}

} // namespace

// 두 view(분할 화면)·그림자 directional 둘(priority 1이 이긴다)·그림자 없는 directional·spot·point·
// 그림자 없는 point: 그림자 view = 2 × 4단 + spot 1 + point 6, directional 계수 1.
TEST(RendererShadows_FrameSelectsLightsAndPacks) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc{&scheduler, render::DefaultFrameSlots};
    render::Renderer renderer(allocator, desc);
    const RenderLightAdd adds[] = {
        {Light(0), Sun(0, true)},
        {Light(1), Sun(1, true)},
        {Light(2), Sun(5, false)},
        {Light(3), Local(render::RenderLightKind::Spot, Vec3d(300.0, 50.0, 0.0), true)},
        {Light(4), Local(render::RenderLightKind::Point, Vec3d(300.0, -50.0, 0.0), true)},
        {Light(5), Local(render::RenderLightKind::Point, Vec3d(300.0, 0.0, 80.0), false)}};
    const render::ViewDesc views[] = {View(0, 0), View(1, 640)};
    render::RendererFramePacket packet;
    packet.scene = render::RenderSceneId{21, 1, 0};
    packet.views = views;
    packet.changes.lightAdds = adds;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    const render::ShadowFrame& shadows = renderer.Shadows();
    REQUIRE(shadows.views.Size() == 2u * 4u + 1u + render::ShadowPointFaceCount);
    REQUIRE(shadows.ranges.Size() == shadows.views.Size());
    CHECK(shadows.droppedDirectional == 1 && shadows.droppedLocal == 0);
    // view별 CSM이 먼저(view 0의 단 0–3, view 1의 단 0–3)이고 광원은 priority 1(행 1)이다.
    for (uint32 index = 0; index < 8; ++index) {
        const render::ShadowViewSetup& cascade = shadows.views[index];
        CHECK(cascade.kind == ShadowViewKind::Cascade && cascade.lightRow == 1);
        CHECK(cascade.viewIndex == index / 4 && cascade.index == index % 4);
    }

    uint32 spots = 0;
    uint32 faces = 0;
    for (usize index = 8; index < shadows.views.Size(); ++index) {
        const render::ShadowViewSetup& local = shadows.views[index];
        spots += local.kind == ShadowViewKind::Spot && local.lightRow == 3 ? 1u : 0u;
        faces += local.kind == ShadowViewKind::PointFace && local.lightRow == 4 ? 1u : 0u;
    }

    CHECK(spots == 1 && faces == render::ShadowPointFaceCount);
    // 모두 atlas 안에 놓인다(겹침 검사는 ShadowSetup 시험).
    for (const render::ShadowViewSetup& view : shadows.views) {
        CHECK(view.placed && view.atlasX + view.tileResolution <= shadows.atlas.size &&
              view.atlasY + view.tileResolution <= shadows.atlas.size);
    }

    // caster가 없으면 묶음이 없다.
    CHECK(shadows.batches.IsEmpty());

    // view별 광원 데이터의 그림자 칸(26.7절): 그림자 directional은 그 view의 단 넷, spot은 하나,
    // 그림자 없는 광원은 0이다.
    for (usize viewIndex = 0; viewIndex < renderer.Views().Size(); ++viewIndex) {
        const render::RenderViewResult& view = renderer.Views()[viewIndex];
        const auto shadowSlot = [&](usize slot) noexcept {
            return view.lightGrid.forwardLightData[slot * render::ForwardLightFloat4Count + 6];
        };
        usize slot = 0;
        for (const uint32 row : view.lights.directional) {
            const shader::ShaderFloat4 cell = shadowSlot(slot++);
            if (row == 1) {
                // 첫 데이터 위치는 광원들 뒤이고 그 단 데이터는 directional 표지(6.x = 1)다.
                REQUIRE(cell.y == 4.0f);
                const usize base = static_cast<usize>(cell.x);
                CHECK(base >= (view.lightGrid.directionalCount + view.lightGrid.localCount) *
                                  render::ForwardLightFloat4Count);
                REQUIRE(base + 4 * render::ShadowViewFloat4Count <=
                        view.lightGrid.forwardLightData.Size());
                CHECK(view.lightGrid.forwardLightData[base + 6].x == 1.0f);
            } else {
                CHECK(cell.y == 0.0f);
            }
        }

        for (uint32 index = 0; index < view.lightGrid.localCount; ++index) {
            const uint32 row = view.lights.local[index];
            const shader::ShaderFloat4 cell = shadowSlot(slot++);
            CHECK(cell.y == (row == 3 ? 1.0f : row == 4 ? 6.0f : 0.0f));
        }
    }
}

// local 상한: 화면 반지름 큰 것(가까운 것)부터 남기고 나머지는 계수한다.
TEST(RendererShadows_LocalLimit) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc{&scheduler, render::DefaultFrameSlots};
    desc.shadows.maxLocalLights = 1;
    render::Renderer renderer(allocator, desc);
    const RenderLightAdd adds[] = {
        {Light(0), Local(render::RenderLightKind::Spot, Vec3d(900.0, 0.0, 0.0), true)},
        {Light(1), Local(render::RenderLightKind::Spot, Vec3d(300.0, 0.0, 0.0), true)}};
    const render::ViewDesc views[] = {View(0, 0)};
    render::RendererFramePacket packet;
    packet.scene = render::RenderSceneId{22, 1, 0};
    packet.views = views;
    packet.changes.lightAdds = adds;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    const render::ShadowFrame& shadows = renderer.Shadows();
    REQUIRE(shadows.views.Size() == 1);
    CHECK(shadows.views[0].lightRow == 1 && shadows.droppedLocal == 1);
}

// light grid가 local을 자르면(광원 데이터 상한 — 24.4절) 잘린 광원은 그림자 후보가 아니다(26.7절).
TEST(RendererShadows_LocalCandidatesFollowLightGrid) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc{&scheduler, render::DefaultFrameSlots};
    render::Renderer renderer(allocator, desc);
    // 광원 데이터 float4 7개 하나만 들어간다(local 하나).
    renderer.SetMaxLightGridEntries(2 * render::ForwardLightFloat4Count - 1);
    const RenderLightAdd adds[] = {
        {Light(0), Local(render::RenderLightKind::Spot, Vec3d(300.0, 50.0, 0.0), true)},
        {Light(1), Local(render::RenderLightKind::Spot, Vec3d(300.0, -50.0, 0.0), true)}};
    const render::ViewDesc views[] = {View(0, 0)};
    render::RendererFramePacket packet;
    packet.scene = render::RenderSceneId{24, 1, 0};
    packet.views = views;
    packet.changes.lightAdds = adds;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    const render::RenderViewResult& view = renderer.Views()[0];
    REQUIRE(view.lightGrid.localCount == 1 && view.lights.local.Size() == 2);
    const render::ShadowFrame& shadows = renderer.Shadows();
    REQUIRE(shadows.views.Size() == 1);
    CHECK(shadows.views[0].lightRow == view.lights.local[0]);
}

// atlas가 모자라면(두 view CSM 8개를 4096 atlas에) 낮은 우선 그림자를 내리고, 내린 그림자의
// bias·snap은 그 해상도로 다시 계산한다(26.4절). directional은 priority가 같으면 밝은 것이다.
TEST(RendererShadows_DemotionRecomputesBiasAndSnap) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc{&scheduler, render::DefaultFrameSlots};
    desc.shadows.atlasMaxSize = 4096;
    render::Renderer renderer(allocator, desc);
    RenderLightDesc dim = Sun(0, true);
    dim.color = Vec3d(0.2, 0.2, 0.2);
    const RenderLightAdd adds[] = {{Light(0), dim}, {Light(1), Sun(0, true)}};
    const render::ViewDesc views[] = {View(0, 0), View(1, 640)};
    render::RendererFramePacket packet;
    packet.scene = render::RenderSceneId{23, 1, 0};
    packet.views = views;
    packet.changes.lightAdds = adds;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    const render::ShadowFrame& shadows = renderer.Shadows();
    REQUIRE(shadows.views.Size() == 8);
    CHECK(shadows.views[0].lightRow == 1 && shadows.droppedDirectional == 1);
    CHECK(shadows.atlas.size == 4096 && shadows.atlas.demoted > 0);
    uint32 lowered = 0;
    for (const render::ShadowViewSetup& view : shadows.views) {
        REQUIRE(view.placed);
        if (view.tileResolution == 2048) {
            continue;
        }

        ++lowered;
        // 같은 해상도로 처음부터 만든 그림자 view와 bias·snap 원점이 같다.
        render::ShadowSettings settings;
        settings.csmResolution = view.tileResolution;
        const render::ShadowViewSetup fresh = render::MakeCascadeShadow(
            Sun(0, true), view.lightRow, view.viewIndex, view.index, view.cascade, settings);
        CHECK(fresh.depthBias == view.depthBias && fresh.slopeBias == view.slopeBias);
        CHECK(fresh.origin.x == view.origin.x && fresh.origin.y == view.origin.y &&
              fresh.origin.z == view.origin.z);
    }

    CHECK(lowered == shadows.atlas.demoted);
}

} // namespace renderer_shadows_tests_file

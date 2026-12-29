#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/Renderer.h>
#include <Renderer/ShadowSetup.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>
#include <Platform/Fatal.h>
#include <string.h>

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

// Warning 템플릿을 세는 sink다(Manual 모드에서 Pump로 받는다).
class TemplateCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 32;
    static constexpr usize TextBytes = 192;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (count < MaxRecords) {
            levels[count] = event.level;
            const usize bytes = event.messageTemplate.ByteCount() < TextBytes - 1
                                    ? event.messageTemplate.ByteCount()
                                    : TextBytes - 1;
            memcpy(templates[count], event.messageTemplate.Data(), bytes);
            templates[count][bytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 Count(LogLevel level, const char* text) const noexcept {
        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            matches += levels[index] == level && strcmp(templates[index], text) == 0 ? 1u : 0u;
        }

        return matches;
    }

    LogLevel levels[MaxRecords]{};
    char templates[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

struct CapturedLogs {
    CapturedLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count(LogLevel level, const char* text) noexcept {
        (void)logs.Pump();
        return capture.Count(level, text);
    }

    SystemAllocator allocator;
    TemplateCapture capture;
    LogSystem logs;
};

constexpr const char* AtlasFullTemplate =
    "Shadow atlas ({Size} texels) is full: {Demoted} shadows were drawn at a lower resolution and "
    "{Dropped} lights are drawn without shadows";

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

// 대기 광원의 view directional 목록 위치(44.5d절 VC4b3 — 표면 구름 그림자 광원 번호): priority가 더
// 높은 대기 아닌 directional이 앞이면 대기 광원 0은 1번이고, 대기 광원 1이 없으면 −1이다. 목록
// 순서는 광원 데이터 directional 칸 순서와 같다.
TEST(RendererShadows_CloudShadowDirectionalPosition) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc{&scheduler, render::DefaultFrameSlots};
    render::Renderer renderer(allocator, desc);
    RenderLightDesc sun = Sun(0, false);
    sun.atmosphereSunLightIndex = 0;
    const RenderLightAdd adds[] = {{Light(0), sun}, {Light(1), Sun(5, false)}};
    const render::ViewDesc views[] = {View(0, 0)};
    render::RendererFramePacket packet;
    packet.scene = render::RenderSceneId{21, 1, 0};
    packet.views = views;
    packet.changes.lightAdds = adds;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    const render::RenderViewResult& view = renderer.Views()[0];
    REQUIRE(view.lights.directional.Size() == 2u);
    CHECK(view.lights.directional[0] == 1u && view.lights.directional[1] == 0u);
    CHECK(view.volumetricCloudShadowDirectional[0] == 1);
    CHECK(view.volumetricCloudShadowDirectional[1] == -1);
}

// voxel 전용 태양 그림자 view(36.6e절 BW5e): VoxelConeTracing을 쓰는 view(0)만 clipmap 단계마다
// VoxelSun view 하나(CSM 뒤, 그림자 directional 행), 광원 그림자 칸에는 들어가지 않는다(단 넷
// 그대로). 설정을 끄면 VoxelSun view가 없다.
TEST(RendererShadows_VoxelSunViews) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc{&scheduler, render::DefaultFrameSlots};
    render::Renderer renderer(allocator, desc);
    render::IndirectLightingCaps caps;
    caps.voxelConeTracingImplemented = true;
    caps.voxelConeTracingDevice = true;
    renderer.SetIndirectLightingCaps(caps);
    render::VoxelConeTracingSettings voxels;
    voxels.levels = 2;
    voxels.sunShadowMap = true;
    renderer.SetVoxelConeTracingSettings(voxels);
    const RenderLightAdd adds[] = {{Light(0), Sun(0, true)}};
    render::ViewDesc views[] = {View(0, 0), View(1, 640)};
    views[0].post.dynamicGlobalIlluminationMethod = render::DynamicGiMethod::VoxelConeTracing;
    render::RendererFramePacket packet;
    packet.scene = render::RenderSceneId{23, 1, 0};
    packet.views = views;
    packet.changes.lightAdds = adds;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    const render::ShadowFrame& shadows = renderer.Shadows();
    REQUIRE(shadows.views.Size() == 2u * 4u + voxels.levels);
    for (uint32 level = 0; level < voxels.levels; ++level) {
        const render::ShadowViewSetup& sun = shadows.views[8 + level];
        CHECK(sun.kind == ShadowViewKind::VoxelSun && sun.lightRow == 0 && sun.viewIndex == 0 &&
              sun.index == level && sun.placed);
    }

    for (const render::RenderViewResult& view : renderer.Views()) {
        REQUIRE(!view.lights.directional.IsEmpty());
        CHECK(view.lightGrid.forwardLightData[6].y == 4.0f);
    }

    voxels.sunShadowMap = false;
    renderer.SetVoxelConeTracingSettings(voxels);
    render::RendererFramePacket next;
    next.scene = packet.scene;
    next.views = views;
    REQUIRE(renderer.ApplyFrame(next, renderer.FrameNumber() + 1));
    CHECK(renderer.Shadows().views.Size() == 2u * 4u);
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

// atlas 생략(26.4절·17절 RS3 (b)): 최소 해상도 타일로도 넘치면 낮은 우선 point 면 묶음을 통째로
// 생략하고, 생략된 광원의 광원 데이터 그림자 칸은 0이며, Warning은 값이 바뀔 때 한 번이다.
TEST(RendererShadows_AtlasDropsLowestPriorityAndWarnsOnce) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc{&scheduler, render::DefaultFrameSlots};
    // 1024 atlas에 256 타일(안쪽 248) 열여섯 — point 넷(면 스물넷)은 둘만 들어간다.
    desc.shadows.atlasMaxSize = render::ShadowAtlasMinSize;
    desc.shadows.minResolution = 256 - 2 * render::ShadowBorder;
    render::Renderer renderer(allocator, desc);
    const RenderLightAdd adds[] = {
        {Light(0), Local(render::RenderLightKind::Point, Vec3d(200.0, 0.0, 0.0), true)},
        {Light(1), Local(render::RenderLightKind::Point, Vec3d(300.0, 60.0, 0.0), true)},
        {Light(2), Local(render::RenderLightKind::Point, Vec3d(400.0, -60.0, 0.0), true)},
        {Light(3), Local(render::RenderLightKind::Point, Vec3d(500.0, 0.0, 60.0), true)}};
    const render::ViewDesc views[] = {View(0, 0)};
    render::RendererFramePacket packet;
    packet.scene = render::RenderSceneId{25, 1, 0};
    packet.views = views;
    packet.changes.lightAdds = adds;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    const render::ShadowFrame& shadows = renderer.Shadows();
    REQUIRE(shadows.views.Size() == 4u * render::ShadowPointFaceCount);
    CHECK(shadows.atlas.size == render::ShadowAtlasMinSize && shadows.atlas.dropped == 2);
    uint32 placedFaces = 0;
    for (const render::ShadowViewSetup& setup : shadows.views) {
        placedFaces += setup.placed ? 1u : 0u;
    }

    CHECK(placedFaces == 2u * render::ShadowPointFaceCount);
    // 생략된 광원(목록 뒤 둘)의 광원 데이터 그림자 칸은 배치되지 않은 면 여섯을 가리키고, 셰이더는
    // 전이 배율 0으로 빛을 준다(26.7절). 데이터 칸의 전이 배율이 모두 0이다.
    const render::RenderViewResult& view = renderer.Views()[0];
    for (uint32 index = 0; index < view.lightGrid.localCount; ++index) {
        const shader::ShaderFloat4 cell =
            view.lightGrid.forwardLightData[index * render::ForwardLightFloat4Count + 6];
        bool anyPlaced = false;
        for (const render::ShadowViewSetup& setup : shadows.views) {
            anyPlaced = anyPlaced || (setup.lightRow == view.lights.local[index] && setup.placed);
        }

        if (anyPlaced) {
            continue;
        }

        REQUIRE(cell.y == static_cast<float>(render::ShadowPointFaceCount));
        for (uint32 face = 0; face < render::ShadowPointFaceCount; ++face) {
            const usize at = static_cast<usize>(cell.x) + face * render::ShadowViewFloat4Count + 6;
            CHECK(view.lightGrid.forwardLightData[at].w == 0.0f);
        }
    }

    CHECK(logs.Count(LogLevel::Warning, AtlasFullTemplate) == 1);
    // 같은 장면을 다시 적용하면 수가 같아 Warning이 다시 나지 않는다.
    render::RendererFramePacket again;
    again.scene = packet.scene;
    again.views = views;
    REQUIRE(renderer.ApplyFrame(again, renderer.FrameNumber() + 1));
    CHECK(renderer.Shadows().atlas.dropped == 2);
    CHECK(logs.Count(LogLevel::Warning, AtlasFullTemplate) == 1);
}

// 직접광을 구운 태양은 우선순위가 높아도 동적 그림자를 갖지 않는다(30.6.6절 RS7e1).
TEST(RendererShadows_BakedSunIsSkipped) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc{&scheduler, render::DefaultFrameSlots};
    render::Renderer renderer(allocator, desc);
    RenderLightDesc baked = Sun(5, true);
    baked.directLightingBaked = true;
    const RenderLightAdd adds[] = {{Light(0), baked}, {Light(1), Sun(0, true)}};
    const render::ViewDesc views[] = {View(0, 0)};
    render::RendererFramePacket packet;
    packet.scene = render::RenderSceneId{22, 1, 0};
    packet.views = views;
    packet.changes.lightAdds = adds;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    const render::ShadowFrame& shadows = renderer.Shadows();
    REQUIRE(!shadows.views.IsEmpty());
    CHECK(shadows.droppedDirectional == 0u);
    for (const render::ShadowViewSetup& setup : shadows.views) {
        CHECK(setup.lightRow == 1u);
    }
}

// mask를 읽는지는 view마다 다르다(30.6.7절 RS7e2b). Forward+ view만 읽는 렌더러에서 채널을 가진
// Stationary 태양은 그 view에서는 자기 거리의 CSM(0이면 없음)과 채널 표지를, Deferred view에서는
// 장면 전체 CSM을 쓴다.
TEST(RendererShadows_MaskIsPerView) {
    constexpr double SunDistance = 6000.0;
    constexpr uint32 SunChannel = 1;
    constexpr float ChannelBit =
        static_cast<float>(1u << (render::ForwardLightStaticShadowShift + SunChannel));
    for (const double distance : {0.0, SunDistance}) {
        SystemAllocator allocator;
        WorkerScheduler scheduler(allocator);
        render::RendererDesc desc{&scheduler, render::DefaultFrameSlots};
        render::Renderer renderer(allocator, desc);
        renderer.SetStaticShadowCaps(render::StaticShadowCaps{true, false});
        RenderLightDesc sun = Sun(0, true);
        sun.mobility = render::RenderLightMobility::Stationary;
        sun.castStaticShadows = true;
        sun.precomputedValid = true;
        sun.shadowMapChannel = static_cast<int32>(SunChannel);
        sun.dynamicShadowDistance = distance;
        const RenderLightAdd adds[] = {{Light(0), sun}};
        render::ViewDesc views[] = {View(0, 0), View(1, 640)};
        views[1].renderPath = render::RenderPath::Deferred;
        render::RendererFramePacket packet;
        packet.scene = render::RenderSceneId{23, 1, 0};
        packet.views = views;
        packet.changes.lightAdds = adds;
        REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
        REQUIRE(renderer.Views().Size() == 2u);
        CHECK(renderer.Views()[0].readsStaticShadows && !renderer.Views()[1].readsStaticShadows);

        uint32 cascades[2] = {};
        for (const render::ShadowViewSetup& setup : renderer.Shadows().views) {
            REQUIRE(setup.kind == ShadowViewKind::Cascade && setup.viewIndex < 2u);
            ++cascades[setup.viewIndex];
        }

        CHECK((cascades[0] != 0) == (distance > 0.0));
        CHECK(cascades[1] == renderer.ShadowConfig().unbuilt.cascades);

        const shader::ShaderFloat4* masked = renderer.Views()[0].lightGrid.forwardLightData.Data();
        const shader::ShaderFloat4* whole = renderer.Views()[1].lightGrid.forwardLightData.Data();
        constexpr float ShadowFlag = static_cast<float>(render::ForwardLightFlagShadows);
        CHECK(masked[5].z == ShadowFlag + ChannelBit);
        CHECK(whole[5].z == ShadowFlag);
        if (distance > 0.0) {
            const render::ShadowDistanceFade fade =
                render::ComputeShadowDistanceFade(sun, renderer.ShadowConfig());
            CHECK(masked[7].x == static_cast<float>(fade.scale) &&
                  masked[7].y == static_cast<float>(fade.offset));
        } else {
            CHECK(masked[7].x == 0.0f && masked[7].y == 1.0f);
        }
    }
}

// 동적 그림자를 끈 Stationary 광원은 그림자가 구운 mask뿐이다. 셰이더가 contact shadow를 건너뛰는
// 표지는 mask를 읽는 view에만 있다. light grid가 켠 것을 그림자 view를 붙일 때 다시 더하지 않는다.
TEST(RendererShadows_MarksMaskOnlyLights) {
    constexpr uint32 MaskOnly = render::ForwardLightFlagMaskOnly;
    for (const bool isDynamic : {false, true}) {
        SystemAllocator allocator;
        WorkerScheduler scheduler(allocator);
        render::RendererDesc desc{&scheduler, render::DefaultFrameSlots};
        render::Renderer renderer(allocator, desc);
        renderer.SetStaticShadowCaps(render::StaticShadowCaps{true, false});
        RenderLightDesc sun = Sun(0, isDynamic);
        sun.mobility = render::RenderLightMobility::Stationary;
        sun.castStaticShadows = true;
        sun.precomputedValid = true;
        sun.shadowMapChannel = 0;
        const RenderLightAdd adds[] = {{Light(0), sun}};
        render::ViewDesc views[] = {View(0, 0), View(1, 640)};
        views[1].renderPath = render::RenderPath::Deferred;
        render::RendererFramePacket packet;
        packet.scene = render::RenderSceneId{23, 1, 0};
        packet.views = views;
        packet.changes.lightAdds = adds;
        REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
        REQUIRE(renderer.Views().Size() == 2u);
        const auto flags = [&](usize view) noexcept {
            return static_cast<uint32>(renderer.Views()[view].lightGrid.forwardLightData[5].z);
        };
        CHECK(((flags(0) & MaskOnly) != 0) == !isDynamic);
        CHECK((flags(1) & MaskOnly) == 0);
    }
}

} // namespace renderer_shadows_tests_file

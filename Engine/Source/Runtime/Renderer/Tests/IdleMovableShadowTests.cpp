#include "../../RenderBase/Tests/CapturedLogs.h"
#include "RendererTestMaterials.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/IdleMovableShadows.h>
#include <Renderer/RenderScene.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererSystemSettings.h>
#include <Renderer/ShadowSetup.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 움직이지 않는 Movable 진단 시험이다(Docs/Design/Renderer 43.5h절): 무엇을 언제부터 세는지, 세지
// 않는 까닭, 장면마다 한 번 알리기. 그림자 캐시의 방식은 GPU 쪽이 정하므로 여기서는 직접 준다.
using namespace rocks;

namespace idle_movable_shadow_tests_file {

using render::IdleMovableShadows;
using render::RenderIdleMovableList;
using render::RenderInstanceId;
using render::ShadowCacheMode;
using render::ShadowViewKind;

constexpr render::RenderSceneId Scene{31, 1, 0};
constexpr render::RenderMeshId Mesh{SlotHandle{0, 1}};
constexpr render::RenderMaterialId Surface{SlotHandle{0, 1}};
constexpr uint32 Movable = render::RenderInstanceCastShadow | render::RenderInstanceMovable;
constexpr uint32 Static = render::RenderInstanceCastShadow;
// 60 fps의 한 프레임이다.
constexpr double FrameSeconds = 1.0 / 60.0;

RenderInstanceId Instance(uint32 index) noexcept {
    return RenderInstanceId{SlotHandle{index, 1}};
}

render::RenderLightDesc LocalLight(render::RenderLightKind kind) noexcept {
    render::RenderLightDesc light;
    light.kind = kind;
    light.position = Vec3d(1000.0, 0.0, 600.0);
    light.direction = Vec3d(0.0, 0.0, 1.0);
    light.tangent = Vec3d(1.0, 0.0, 0.0);
    light.attenuationRadius = 4000.0;
    // 원뿔은 spot만 갖는다. 다른 광원에 주면 렌더러가 받지 않는다.
    if (kind == render::RenderLightKind::Spot) {
        light.cosOuterCone = 0.3f;
        light.invCosConeDifference = 10.0f;
    }

    light.castShadows = true;
    light.inGameScene = true;
    return light;
}

// 광원 하나와 그 앞에 놓인 물체들의 장면이다. 게임 시간은 Step이 흘린다.
struct IdleBench {
    explicit IdleBench(uint32 gpuSceneCapacity = render::DefaultGpuSceneMaxInstances,
                       const renderer_test::TestMaterialOptions& options = {}) noexcept
        : scheduler(allocator), renderer(allocator, {.scheduler = &scheduler,
                                                     .frameSlots = render::DefaultFrameSlots,
                                                     .gpuSceneCapacity = gpuSceneCapacity}),
          surface(allocator, options) {
        renderer.SetMaterialContext(&context.context);
        stream.buffer = render::RenderBufferRef{SlotHandle{0, 1}};
        stream.stride = 12;
        section = render::RenderMeshSection{0, 36};
        mesh.streams = Span<const render::RenderVertexStreamDesc>(&stream, 1);
        mesh.indices.buffer = render::RenderBufferRef{SlotHandle{1, 1}};
        mesh.sections = Span<const render::RenderMeshSection>(&section, 1);
        mesh.texCoordCount = 2;
        mesh.bounds.extent = Vec3d(50.0, 50.0, 50.0);
        mesh.bounds.sphereRadius = 86.0;
        view.id = render::ViewId{SlotHandle{0, 1}};
        view.horizontalFov = math::HalfPi<double>;
        view.nearPlane = 10.0;
        view.renderSize = IntVec2(1280, 720);
        view.bufferSize = IntVec2(1280, 720);
        view.outputSize = IntVec2(1280, 720);
    }

    // direction은 광원 쪽을 향하므로 spot은 아래를 비춘다. 물체는 광원 아래에 놓는다.
    static Vec3d PlaceOf(uint32 index) noexcept {
        return Vec3d(1000.0 + 20.0 * index, 0.0, 0.0);
    }

    // flags마다 물체 하나를 놓는다.
    template <usize Count>
    bool Start(const uint32 (&flags)[Count],
               render::RenderLightKind kind = render::RenderLightKind::Spot) noexcept {
        light = LocalLight(kind);
        light.inGameScene = inGameScene;
        const render::RenderMaterialAdd materials[] = {{Surface, surface.Desc()}};
        const render::RenderMeshAdd meshes[] = {{Mesh, mesh}};
        const render::RenderLightAdd lights[] = {{render::RenderLightId{SlotHandle{0, 1}}, light}};
        Array<render::RenderInstanceAdd> adds(allocator);
        for (uint32 index = 0; index < Count; ++index) {
            render::RenderInstanceDesc desc;
            desc.mesh = Mesh;
            desc.localToWorld = Mat4d::Translation(PlaceOf(index));
            desc.sectionMaterials = Span<const render::RenderMaterialId>(&Surface, 1);
            desc.flags |= flags[index];
            if (!adds.TryPushBack({Instance(index), desc})) {
                return false;
            }
        }

        render::SceneChangeList changes;
        changes.materialAdds = materials;
        changes.meshAdds = meshes;
        changes.lightAdds = lights;
        changes.adds = adds.View();
        return Step(0.0, changes);
    }

    // 게임 시간을 흘리고 한 프레임을 만든 뒤, 그림자 view가 모두 mode라고 보고 센다.
    bool Step(double seconds, const render::SceneChangeList& changes = {}) noexcept {
        now += seconds;
        view.time = static_cast<float>(now);
        render::RendererFramePacket packet;
        packet.scene = Scene;
        packet.changes = changes;
        packet.views = Span<const render::ViewDesc>(&view, 1);
        packet.idleMovableReport = &published;
        if (!renderer.ApplyFrame(packet, renderer.FrameNumber() + 1)) {
            return false;
        }

        render::RenderScene& scene = *renderer.FindScene(Scene);
        counts += scene.IdleMovables().IsCounting() ? 1u : 0u;
        Array<ShadowCacheMode> modes(allocator);
        for (usize index = 0; index < renderer.Shadows().views.Size(); ++index) {
            if (!modes.TryPushBack(mode)) {
                return false;
            }
        }

        return scene.IdleMovables().Count(scene, renderer.Shadows(), modes.View()).IsOk();
    }

    // frames 프레임을 60 fps로 흘린다.
    bool Run(uint32 frames) noexcept {
        for (uint32 frame = 0; frame < frames; ++frame) {
            if (!Step(FrameSeconds)) {
                return false;
            }
        }

        return true;
    }

    bool Move(uint32 index, const Vec3d& place) noexcept {
        const render::RenderInstanceTransform moved[] = {
            {Instance(index), Mat4d::Translation(place), place, false}};
        render::SceneChangeList changes;
        changes.transforms = moved;
        return Step(FrameSeconds, changes);
    }

    void Configure(float seconds, uint32 draws) noexcept {
        render::RendererSystemSettings settings;
        settings.shadows.idleMovables.seconds = seconds;
        settings.shadows.idleMovables.draws = draws;
        renderer.SetSystemSettings(settings);
    }

    const RenderIdleMovableList& Report() const noexcept {
        return renderer.FindScene(Scene)->IdleMovables().Report();
    }

    // 게임 lane이 읽는 결과다.
    render::RenderIdleMovableList Published() const noexcept {
        return published.Read(Scene.index);
    }

    render::RenderIdleMovableReport published;
    bool inGameScene = true;
    ShadowCacheMode mode = ShadowCacheMode::Reuse;
    double now = 100.0;
    uint32 counts = 0;
    SystemAllocator allocator;
    WorkerScheduler scheduler;
    render::Renderer renderer;
    renderer_test::TestMaterialContext context;
    renderer_test::TestMaterial surface;
    render::RenderVertexStreamDesc stream;
    render::RenderMeshSection section;
    render::RenderMeshDesc mesh;
    render::RenderLightDesc light;
    render::ViewDesc view;
};

// 기준 시간 전에는 없고, 지나면 Movable만 센다. 멈춰 있는 동안에도 결과는 그대로다.
TEST(IdleMovableShadow_CountsMovableMeshesAfterTheTime) {
    IdleBench bench;
    REQUIRE(bench.surface.ready);
    bench.Configure(2.0f, 1000);
    REQUIRE(bench.Start({Movable, Static, Movable}));
    REQUIRE(bench.Run(119));
    CHECK(bench.Report().casterCount == 0 && bench.Report().drawCount == 0);
    CHECK(bench.counts == 0);
    // 표시 간격(기준 시간 ÷ 32)만큼 늦을 수 있다.
    REQUIRE(bench.Run(10));
    CHECK(bench.counts == 1);
    const RenderIdleMovableList& report = bench.Report();
    REQUIRE(report.casterCount == 2 && report.listedCount == 2);
    CHECK(report.drawCount == 2);
    CHECK(report.casters[0].instance == Instance(0) && report.casters[0].views == 1);
    CHECK(report.casters[1].instance == Instance(2));
    // 1초에 한 번만 다시 센다.
    REQUIRE(bench.Run(120));
    CHECK(bench.counts == 3);
    CHECK(bench.Report().casterCount == 2);
}

// 센 결과는 다음 프레임에 게임 lane으로 간다. 다시 재기 시작하면 세지 않은 것이 된다.
TEST(IdleMovableShadow_PublishesTheCountToTheGame) {
    IdleBench bench;
    REQUIRE(bench.surface.ready);
    bench.Configure(1.0f, 1000);
    REQUIRE(bench.Start({Movable, Static, Movable}));
    REQUIRE(bench.Run(30));
    CHECK(!bench.Published().isCounted);
    while (bench.counts == 0) {
        REQUIRE(bench.Run(1) && bench.now < 110.0);
    }

    CHECK(!bench.Published().isCounted);
    REQUIRE(bench.Run(1));
    const render::RenderIdleMovableList published = bench.Published();
    REQUIRE(published.isCounted && published.Listed().Size() == 2);
    CHECK(published.casterCount == 2 && published.drawCount == 2);
    CHECK(published.casters[0].instance == Instance(0) && published.casters[0].views == 1);
    CHECK(published.casters[1].instance == Instance(2));
    // 다음에 셀 때까지 그대로다.
    REQUIRE(bench.Run(10));
    CHECK(bench.Published().casterCount == 2);
    // 끄면 옛 결과를 남기지 않는다.
    bench.Configure(0.0f, 1000);
    REQUIRE(bench.Run(2));
    CHECK(!bench.Published().isCounted);
}

// 움직인 물체는 그때부터 다시 잰다. 새로 넣은 물체와 같다.
TEST(IdleMovableShadow_MovingStartsOver) {
    IdleBench bench;
    REQUIRE(bench.surface.ready);
    bench.Configure(2.0f, 1000);
    REQUIRE(bench.Start({Movable, Movable}));
    REQUIRE(bench.Run(90));
    REQUIRE(bench.Move(1, Vec3d(1100.0, 40.0, 0.0)));
    REQUIRE(bench.Run(50));
    REQUIRE(bench.Report().casterCount == 1);
    CHECK(bench.Report().casters[0].instance == Instance(0));
    // 움직임이 멎은 뒤 2초가 지나면 함께 센다(1초 간격과 표시 간격을 더해도 충분한 시간이다).
    REQUIRE(bench.Run(150));
    CHECK(bench.Report().casterCount == 2);
}

// 게임 시간이 멈추면 렌더 프레임이 아무리 지나도 세지 않는다.
TEST(IdleMovableShadow_PausedTimeDoesNotCount) {
    IdleBench bench;
    REQUIRE(bench.surface.ready);
    bench.Configure(1.0f, 1000);
    REQUIRE(bench.Start({Movable}));
    REQUIRE(bench.Run(20));
    for (uint32 frame = 0; frame < 300; ++frame) {
        REQUIRE(bench.Step(0.0));
    }

    CHECK(bench.counts == 0 && bench.Report().casterCount == 0);
    REQUIRE(bench.Run(60));
    CHECK(bench.Report().casterCount == 1);
}

// 시간이 거꾸로 가거나 기준 시간을 바꾸면 처음부터 다시 잰다. 0이면 세지 않는다.
TEST(IdleMovableShadow_RestartsWithTheClockAndTheSetting) {
    IdleBench bench;
    REQUIRE(bench.surface.ready);
    bench.Configure(1.0f, 1000);
    REQUIRE(bench.Start({Movable}));
    REQUIRE(bench.Run(70));
    REQUIRE(bench.Report().casterCount == 1);
    REQUIRE(bench.Step(-50.0));
    CHECK(bench.Report().casterCount == 0);
    REQUIRE(bench.Run(50));
    CHECK(bench.Report().casterCount == 0);
    REQUIRE(bench.Run(20));
    CHECK(bench.Report().casterCount == 1);

    bench.Configure(2.0f, 1000);
    REQUIRE(bench.Run(110));
    CHECK(bench.Report().casterCount == 0);
    REQUIRE(bench.Run(20));
    CHECK(bench.Report().casterCount == 1);

    bench.Configure(0.0f, 1000);
    const uint32 before = bench.counts;
    REQUIRE(bench.Run(200));
    CHECK(bench.Report().casterCount == 0 && bench.counts == before);
}

// 프레임이 느려도 기준 시간 전의 표시가 남는다. 한 프레임이 기준 시간보다 길면 다음 프레임에 안다.
TEST(IdleMovableShadow_LongFrames) {
    IdleBench bench;
    REQUIRE(bench.surface.ready);
    bench.Configure(1.0f, 1000);
    REQUIRE(bench.Start({Movable}));
    REQUIRE(bench.Step(5.0));
    CHECK(bench.Report().casterCount == 1);
    REQUIRE(bench.Move(0, Vec3d(1040.0, 40.0, 0.0)));
    // 움직인 뒤의 첫 표시는 이 긴 프레임이 남기고, 다음 프레임이 그것으로 판단한다.
    REQUIRE(bench.Step(5.0));
    CHECK(bench.Report().casterCount == 0);
    REQUIRE(bench.Step(5.0));
    CHECK(bench.Report().casterCount == 1);
}

// 캐시를 다시 쓰지 않는 view는 세지 않는다. 캐시 끔·예산 초과·움직이는 광원이 이 두 방식이다.
TEST(IdleMovableShadow_OnlyReusedCachesCount) {
    for (const ShadowCacheMode mode : {ShadowCacheMode::Uncached, ShadowCacheMode::Refresh}) {
        IdleBench bench;
        REQUIRE(bench.surface.ready);
        bench.mode = mode;
        bench.Configure(1.0f, 1);
        REQUIRE(bench.Start({Movable}));
        REQUIRE(bench.Run(80));
        CHECK(bench.counts != 0);
        CHECK(bench.Report().casterCount == 0 && bench.Report().drawCount == 0);
    }
}

// 편집기 장면과 directional 그림자는 세지 않는다.
TEST(IdleMovableShadow_SkipsEditorScenesAndDirectionalLights) {
    IdleBench editor;
    REQUIRE(editor.surface.ready);
    editor.inGameScene = false;
    editor.Configure(1.0f, 1);
    REQUIRE(editor.Start({Movable}));
    REQUIRE(editor.Run(80));
    CHECK(editor.counts != 0 && editor.Report().casterCount == 0);

    IdleBench sun;
    REQUIRE(sun.surface.ready);
    sun.Configure(1.0f, 1);
    REQUIRE(sun.Start({Movable}, render::RenderLightKind::Directional));
    REQUIRE(sun.Run(80));
    CHECK(!sun.renderer.Shadows().views.IsEmpty());
    CHECK(sun.counts != 0 && sun.Report().casterCount == 0);
}

// Mobility를 바꿔도 캐시에 들지 못하는 물체는 세지 않는다: 켜진 WPO, GPU 행을 기다리는 물체.
TEST(IdleMovableShadow_SkipsCastersThatStayDynamic) {
    renderer_test::TestMaterialOptions waving;
    waving.usesWpo = true;
    IdleBench waves(render::DefaultGpuSceneMaxInstances, waving);
    REQUIRE(waves.surface.ready);
    waves.Configure(1.0f, 1);
    REQUIRE(waves.Start({Movable}));
    REQUIRE(waves.renderer.FindScene(Scene)->WorldOffsetActive(0));
    REQUIRE(waves.Run(80));
    CHECK(waves.counts != 0 && waves.Report().casterCount == 0);

    IdleBench full(2);
    REQUIRE(full.surface.ready);
    full.Configure(1.0f, 1000);
    REQUIRE(full.Start({Movable, Movable, Movable}));
    REQUIRE(full.Run(80));
    CHECK(full.Report().casterCount == 2);
}

// point 광원은 면마다 다시 그린다. 물체는 한 번, 쌍은 면마다 센다.
TEST(IdleMovableShadow_PointFacesCountAsPairs) {
    IdleBench bench;
    REQUIRE(bench.surface.ready);
    bench.Configure(1.0f, 1000);
    REQUIRE(bench.Start({Movable}, render::RenderLightKind::Point));
    // 면 셋이 만나는 모서리 쪽에 둔다.
    REQUIRE(bench.Move(0, bench.light.position + Vec3d(300.0, 300.0, 300.0)));
    // 옮기기 전부터 잰 첫 번째 셈에는 없다. 1초 뒤에 다시 셀 때까지 흘린다.
    REQUIRE(bench.Run(150));
    REQUIRE(bench.Report().casterCount == 1);
    CHECK(bench.Report().casters[0].views == 3 && bench.Report().drawCount == 3);
}

// 많이 다시 그리는 물체부터 64개까지 담고, 전체 수는 그대로 센다.
TEST(IdleMovableShadow_ReportKeepsTheLargest) {
    IdleBench bench;
    REQUIRE(bench.surface.ready);
    bench.Configure(1.0f, 1000);
    constexpr uint32 Count = 70;
    uint32 flags[Count];
    for (uint32& flag : flags) {
        flag = Movable;
    }

    REQUIRE(bench.Start(flags, render::RenderLightKind::Point));
    REQUIRE(bench.Move(Count - 1, bench.light.position + Vec3d(300.0, 300.0, 300.0)));
    REQUIRE(bench.Run(150));
    const RenderIdleMovableList& report = bench.Report();
    CHECK(report.casterCount == Count && report.drawCount > Count);
    REQUIRE(report.listedCount == RenderIdleMovableList::MaxCasters);
    CHECK(report.casters[0].instance == Instance(Count - 1) && report.casters[0].views == 3);
    for (usize index = 1; index < report.listedCount; ++index) {
        const render::RenderIdleMovable& above = report.casters[index - 1];
        const render::RenderIdleMovable& below = report.casters[index];
        CHECK(above.views > below.views || (above.views == below.views &&
                                            above.instance.slot.index < below.instance.slot.index));
    }
}

// 문턱에 닿으면 장면마다 한 번 알린다. 문턱 아래에서는 알리지 않는다.
TEST(IdleMovableShadow_WarnsOnceForAScene) {
    render::testing::CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    IdleBench below;
    REQUIRE(below.surface.ready);
    below.Configure(1.0f, 3);
    REQUIRE(below.Start({Movable, Movable}));
    const uint32 quiet = logs.CountAll(LogLevel::Warning);
    REQUIRE(below.Run(200));
    CHECK(below.Report().drawCount == 2);
    CHECK(logs.CountAll(LogLevel::Warning) == quiet);

    IdleBench bench;
    REQUIRE(bench.surface.ready);
    bench.Configure(1.0f, 2);
    REQUIRE(bench.Start({Movable, Movable}));
    const uint32 before = logs.CountAll(LogLevel::Warning);
    REQUIRE(bench.Run(80));
    CHECK(logs.CountAll(LogLevel::Warning) == before + 1);
    // 다시 재기 시작해도 되풀이하지 않는다.
    bench.Configure(0.5f, 2);
    REQUIRE(bench.Run(200));
    CHECK(bench.Report().casterCount == 2);
    CHECK(logs.CountAll(LogLevel::Warning) == before + 1);
}

} // namespace idle_movable_shadow_tests_file

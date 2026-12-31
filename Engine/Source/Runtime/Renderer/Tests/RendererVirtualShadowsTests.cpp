#include "RendererTestMaterials.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/LightGrid.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererSystemSettings.h>
#include <Renderer/RendererVirtualShadows.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/StaticShadowCaps.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 렌더러가 가상 그림자로 읽을 화면과 광원을 고르는 시험이다(Docs/Design/VirtualShadows 8.2절): 고른
// 광원이 그림자 atlas에서 빠지는가, 나머지 화면과 광원은 그대로인가, 광원 자료에 적는 값, 물체별
// 그림자, 작은 광원, 광선 추적 그림자, 할당 실패.
using namespace rocks;

namespace renderer_virtual_shadows_tests_file {

using render::NoVirtualShadow;
using render::RendererVirtualShadows;
using render::RenderLightDesc;
using render::RenderLightKind;
using render::RenderPath;
using render::RenderViewMode;
using render::ShadowViewKind;

constexpr render::RenderSceneId Scene{31, 1, 0};
constexpr render::RenderMeshId Mesh{SlotHandle{0, 1}};
constexpr render::RenderMaterialId Surface{SlotHandle{0, 1}};
constexpr uint32 InstanceCount = 3;

// 광원의 행이다.
constexpr uint32 SunRow = 0;
constexpr uint32 SpotRow = 1;
constexpr uint32 PointRow = 2;
constexpr uint32 LightCount = 3;

RenderLightDesc Sun() noexcept {
    RenderLightDesc light;
    light.kind = RenderLightKind::Directional;
    light.direction = Vec3d(0.0, 0.0, 1.0);
    light.tangent = Vec3d(1.0, 0.0, 0.0);
    light.castShadows = true;
    return light;
}

// 물체들을 위에서 비춘다.
RenderLightDesc Local(RenderLightKind kind, double radius) noexcept {
    RenderLightDesc light;
    light.kind = kind;
    light.position = Vec3d(1000.0, 0.0, 600.0);
    light.direction = Vec3d(0.0, 0.0, 1.0);
    light.tangent = Vec3d(1.0, 0.0, 0.0);
    light.attenuationRadius = radius;
    light.castShadows = true;
    if (kind == RenderLightKind::Spot) {
        light.cosOuterCone = 0.3f;
        light.invCosConeDifference = 10.0f;
    }

    return light;
}

// 구운 그림자 mask를 읽는 광원으로 바꾼다.
void MakeStationary(RenderLightDesc& light) noexcept {
    light.mobility = render::RenderLightMobility::Stationary;
    light.castStaticShadows = true;
    light.precomputedValid = true;
    light.shadowMapChannel = 0;
}

// 물체 셋과 광원 셋(해, spot, point)을 보는 화면들이다.
struct Bench {
    explicit Bench(Allocator& memory) noexcept
        : scheduler(system), renderer(memory, {&scheduler, render::DefaultFrameSlots}),
          surface(system, {}) {
        renderer.SetMaterialContext(&context.context);
        renderer.SetVirtualShadowCaps({true});
        settings.virtualShadows.enabled = true;
        renderer.SetSystemSettings(settings);
        stream.buffer = render::RenderBufferRef{SlotHandle{0, 1}};
        stream.stride = 12;
        section = render::RenderMeshSection{0, 36};
        mesh.streams = Span<const render::RenderVertexStreamDesc>(&stream, 1);
        mesh.indices.buffer = render::RenderBufferRef{SlotHandle{1, 1}};
        mesh.sections = Span<const render::RenderMeshSection>(&section, 1);
        mesh.texCoordCount = 2;
        mesh.bounds.extent = Vec3d(50.0, 50.0, 50.0);
        mesh.bounds.sphereRadius = 86.0;
        for (uint32 index = 0; index < 2; ++index) {
            render::ViewDesc& view = views[index];
            view.id = render::ViewId{SlotHandle{index, 1}};
            view.renderPath = RenderPath::Deferred;
            view.horizontalFov = math::HalfPi<double>;
            view.nearPlane = 10.0;
            view.renderSize = IntVec2(640, 720);
            view.bufferSize = IntVec2(1280, 720);
            view.viewRectMin = IntVec2(index == 0 ? 0 : 640, 0);
        }

        lights[SunRow] = Sun();
        lights[SpotRow] = Local(RenderLightKind::Spot, 2000.0);
        lights[PointRow] = Local(RenderLightKind::Point, 1500.0);
    }

    // 장면을 만들고 첫 프레임을 적용한다.
    bool Start() noexcept {
        const render::RenderMaterialAdd materialAdds[] = {{Surface, surface.Desc()}};
        const render::RenderMeshAdd meshAdds[] = {{Mesh, mesh}};
        render::RenderInstanceAdd adds[InstanceCount];
        for (uint32 index = 0; index < InstanceCount; ++index) {
            render::RenderInstanceDesc desc;
            desc.mesh = Mesh;
            desc.localToWorld =
                Mat4d::Translation(Vec3d(1000.0, static_cast<double>(index) * 300.0 - 300.0, 0.0));
            desc.sectionMaterials = Span<const render::RenderMaterialId>(&Surface, 1);
            desc.flags |= render::RenderInstanceCastShadow | flags[index];
            adds[index] = {render::RenderInstanceId{SlotHandle{index, 1}}, desc};
        }

        render::RenderLightAdd lightAdds[LightCount];
        for (uint32 index = 0; index < LightCount; ++index) {
            lightAdds[index] = {render::RenderLightId{SlotHandle{index, 1}}, lights[index]};
        }

        render::SceneChangeList changes;
        changes.materialAdds = materialAdds;
        changes.meshAdds = meshAdds;
        changes.adds = adds;
        changes.lightAdds = lightAdds;
        return Frame(changes);
    }

    bool Frame(const render::SceneChangeList& changes = {}) noexcept {
        render::RendererFramePacket packet;
        packet.scene = Scene;
        packet.changes = changes;
        packet.views = Span<const render::ViewDesc>(views, viewCount);
        // 실패한 프레임의 번호도 다시 쓰지 않는다.
        return renderer.ApplyFrame(packet, ++frame).IsOk();
    }

    const RendererVirtualShadows& Virtual() const noexcept {
        return renderer.VirtualShadows();
    }

    // 이 종류와 광원의 atlas 그림자 view 수다.
    uint32 AtlasViews(ShadowViewKind kind, uint32 lightRow) const noexcept {
        uint32 count = 0;
        for (const render::ShadowViewSetup& setup : renderer.Shadows().views) {
            count += setup.kind == kind && setup.lightRow == lightRow ? 1u : 0u;
        }

        return count;
    }

    // 화면의 광원 자료에서 이 광원의 칸 하나다. 화면이 광원을 갖지 않으면 거짓이다.
    bool Cell(usize viewIndex, uint32 lightRow, usize cell,
              shader::ShaderFloat4& out) const noexcept {
        const render::RenderViewResult& view = renderer.Views()[viewIndex];
        usize slot = 0;
        for (const uint32 row : view.lights.directional) {
            if (row == lightRow) {
                out =
                    view.lightGrid.forwardLightData[slot * render::ForwardLightFloat4Count + cell];
                return true;
            }

            ++slot;
        }

        for (uint32 index = 0; index < view.lightGrid.localCount; ++index, ++slot) {
            if (view.lights.local[index] == lightRow) {
                out =
                    view.lightGrid.forwardLightData[slot * render::ForwardLightFloat4Count + cell];
                return true;
            }
        }

        return false;
    }

    float ShadowValue(usize viewIndex, uint32 lightRow) const noexcept {
        shader::ShaderFloat4 cell{};
        return Cell(viewIndex, lightRow, render::ForwardLightShadowRow, cell) ? cell.y : 0.0f;
    }

    // 화면이 이 광원을 가상 그림자로 읽고, 자료의 번호가 그 광원의 첫 맵인가다.
    bool ReadsVirtual(usize viewIndex, uint32 lightRow) const noexcept {
        const uint32 light = Virtual().LightOf(lightRow, viewIndex);
        return light != NoVirtualShadow && Virtual().Maps() != nullptr &&
               ShadowValue(viewIndex, lightRow) ==
                   render::ForwardLightVirtualShadowValue(Virtual().Maps()->FirstReadMap(light));
    }

    SystemAllocator system;
    WorkerScheduler scheduler;
    render::Renderer renderer;
    renderer_test::TestMaterialContext context;
    renderer_test::TestMaterial surface;
    render::RendererSystemSettings settings;
    render::RenderVertexStreamDesc stream;
    render::RenderMeshSection section;
    render::RenderMeshDesc mesh;
    render::ViewDesc views[2];
    usize viewCount = 1;
    uint64 frame = 0;
    RenderLightDesc lights[LightCount];
    uint32 flags[InstanceCount] = {};
};

// Deferred 화면 하나는 그림자 광원 셋을 모두 가상 그림자로 읽는다. atlas에는 아무것도 없다.
TEST(RendererVirtualShadows_DeferredViewReadsEveryLight) {
    SystemAllocator allocator;
    Bench bench(allocator);
    REQUIRE(bench.surface.ready && bench.Start());
    CHECK(bench.renderer.Shadows().views.IsEmpty());
    CHECK(bench.renderer.Shadows().droppedLocal == 0u);
    const RendererVirtualShadows& shadows = bench.Virtual();
    REQUIRE(shadows.Maps() != nullptr && shadows.ViewCount() == 1u);
    CHECK(shadows.NumberOf(0) == 0u && shadows.NumberOf(1) == NoVirtualShadow);
    const render::VirtualShadowMapList& maps = *shadows.Maps();
    CHECK(maps.MapCount(shadows.LightOf(SpotRow, 0)) == 1u);
    CHECK(maps.MapCount(shadows.LightOf(PointRow, 0)) == render::ShadowPointFaceCount);
    CHECK(maps.MapCount(shadows.LightOf(SunRow, 0)) ==
          static_cast<uint32>(shadows.Settings().lastClipmapLevel -
                              shadows.Settings().firstClipmapLevel + 1));
    for (uint32 row = 0; row < LightCount; ++row) {
        CHECK(bench.ReadsVirtual(0, row));
        CHECK(bench.ShadowValue(0, row) < 0.0f);
        CHECK(shadows.FadeOf(shadows.LightOf(row, 0)) == 1.0f);
    }

    // 물체 셋이 화면의 그리기에 들고, 안개가 읽을 거친 페이지가 있다.
    const render::VirtualShadowViewFrame& view = shadows.View(0);
    CHECK(view.viewIndex == 0u);
    CHECK(!view.draws.Draws().IsEmpty() && !view.marks.IsEmpty());
    // Polyte 메시가 없다.
    CHECK(view.polyteLights.IsEmpty() && view.polyteBins.IsEmpty());
}

// 화면마다 정한다. Forward+ 화면은 atlas를, Deferred 화면은 가상 그림자를 읽는다.
TEST(RendererVirtualShadows_ViewsChooseSeparately) {
    SystemAllocator allocator;
    Bench bench(allocator);
    bench.viewCount = 2;
    bench.views[0].renderPath = RenderPath::ForwardPlus;
    REQUIRE(bench.surface.ready && bench.Start());
    for (const render::ShadowViewSetup& setup : bench.renderer.Shadows().views) {
        CHECK(setup.kind != ShadowViewKind::Cascade || setup.viewIndex == 0u);
    }

    CHECK(bench.AtlasViews(ShadowViewKind::Cascade, SunRow) == 4u);
    CHECK(bench.AtlasViews(ShadowViewKind::Spot, SpotRow) == 1u);
    CHECK(bench.AtlasViews(ShadowViewKind::PointFace, PointRow) == render::ShadowPointFaceCount);
    REQUIRE(bench.Virtual().ViewCount() == 1u && bench.Virtual().View(0).viewIndex == 1u);
    CHECK(bench.ShadowValue(0, SunRow) == 4.0f && bench.ShadowValue(0, SpotRow) == 1.0f);
    for (uint32 row = 0; row < LightCount; ++row) {
        CHECK(bench.Virtual().LightOf(row, 0) == NoVirtualShadow);
        CHECK(bench.ReadsVirtual(1, row));
    }
}

// 두 화면이 지역 광원의 맵을 함께 쓰고, 해의 맵은 화면마다 따로 갖는다.
TEST(RendererVirtualShadows_ViewsShareLocalLights) {
    SystemAllocator allocator;
    Bench bench(allocator);
    bench.viewCount = 2;
    REQUIRE(bench.surface.ready && bench.Start());
    const RendererVirtualShadows& shadows = bench.Virtual();
    REQUIRE(shadows.Maps() != nullptr && shadows.ViewCount() == 2u);
    CHECK(bench.renderer.Shadows().views.IsEmpty());
    CHECK(shadows.LightOf(SpotRow, 0) == shadows.LightOf(SpotRow, 1));
    CHECK(shadows.LightOf(PointRow, 0) == shadows.LightOf(PointRow, 1));
    CHECK(shadows.LightOf(SunRow, 0) != shadows.LightOf(SunRow, 1));
    for (usize view = 0; view < 2; ++view) {
        CHECK(shadows.View(view).viewIndex == view && !shadows.View(view).draws.Draws().IsEmpty());
        for (uint32 row = 0; row < LightCount; ++row) {
            CHECK(bench.ReadsVirtual(view, row));
        }
    }
}

// 직접광을 그리지 않는 화면과 보기 모드 화면은 읽지 않는다.
TEST(RendererVirtualShadows_ViewsWithoutDirectLightingUseTheAtlas) {
    SystemAllocator allocator;
    Bench bench(allocator);
    bench.views[0].viewMode = RenderViewMode::Reflections;
    REQUIRE(bench.surface.ready && bench.Start());
    CHECK(bench.Virtual().Maps() == nullptr && bench.Virtual().ViewCount() == 0u);
    bench.views[0].viewMode = RenderViewMode::Lit;
    REQUIRE(bench.Frame());
    CHECK(bench.Virtual().ViewCount() == 1u);
}

// 구운 그림자 mask를 읽는 광원은 atlas에 남는다.
TEST(RendererVirtualShadows_MaskedLightsStayInTheAtlas) {
    SystemAllocator allocator;
    Bench bench(allocator);
    MakeStationary(bench.lights[SpotRow]);
    bench.renderer.SetStaticShadowCaps(render::StaticShadowCaps{true, true});
    REQUIRE(bench.surface.ready && bench.Start());
    CHECK(bench.Virtual().LightOf(SpotRow, 0) == NoVirtualShadow);
    CHECK(bench.AtlasViews(ShadowViewKind::Spot, SpotRow) >= 1u);
    CHECK(bench.ShadowValue(0, SpotRow) >= 1.0f);
    CHECK(bench.ReadsVirtual(0, SunRow) && bench.ReadsVirtual(0, PointRow));
}

// 그림자를 드리우지 않는 광원은 맵이 없다.
TEST(RendererVirtualShadows_LightsWithoutShadowsHaveNoMap) {
    SystemAllocator allocator;
    Bench bench(allocator);
    bench.lights[PointRow].castShadows = false;
    bench.lights[SunRow].castShadows = false;
    REQUIRE(bench.surface.ready && bench.Start());
    CHECK(bench.Virtual().LightOf(PointRow, 0) == NoVirtualShadow);
    CHECK(bench.Virtual().LightOf(SunRow, 0) == NoVirtualShadow);
    CHECK(bench.ShadowValue(0, PointRow) == 0.0f && bench.ShadowValue(0, SunRow) == 0.0f);
    CHECK(bench.ReadsVirtual(0, SpotRow));
}

// 해를 가상 그림자로 읽으면 물체별 그림자는 자기에게만 드리우는 물체만 만든다. 그 물체는 가상
// 그림자에 그리지 않는다.
TEST(RendererVirtualShadows_KeepsSelfShadows) {
    SystemAllocator allocator;
    Bench bench(allocator);
    bench.flags[1] = render::RenderInstanceCastInsetShadow;
    bench.flags[2] = render::RenderInstanceSelfShadowOnly;
    REQUIRE(bench.surface.ready && bench.Start());
    const render::ShadowFrame& frame = bench.renderer.Shadows();
    REQUIRE(frame.views.Size() == 1u);
    CHECK(frame.views[0].kind == ShadowViewKind::Object && frame.views[0].casterRow == 2u);
    CHECK(frame.views[0].selfShadowOnly && frame.views[0].placed);
    CHECK(bench.ReadsVirtual(0, SunRow));
    shader::ShaderFloat4 objects{};
    REQUIRE(bench.Cell(0, SunRow, 8, objects));
    CHECK(objects.x == 1.0f);

    // 두 물체(0과 1)만 그린다.
    const Span<const render::ShadowRowDraws> rows = bench.Virtual().View(0).draws.Rows();
    REQUIRE(rows.Size() == 2u);
    CHECK(rows[0].row == 0u && rows[1].row == 1u);
}

// Forward+ 화면이 함께 있으면 그 화면이 쓸 inset 그림자도 만들되, 가상 화면의 자료에는 자기에게만
// 드리우는 것만 적는다.
TEST(RendererVirtualShadows_InsetShadowsAreForAtlasViews) {
    SystemAllocator allocator;
    Bench bench(allocator);
    bench.viewCount = 2;
    bench.views[0].renderPath = RenderPath::ForwardPlus;
    bench.flags[1] = render::RenderInstanceCastInsetShadow;
    bench.flags[2] = render::RenderInstanceSelfShadowOnly;
    REQUIRE(bench.surface.ready && bench.Start());
    CHECK(bench.AtlasViews(ShadowViewKind::Object, SunRow) == 2u);
    shader::ShaderFloat4 atlas{};
    shader::ShaderFloat4 paged{};
    REQUIRE(bench.Cell(0, SunRow, 8, atlas) && bench.Cell(1, SunRow, 8, paged));
    CHECK(atlas.x == 2.0f && paged.x == 1.0f);
}

// 화면에서 작은 광원은 atlas와 같은 크기에서 옅어지다 사라진다.
TEST(RendererVirtualShadows_SmallLightsFade) {
    bool faded = false;
    bool gone = false;
    float last = 1.0f;
    for (double radius = 1500.0; radius > 1.0; radius *= 0.8) {
        SystemAllocator allocator;
        Bench bench(allocator);
        bench.lights[PointRow].position = Vec3d(1000.0, 0.0, 0.0);
        bench.lights[PointRow].attenuationRadius = radius;
        REQUIRE(bench.surface.ready && bench.Start());
        const uint32 light = bench.Virtual().LightOf(PointRow, 0);
        CHECK(!gone || light == NoVirtualShadow);
        CHECK(bench.AtlasViews(ShadowViewKind::PointFace, PointRow) == 0u);
        if (light == NoVirtualShadow) {
            gone = true;
            CHECK(bench.ShadowValue(0, PointRow) == 0.0f);
            continue;
        }

        const float fade = bench.Virtual().FadeOf(light);
        shader::ShaderFloat4 cell{};
        REQUIRE(bench.Cell(0, PointRow, render::ForwardLightShadowRow, cell));
        CHECK(cell.z == fade && fade > 0.0f && fade <= last);
        faded = faded || fade < 1.0f;
        last = fade;
    }

    CHECK(faded && gone);
}

// 광선으로 그림자를 구하는 광원도 맵을 갖는다(안개와 반투명이 읽는다). 화소로는 요청하지 않는다.
TEST(RendererVirtualShadows_RayTracedLightsKeepCoarsePages) {
    SystemAllocator allocator;
    Bench bench(allocator);
    render::RaySceneCaps caps;
    caps.supported = true;
    bench.renderer.SetRaySceneCaps(caps);
    bench.settings.rayScene.enabled = true;
    bench.renderer.SetSystemSettings(bench.settings);
    bench.lights[SpotRow].rayShadow = render::RenderRayShadowMode::Enabled;
    REQUIRE(bench.surface.ready && bench.Start());
    REQUIRE(bench.renderer.Views()[0].rayShadows.Size() == 1u);
    const RendererVirtualShadows& shadows = bench.Virtual();
    REQUIRE(shadows.Maps() != nullptr);
    CHECK(bench.ReadsVirtual(0, SpotRow));
    const auto isCoarse = [&](uint32 row) noexcept {
        const uint32 first = shadows.Maps()->FirstMap(shadows.LightOf(row, 0));
        return shadows.Maps()->Maps()[first].coarseOnly;
    };
    CHECK(isCoarse(SpotRow) && !isCoarse(PointRow) && !isCoarse(SunRow));
}

// 끄거나, 장치가 못 하거나, GPU 쪽이 실패하면 atlas로 돌아간다.
TEST(RendererVirtualShadows_FallsBackToTheAtlas) {
    SystemAllocator allocator;
    Bench bench(allocator);
    REQUIRE(bench.surface.ready && bench.Start());
    REQUIRE(bench.Virtual().Maps() != nullptr);
    const auto usesAtlas = [&]() noexcept {
        return bench.Virtual().Maps() == nullptr && bench.Virtual().ViewCount() == 0u &&
               bench.AtlasViews(ShadowViewKind::Cascade, SunRow) == 4u &&
               bench.ShadowValue(0, SpotRow) == 1.0f;
    };

    bench.settings.virtualShadows.enabled = false;
    bench.renderer.SetSystemSettings(bench.settings);
    REQUIRE(bench.Frame());
    CHECK(usesAtlas());

    bench.settings.virtualShadows.enabled = true;
    bench.renderer.SetSystemSettings(bench.settings);
    REQUIRE(bench.Frame());
    CHECK(!usesAtlas());

    bench.renderer.SetVirtualShadowCaps({false});
    REQUIRE(bench.Frame());
    CHECK(usesAtlas());
    bench.renderer.SetVirtualShadowCaps({true});

    bench.renderer.VirtualShadows().MarkUnavailable("test", "Unsupported");
    REQUIRE(bench.Frame());
    CHECK(usesAtlas());
    // 같은 설정은 실패를 지우지 않는다.
    bench.renderer.SetSystemSettings(bench.settings);
    REQUIRE(bench.Frame());
    CHECK(usesAtlas());
    bench.renderer.VirtualShadows().MarkAvailable();
    REQUIRE(bench.Frame());
    CHECK(bench.Virtual().Maps() != nullptr);

    bench.renderer.VirtualShadows().MarkUnavailable("test", "Unsupported");
    bench.settings.virtualShadows.maxPages = 1024;
    bench.renderer.SetSystemSettings(bench.settings);
    REQUIRE(bench.Frame());
    CHECK(bench.Virtual().Maps() != nullptr);

    // 그림자 품질 0은 가상 그림자도 끈다.
    bench.settings.shadows.quality = 0;
    bench.renderer.SetSystemSettings(bench.settings);
    REQUIRE(bench.Frame());
    CHECK(bench.Virtual().Maps() == nullptr && bench.renderer.Shadows().views.IsEmpty());
    CHECK(bench.ShadowValue(0, SunRow) == 0.0f);
}

// 맵은 프레임 사이에 이어지고, 장면을 지우면 함께 없어진다.
TEST(RendererVirtualShadows_MapsLiveWithTheScene) {
    SystemAllocator allocator;
    Bench bench(allocator);
    REQUIRE(bench.surface.ready && bench.Start());
    const render::VirtualShadowMapList* const maps = bench.Virtual().Maps();
    REQUIRE(maps != nullptr);
    REQUIRE(bench.Frame());
    CHECK(bench.Virtual().Maps() == maps);
    // 카메라와 광원이 그대로라 맵의 번호도 그대로다.
    const Span<const render::VirtualShadowMapRemap> remaps = maps->Remaps();
    REQUIRE(remaps.Size() == maps->Maps().Size());
    for (uint32 map = 0; map < remaps.Size(); ++map) {
        CHECK(remaps[map].map == map && remaps[map].shift == IntVec2());
    }

    REQUIRE(bench.renderer.RemoveScene(Scene));
    CHECK(bench.Virtual().Maps() == nullptr && bench.Virtual().ViewCount() == 0u);
}

// 어느 할당이 실패해도 결과는 비거나 온전하고, 다음 프레임은 다시 된다.
TEST(RendererVirtualShadows_AllocationFailure) {
    for (uint64 attempt = 1;; ++attempt) {
        SystemAllocator system;
        test::NFailAllocator failing(system);
        Bench bench(failing);
        bench.viewCount = 2;
        // 첫 프레임은 끄고 지나가, 가상 그림자가 처음 만드는 것만 실패하게 한다.
        bench.settings.virtualShadows.enabled = false;
        bench.renderer.SetSystemSettings(bench.settings);
        REQUIRE(bench.surface.ready && bench.Start() && bench.Frame());
        bench.settings.virtualShadows.enabled = true;
        bench.renderer.SetSystemSettings(bench.settings);
        failing.FailOnAttempt(attempt);
        const bool applied = bench.Frame();
        const bool reached = failing.Attempts() >= attempt;
        failing.DisableFailure();
        const RendererVirtualShadows& shadows = bench.Virtual();
        CHECK((shadows.Maps() == nullptr) == (shadows.ViewCount() == 0u));
        CHECK(!applied || shadows.ViewCount() == 2u);
        REQUIRE(bench.Frame());
        CHECK(shadows.ViewCount() == 2u && bench.ReadsVirtual(1, SunRow));
        if (!reached) {
            CHECK(applied && attempt > 4);
            break;
        }
    }
}

} // namespace renderer_virtual_shadows_tests_file

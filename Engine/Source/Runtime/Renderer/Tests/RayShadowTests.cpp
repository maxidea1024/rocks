#include "RaySceneTestBench.h"

#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/ContactShadows.h>
#include <Renderer/LightGrid.h>
#include <Renderer/RayShadowGpu.h>
#include <Renderer/RayShadowLights.h>
#include <Renderer/RayShadowSettings.h>
#include <Renderer/RenderLightTable.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererRayScenes.h>
#include <Renderer/RendererSettings.h>
#include <Renderer/RendererSystemSettings.h>
#include <RendererShaders/RaySceneShaderParameters.h>
#include <Shared/RaySceneLayout.h>
#include <TestSupport/Test.h>

// 광선 추적 그림자의 CPU 쪽 시험이다(Docs/Design/RayScene 7.1절): 광원을 고르는 규칙과 차례, 광원
// 데이터에 적는 층 번호, 장면을 만드는 view, 추적 pass의 상수, 설정.
using namespace rocks;
using namespace rocks::render;

namespace ray_shadow_tests_file {

using namespace ray_scene_test;

ViewDesc DeferredView() noexcept {
    ViewDesc desc;
    desc.id = MainView;
    desc.renderPath = RenderPath::Deferred;
    desc.horizontalFov = math::HalfPi<double>;
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(256, 256);
    desc.bufferSize = desc.renderSize;
    return desc;
}

RenderLightDesc ShadowLight(RenderLightKind kind, const Vec3d& position, double radius) noexcept {
    RenderLightDesc desc;
    desc.kind = kind;
    desc.position = position;
    desc.color = Vec3d(1.0, 1.0, 1.0);
    desc.attenuationRadius = radius;
    desc.castShadows = true;
    return desc;
}

// 광원 표와 light grid를 만든다.
struct LightBench {
    explicit LightBench(Allocator& allocator) noexcept
        : table(allocator), visible(allocator), grid(allocator), chosen(allocator),
          view(MakeRenderView(DeferredView()).Value()) {
    }

    bool Add(Span<const RenderLightDesc> lights) noexcept {
        for (const RenderLightDesc& light : lights) {
            RenderLightAdd add{RenderLightId{SlotHandle{next++, 1}}, light};
            SceneChangeList changes;
            changes.lightAdds = Span<const RenderLightAdd>(&add, 1);
            if (!table.Reserve(changes)) {
                return false;
            }

            table.Apply(changes);
        }

        return table.GatherViewLights(view, visible).IsOk() &&
               BuildViewLightGrid(view, visible, table, gridSettings, 1u << 20, grid).IsOk();
    }

    bool Select(const RayShadowSettings& settings) noexcept {
        return SelectRayShadowLights(view, visible, table, settings, grid, chosen, dropped).IsOk();
    }

    const shader::ShaderFloat4& Cell(uint32 light, uint32 row) const noexcept {
        return grid.forwardLightData[light * ForwardLightFloat4Count + row];
    }

    RenderLightTable table;
    ViewLights visible;
    ViewLightGrid grid;
    Array<RayShadowLight> chosen;
    RenderView view;
    LightGridSettings gridSettings;
    uint32 next = 0;
    uint32 dropped = 0;
};

// 광원의 값이 설정보다 앞서고, 그림자를 드리우지 않는 광원과 끈 종류는 쓰지 않는다.
TEST(RayShadowLights_ModeKindAndSamplesDecide) {
    struct Case {
        RenderRayShadowMode mode;
        bool project;
        bool expected;
    };
    const Case cases[] = {{RenderRayShadowMode::UseProjectSetting, false, false},
                          {RenderRayShadowMode::UseProjectSetting, true, true},
                          {RenderRayShadowMode::Enabled, false, true},
                          {RenderRayShadowMode::Enabled, true, true},
                          {RenderRayShadowMode::Disabled, false, false},
                          {RenderRayShadowMode::Disabled, true, false}};
    for (const Case& test : cases) {
        RenderLightDesc light = ShadowLight(RenderLightKind::Point, Vec3d(), 100.0);
        light.rayShadow = test.mode;
        RayShadowSettings settings;
        settings.enabled = test.project;
        CHECK(LightTracesRayShadow(light, true, settings) == test.expected);
        CHECK(!LightTracesRayShadow(light, false, settings));
    }

    struct Kind {
        RenderLightKind kind;
        bool RayShadowSettings::* setting;
    };
    const Kind kinds[] = {{RenderLightKind::Directional, &RayShadowSettings::directional},
                          {RenderLightKind::Point, &RayShadowSettings::point},
                          {RenderLightKind::Spot, &RayShadowSettings::spot},
                          {RenderLightKind::Rect, &RayShadowSettings::rect}};
    for (const Kind& off : kinds) {
        RayShadowSettings settings;
        settings.enabled = true;
        settings.*off.setting = false;
        for (const Kind& test : kinds) {
            CHECK(LightTracesRayShadow(ShadowLight(test.kind, Vec3d(), 100.0), true, settings) ==
                  (test.kind != off.kind));
        }
    }

    // 광선 수 0은 그림자 맵으로 되돌린다.
    RayShadowSettings none;
    none.enabled = true;
    none.samples = 0;
    CHECK(!LightTracesRayShadow(ShadowLight(RenderLightKind::Point, Vec3d(), 100.0), true, none));
}

// Deferred로 직접광을 그리는 view만 쓴다.
TEST(RayShadowLights_OnlyLitDeferredViews) {
    const RenderView view = MakeRenderView(DeferredView()).Value();
    CHECK(ViewReadsRayShadows(view));
    RenderView other = view;
    other.renderPath = RenderPath::ForwardPlus;
    CHECK(!ViewReadsRayShadows(other));
    other = view;
    other.lighting = false;
    CHECK(!ViewReadsRayShadows(other));
    other = view;
    other.directLighting = false;
    CHECK(!ViewReadsRayShadows(other));
    for (bool RenderView::* const mode :
         {&RenderView::wireframe, &RenderView::lightmapDensity, &RenderView::stationaryLightOverlap,
          &RenderView::pathTraced}) {
        other = view;
        other.*mode = true;
        CHECK(!ViewReadsRayShadows(other));
    }
}

// 그림자가 구운 mask뿐인 광원은 광선을 쏘지 않고 상한도 쓰지 않는다. mask를 읽지 못하는 view에서는
// 같은 광원이 동적 그림자를 드리우므로 쏜다.
TEST(RayShadowLights_SkipsMaskOnlyLights) {
    SystemAllocator allocator;
    for (const RenderLightKind kind : {RenderLightKind::Directional, RenderLightKind::Point}) {
        RenderLightDesc lights[] = {ShadowLight(kind, Vec3d(1000.0, 0.0, 0.0), 500.0),
                                    ShadowLight(kind, Vec3d(1600.0, 0.0, 0.0), 400.0)};
        for (RenderLightDesc& light : lights) {
            light.mobility = RenderLightMobility::Stationary;
            light.castStaticShadows = true;
            light.precomputedValid = true;
            light.shadowMapChannel = 0;
        }

        lights[0].castShadows = false;
        for (const bool readsMasks : {true, false}) {
            LightBench bench(allocator);
            bench.gridSettings.readsStaticShadows = readsMasks;
            REQUIRE(bench.Add(lights));
            RayShadowSettings settings;
            settings.enabled = true;
            settings.maxLights = 2;
            REQUIRE(bench.Select(settings));
            CHECK(bench.dropped == 0);
            CHECK(bench.chosen.Size() == (readsMasks ? 1u : 2u));
            for (const RayShadowLight& light : bench.chosen) {
                CHECK(!readsMasks || light.id == (RenderLightId{SlotHandle{1, 1}}));
            }

            // 층 번호도 고른 광원에만 있다.
            uint32 layered = 0;
            for (uint32 index = 0; index < 2; ++index) {
                layered += static_cast<uint32>(bench.Cell(index, 9).w) >> 1 != 0 ? 1u : 0u;
            }

            CHECK(layered == bench.chosen.Size());
        }
    }
}

// 방향광이 먼저이고 지역 광원은 크게 보이는 것부터다. 층 번호는 고른 차례이고, 상한을 넘은 광원은
// 칸을 그대로 둔다.
TEST(RayShadowLights_OrderLimitAndLayerCells) {
    SystemAllocator allocator;
    LightBench bench(allocator);
    RenderLightDesc sun = ShadowLight(RenderLightKind::Directional, Vec3d(), 0.0);
    sun.shadowSourceAngleFactor = 2.0f;
    sun.rayShadowSamples = 3;
    sun.contactShadowLength = 0.1f;
    // 반경 ÷ 거리는 0.1, 0.5, 0.25다. 넷째는 그림자가 없다.
    RenderLightDesc lights[] = {ShadowLight(RenderLightKind::Point, Vec3d(2000.0, 0.0, 0.0), 200.0),
                                ShadowLight(RenderLightKind::Point, Vec3d(1000.0, 0.0, 0.0), 500.0),
                                ShadowLight(RenderLightKind::Point, Vec3d(1600.0, 0.0, 0.0), 400.0),
                                ShadowLight(RenderLightKind::Point, Vec3d(500.0, 0.0, 0.0), 400.0),
                                sun};
    lights[3].castShadows = false;
    lights[1].transmission = true;
    REQUIRE(bench.Add(lights));
    REQUIRE(bench.grid.directionalCount == 1 && bench.grid.localCount == 4);

    RayShadowSettings settings;
    settings.enabled = true;
    settings.maxLights = 3;
    REQUIRE(bench.Select(settings));
    REQUIRE(bench.chosen.Size() == 3);
    CHECK(bench.dropped == 1);
    CHECK(bench.chosen[0].kind == RenderLightKind::Directional && bench.chosen[0].samples == 3 &&
          bench.chosen[0].sourceScale == 2.0f && !bench.chosen[0].transmission);
    CHECK(bench.Cell(bench.chosen[1].lightIndex, 0).x == 1000.0f && bench.chosen[1].transmission);
    CHECK(bench.Cell(bench.chosen[2].lightIndex, 0).x == 1600.0f && !bench.chosen[2].transmission);
    CHECK(bench.chosen[1].sourceScale == 1.0f && bench.chosen[1].samples == 1);

    for (uint32 index = 0; index < 5; ++index) {
        uint32 layer = 0;
        for (uint32 place = 0; place < 3; ++place) {
            layer = bench.chosen[place].lightIndex == index ? place + 1 : layer;
        }

        const shader::ShaderFloat4* const packed =
            &bench.grid.forwardLightData[index * ForwardLightFloat4Count];
        const bool eligible = ContactShadowLightFromPacked(packed).eligible;
        CHECK(bench.Cell(index, 9).w == PackRayShadowCell(eligible, layer));
        CHECK(static_cast<uint32>(bench.Cell(index, 9).w) >> 1 == layer);
    }

    // 상한 0은 아무것도 고르지 않는다.
    LightBench none(allocator);
    REQUIRE(none.Add(lights));
    settings.maxLights = 0;
    REQUIRE(none.Select(settings));
    CHECK(none.chosen.IsEmpty() && none.dropped == 4);
}

// 설정의 광선 수가 광원의 값을 바꾸고 상한에서 멈춘다.
TEST(RayShadowLights_SamplesOverride) {
    SystemAllocator allocator;
    RenderLightDesc light = ShadowLight(RenderLightKind::Point, Vec3d(1000.0, 0.0, 0.0), 500.0);
    light.rayShadowSamples = 5;
    const int32 values[][2] = {{-1, 5}, {2, 2}, {1000, RenderLightMaxRayShadowSamples}};
    for (const auto& value : values) {
        LightBench bench(allocator);
        REQUIRE(bench.Add(Span<const RenderLightDesc>(&light, 1)));
        RayShadowSettings settings;
        settings.enabled = true;
        settings.samples = value[0];
        REQUIRE(bench.Select(settings));
        REQUIRE(bench.chosen.Size() == 1);
        CHECK(bench.chosen[0].samples == static_cast<uint32>(value[1]));
    }
}

// 층 번호는 contact shadow의 표지를 바꾸지 않는다.
TEST(RayShadowLights_CellKeepsContactShadowFlag) {
    CHECK(PackRayShadowCell(false, 0) == 0.0f && PackRayShadowCell(true, 0) == 1.0f);
    CHECK(PackRayShadowCell(false, 1) == 2.0f &&
          PackRayShadowCell(true, RayShadowMaxLights) == 33.0f);
    RenderLightDesc light = ShadowLight(RenderLightKind::Point, Vec3d(100.0, 0.0, 0.0), 50.0);
    shader::ShaderFloat4 packed[ForwardLightFloat4Count];
    PackForwardLightData(light, Vec3d(), packed);
    for (const bool eligible : {false, true}) {
        packed[9].w = PackRayShadowCell(eligible, 4);
        CHECK(ContactShadowLightFromPacked(packed).eligible == eligible);
    }
}

// 광선 추적 그림자를 쓰는 view만 장면을 갖는다. 끈 설정과 지원하지 않는 장치에서는 만들지 않는다.
TEST(RendererRayScenes_ShadowViewsGetAScene) {
    Bench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(InstanceAddOf(0, TranslationOf(0.0))));
    RendererRayScenes scenes(bench.allocator);
    ViewDesc view;
    view.id = MainView;
    view.cameraLocation = bench.origin;
    const auto update = [&](Span<const ViewId> shadowViews) noexcept {
        ++bench.frame;
        return scenes
            .Update(bench.scene, bench.gpu, bench.meshes, bench.materials,
                    Span<const ViewDesc>(&view, 1), {}, bench.frame, shadowViews)
            .IsOk();
    };
    const ViewId wanted[] = {MainView};
    const ViewId another[] = {ViewId{SlotHandle{MainView.slot.index + 1, 1}}};
    CHECK(!scenes.CanTrace());
    REQUIRE(update(wanted));
    CHECK(!scenes.IsActive());

    scenes.SetCaps(RaySceneCaps{true});
    CHECK(scenes.CanTrace());
    REQUIRE(update({}));
    CHECK(!scenes.IsActive());
    REQUIRE(update(another));
    CHECK(!scenes.IsActive());
    REQUIRE(update(wanted));
    REQUIRE(scenes.IsActive() && scenes.FindScene(Scene) != nullptr);
    CHECK(scenes.FindScene(Scene)->Views().Size() == 1);

    RaySceneSettings settings;
    settings.enabled = false;
    scenes.SetSettings(settings);
    CHECK(!scenes.CanTrace());
    REQUIRE(update(wanted));
    CHECK(!scenes.IsActive());
}

// 크기가 있는 광원만 잡음을 없앤다. 방향광은 그림자의 배율까지 곱한 크기를 본다. 고른 광원은
// 이력을 찾을 id를 갖는다.
TEST(RayShadowLights_SizedLightsAreDenoised) {
    struct Case {
        RenderLightKind kind;
        float radius;
        float length;
        float factor;
        bool expected;
    };
    const Case cases[] = {{RenderLightKind::Directional, 0.0f, 0.0f, 1.0f, false},
                          {RenderLightKind::Directional, 0.01f, 0.0f, 1.0f, true},
                          {RenderLightKind::Directional, 0.01f, 0.0f, 0.0f, false},
                          {RenderLightKind::Point, 0.0f, 0.0f, 1.0f, false},
                          {RenderLightKind::Point, 5.0f, 0.0f, 0.0f, true},
                          {RenderLightKind::Point, 0.0f, 5.0f, 1.0f, true},
                          {RenderLightKind::Spot, 0.0f, 0.0f, 1.0f, false},
                          {RenderLightKind::Spot, 5.0f, 0.0f, 1.0f, true},
                          {RenderLightKind::Rect, 5.0f, 5.0f, 1.0f, true}};
    for (const Case& test : cases) {
        RenderLightDesc light = ShadowLight(test.kind, Vec3d(1000.0, 0.0, 0.0), 500.0);
        light.sourceRadius = test.radius;
        light.sourceLength = test.length;
        light.shadowSourceAngleFactor = test.factor;
        CHECK(RayShadowLightHasSize(light) == test.expected);
    }

    SystemAllocator allocator;
    LightBench bench(allocator);
    RenderLightDesc lights[] = {
        ShadowLight(RenderLightKind::Point, Vec3d(1000.0, 0.0, 0.0), 500.0),
        ShadowLight(RenderLightKind::Point, Vec3d(1600.0, 0.0, 0.0), 400.0)};
    lights[1].sourceRadius = 4.0f;
    REQUIRE(bench.Add(lights));
    RayShadowSettings settings;
    settings.enabled = true;
    REQUIRE(bench.Select(settings));
    REQUIRE(bench.chosen.Size() == 2);
    CHECK(!bench.chosen[0].denoise && bench.chosen[1].denoise);
    CHECK(bench.chosen[0].id == (RenderLightId{SlotHandle{0, 1}}) &&
          bench.chosen[1].id == (RenderLightId{SlotHandle{1, 1}}));
}

// 추적 pass의 상수다.
TEST(RayShadowGpu_TraceConstants) {
    RayShadowLight light;
    light.lightIndex = 7;
    light.samples = 4;
    light.sourceScale = 1.5f;
    RayShadowSettings settings;
    settings.twoSided = false;
    settings.acceptFirstHit = false;
    settings.normalBias = 0.25f;
    settings.selfIntersectionDistance = 2.0f;
    settings.subsurfaceDistance = 300.0f;
    settings.subsurfaceFadeStart = 40.0f;
    settings.subsurfaceFadeEnd = 50.0f;
    settings.polyteErrorScale = 3.0f;
    settings.polyteErrorMaxDistance = 25.0f;
    RayShadowTraceConstants constants = MakeRayShadowTraceConstants(light, 2, settings);
    CHECK(constants.rayShadowControl.x == 7 && constants.rayShadowControl.y == 4 &&
          constants.rayShadowControl.z == 2 && constants.rayShadowControl.w == 0);
    CHECK(constants.rayShadowBias.x == 0.25f && constants.rayShadowBias.y == 2.0f &&
          constants.rayShadowBias.z == 300.0f && constants.rayShadowBias.w == 1.5f);
    CHECK(constants.rayShadowFade.x == 40.0f && constants.rayShadowFade.y == 50.0f &&
          constants.rayShadowFade.z == 3.0f && constants.rayShadowFade.w == 25.0f);

    light.transmission = true;
    CHECK(MakeRayShadowTraceConstants(light, 0, settings).rayShadowControl.w ==
          RayShadowTransmission);
    light.transmission = false;
    settings.twoSided = true;
    CHECK(MakeRayShadowTraceConstants(light, 0, settings).rayShadowControl.w == RayShadowTwoSided);
    settings.twoSided = false;
    settings.acceptFirstHit = true;
    CHECK(MakeRayShadowTraceConstants(light, 0, settings).rayShadowControl.w ==
          RayShadowAcceptFirstHit);
}

// 설정은 CVar에서 온다.
TEST(RayShadowSettings_FromCVars) {
    {
        test::config::ConfigFixture fixture(test::config::DevelopmentRules());
        config::ConfigContext& context = fixture.Context();
        REQUIRE(RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(RendererSystemSettingsFromCVars().rayShadows == RayShadowSettings{});
    }

    test::config::ConfigFixture fixture(test::config::DevelopmentRules());
    config::ConfigContext& context = fixture.Context();
    REQUIRE(RegisterRendererSettings(context));
    const char* const assignments[][2] = {
        {"render.ray_shadows.enabled", "true"},
        {"render.ray_shadows.directional", "false"},
        {"render.ray_shadows.point", "false"},
        {"render.ray_shadows.spot", "false"},
        {"render.ray_shadows.rect", "false"},
        {"render.ray_shadows.max_lights", "5"},
        {"render.ray_shadows.samples", "4"},
        {"render.ray_shadows.normal_bias", "0.5"},
        {"render.ray_shadows.self_intersection_distance", "3"},
        {"render.ray_shadows.polyte_error_scale", "1.5"},
        {"render.ray_shadows.polyte_error_max_distance", "40"},
        {"render.ray_shadows.two_sided", "false"},
        {"render.ray_shadows.accept_first_hit", "false"},
        {"render.ray_shadows.subsurface_distance", "600"},
        {"render.ray_shadows.subsurface_fade_start", "70"},
        {"render.ray_shadows.subsurface_fade_end", "80"},
        {"render.ray_shadows.denoiser.enabled", "false"},
        {"render.ray_shadows.denoiser.reconstruction_samples", "16"},
        {"render.ray_shadows.denoiser.prefilter_passes", "2"},
        {"render.ray_shadows.denoiser.temporal", "false"},
        {"render.ray_shadows.denoiser.history_samples", "3"},
        {"render.ray_shadows.denoiser.transmission", "false"}};
    for (const auto& assignment : assignments) {
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                      assignment[1]));
    }

    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    RayShadowSettings expected;
    expected.enabled = true;
    expected.directional = expected.point = expected.spot = expected.rect = false;
    expected.maxLights = 5;
    expected.samples = 4;
    expected.normalBias = 0.5f;
    expected.selfIntersectionDistance = 3.0f;
    expected.polyteErrorScale = 1.5f;
    expected.polyteErrorMaxDistance = 40.0f;
    expected.twoSided = expected.acceptFirstHit = false;
    expected.subsurfaceDistance = 600.0f;
    expected.subsurfaceFadeStart = 70.0f;
    expected.subsurfaceFadeEnd = 80.0f;
    expected.denoiser.enabled = expected.denoiser.temporal = false;
    expected.denoiser.transmission = false;
    expected.denoiser.reconstructionSamples = 16;
    expected.denoiser.prefilterPasses = 2;
    expected.denoiser.historySamples = 3;
    CHECK(RendererSystemSettingsFromCVars().rayShadows == expected);
}

} // namespace ray_shadow_tests_file

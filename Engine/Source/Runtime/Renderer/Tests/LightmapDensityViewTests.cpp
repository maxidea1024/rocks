#include "RendererTestMaterials.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/LightmapDensitySettings.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererSystemSettings.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 편집 보기 모드 Lightmap Density의 시험이다(Docs/Design/Ignis 14.19.3절): 색 식과 기준값 검사,
// 셰이더가 없을 때 Lit으로 바꾸기, 그리는 묶음(불투명과 마스크만), 장면 상수. 같은 장면을 쓰는
// Stationary Light Overlap(14.19.4절)의 묶음도 본다.
using namespace rocks;

namespace lightmap_density_view_tests_file {

namespace {

constexpr render::RenderSceneId Scene{23, 1, 0};
constexpr render::RenderMeshId Mesh{SlotHandle{0, 1}};
constexpr float Tolerance = 1.0e-5f;

constexpr char MissingShadersError[] =
    "Lightmap Density and Lightmap Texels view modes need the development shaders of the engine "
    "shader library; the view {Index}:{Generation} is drawn as Lit";
constexpr char MissingOverlapShadersError[] =
    "Stationary Light Overlap view mode needs the development shaders of the engine shader "
    "library; the view {Index}:{Generation} is drawn as Lit";
constexpr char InvalidSettingsWarning[] =
    "render.lightmap_density.ideal must be greater than 0 and less than "
    "render.lightmap_density.max; the default values are used";

bool IsNear(const Vec3& left, const Vec3& right) noexcept {
    return (left - right).Length() <= Tolerance;
}

class DensityLogCapture final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        missingShaders += event.messageTemplate == StringView(MissingShadersError) ? 1u : 0u;
        missingOverlapShaders +=
            event.messageTemplate == StringView(MissingOverlapShadersError) ? 1u : 0u;
        invalidSettings += event.messageTemplate == StringView(InvalidSettingsWarning) ? 1u : 0u;
        return Result<void>::Success();
    }

    uint32 missingShaders = 0;
    uint32 missingOverlapShaders = 0;
    uint32 invalidSettings = 0;
};

// 머티리얼 다섯(불투명, 마스크, 반투명, 하늘, 물)마다 카메라를 감싸는 인스턴스 하나가 있는
// 장면이다.
struct DensityBench {
    static constexpr uint32 MaterialCount = 5;

    DensityBench() noexcept
        : scheduler(allocator), renderer(allocator, {&scheduler, render::DefaultFrameSlots}),
          opaque(allocator, {}), masked(allocator, Masked()), translucent(allocator, Translucent()),
          sky(allocator, Sky()), water(allocator, Water()) {
        renderer.SetMaterialContext(&context.context);
        stream.buffer = render::RenderBufferRef{SlotHandle{0, 1}};
        stream.stride = 12;
        section = render::RenderMeshSection{0, 36};
        mesh.streams = Span<const render::RenderVertexStreamDesc>(&stream, 1);
        mesh.indices.buffer = render::RenderBufferRef{SlotHandle{1, 1}};
        mesh.sections = Span<const render::RenderMeshSection>(&section, 1);
        mesh.bounds.extent = Vec3d(500.0, 500.0, 500.0);
        mesh.bounds.sphereRadius = 866.1;
        view.id = render::ViewId{SlotHandle{0, 1}};
        view.renderSize = IntVec2(64, 64);
        view.bufferSize = IntVec2(64, 64);
        ready = opaque.ready && masked.ready && translucent.ready && sky.ready && water.ready;
    }

    static renderer_test::TestMaterialOptions Masked() noexcept {
        renderer_test::TestMaterialOptions options;
        options.blendMode = BlendMode::Masked;
        options.usesOpacityMask = true;
        return options;
    }

    static renderer_test::TestMaterialOptions Translucent() noexcept {
        renderer_test::TestMaterialOptions options;
        options.blendMode = BlendMode::Translucent;
        return options;
    }

    static renderer_test::TestMaterialOptions Sky() noexcept {
        renderer_test::TestMaterialOptions options;
        options.isSky = true;
        return options;
    }

    static renderer_test::TestMaterialOptions Water() noexcept {
        renderer_test::TestMaterialOptions options;
        options.shadingModels = 1u << static_cast<uint32>(ShadingModel::SingleLayerWater);
        return options;
    }

    static render::RenderMaterialId MaterialId(uint32 index) noexcept {
        return render::RenderMaterialId{SlotHandle{index, 1}};
    }

    bool Start() noexcept {
        const render::RenderMaterialAdd materialAdds[MaterialCount] = {
            {MaterialId(0), opaque.Desc()},
            {MaterialId(1), masked.Desc()},
            {MaterialId(2), translucent.Desc()},
            {MaterialId(3), sky.Desc()},
            {MaterialId(4), water.Desc()}};
        const render::RenderMeshAdd meshAdds[] = {{Mesh, mesh}};
        render::RenderMaterialId sections[MaterialCount];
        render::RenderInstanceAdd adds[MaterialCount];
        for (uint32 index = 0; index < MaterialCount; ++index) {
            sections[index] = MaterialId(index);
            adds[index].id = render::RenderInstanceId{SlotHandle{index, 1}};
            adds[index].desc.mesh = Mesh;
            adds[index].desc.localToWorld = Mat4d::Identity();
            adds[index].desc.sectionMaterials =
                Span<const render::RenderMaterialId>(&sections[index], 1);
        }

        render::SceneChangeList changes;
        changes.materialAdds = materialAdds;
        changes.meshAdds = meshAdds;
        changes.adds = adds;
        return Frame(changes);
    }

    bool Frame(const render::SceneChangeList& changes = {}) noexcept {
        render::RendererFramePacket packet;
        packet.scene = Scene;
        packet.changes = changes;
        packet.views = Span<const render::ViewDesc>(&view, 1);
        return renderer.ApplyFrame(packet, renderer.FrameNumber() + 1).IsOk() &&
               renderer.Views().Size() == 1;
    }

    SystemAllocator allocator;
    WorkerScheduler scheduler;
    render::Renderer renderer;
    renderer_test::TestMaterialContext context;
    renderer_test::TestMaterial opaque;
    renderer_test::TestMaterial masked;
    renderer_test::TestMaterial translucent;
    renderer_test::TestMaterial sky;
    renderer_test::TestMaterial water;
    render::RenderVertexStreamDesc stream;
    render::RenderMeshSection section;
    render::RenderMeshDesc mesh;
    render::ViewDesc view;
    bool ready = false;
};

} // namespace

// 0은 파랑, 이상값은 초록, 최대 이상은 빨강이다. 사이는 밀도의 제곱으로 잇는다.
TEST(LightmapDensity_ColorFollowsTheSquaredDensity) {
    const render::LightmapDensitySettings settings;
    const auto color = [&settings](float density) noexcept {
        return render::ReferenceLightmapDensityColor(density, settings);
    };
    CHECK(IsNear(color(0.0f), Vec3(0.0f, 0.0f, 1.0f)));
    CHECK(IsNear(color(0.1f), Vec3(0.0f, 0.25f, 0.75f)));
    CHECK(IsNear(color(settings.ideal), Vec3(0.0f, 1.0f, 0.0f)));
    // (0.5² − 0.2²) ÷ (0.8² − 0.2²) = 0.35다.
    CHECK(IsNear(color(0.5f), Vec3(0.35f, 0.65f, 0.0f)));
    CHECK(IsNear(color(settings.max), Vec3(1.0f, 0.0f, 0.0f)));
    CHECK(IsNear(color(100.0f), Vec3(1.0f, 0.0f, 0.0f)));

    CHECK(render::IsValidLightmapDensitySettings(settings));
    CHECK(!render::IsValidLightmapDensitySettings({0.0f, 1.0f}));
    CHECK(!render::IsValidLightmapDensitySettings({-0.1f, 1.0f}));
    CHECK(!render::IsValidLightmapDensitySettings({0.5f, 0.5f}));
    CHECK(!render::IsValidLightmapDensitySettings({0.5f, 0.2f}));
    CHECK(
        !render::IsValidLightmapDensitySettings({0.5f, platform::PlatformMath::Infinity<float>()}));
}

// texel 상태 보기(14.19.6절)는 밀도 보기와 같은 셰이더로 같은 묶음을 그린다. 모드는 셰이더가 View
// 상수로 가른다.
TEST(LightmapTexels_ViewDrawsTheDensityItems) {
    DensityBench bench;
    REQUIRE(bench.ready);
    bench.view.viewMode = render::RenderViewMode::LightmapTexels;
    REQUIRE((bench.Start() && bench.Frame()));
    CHECK(bench.renderer.Views()[0].view.viewMode == render::RenderViewMode::Lit);
    bench.renderer.SetLightmapDensityShaders(true);
    REQUIRE(bench.Frame());
    const render::RenderViewResult& texels = bench.renderer.Views()[0];
    CHECK(texels.view.viewMode == render::RenderViewMode::LightmapTexels);
    CHECK((texels.view.lightmapDensity && texels.view.IsViewModePass()));
    CHECK((texels.baseBatches.IsEmpty() && texels.translucentBatches.IsEmpty()));
    uint32 drawn = 0;
    for (const render::InstanceBatch& batch : texels.lightmapDensityBatches) {
        drawn += batch.count;
    }

    CHECK(drawn == 2u);
}

// 셰이더가 없으면 Lit으로 그리고 Error는 한 번이다. 있으면 그 view의 묶음은 base pass 항목(불투명과
// 마스크) 하나씩뿐이다.
TEST(LightmapDensity_ViewNeedsShadersAndDrawsOpaqueItems) {
    DensityBench bench;
    REQUIRE(bench.ready);
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    DensityLogCapture capture;
    LogSystem logs(bench.allocator, config);
    REQUIRE((logs.Start() && logs.AddSink(capture)));
    LogInstallScope installed(logs);

    bench.view.viewMode = render::RenderViewMode::LightmapDensity;
    REQUIRE(bench.Start());
    REQUIRE(bench.Frame());
    const render::RenderViewResult& lowered = bench.renderer.Views()[0];
    CHECK(lowered.view.viewMode == render::RenderViewMode::Lit);
    CHECK(!lowered.view.lightmapDensity && !lowered.view.IsViewModePass());
    CHECK(lowered.lightmapDensityBatches.IsEmpty() && !lowered.baseBatches.IsEmpty());
    (void)logs.Pump();
    CHECK(capture.missingShaders == 1u);

    bench.renderer.SetLightmapDensityShaders(true);
    REQUIRE(bench.Frame());
    const render::RenderViewResult& density = bench.renderer.Views()[0];
    CHECK(density.view.lightmapDensity && density.view.IsViewModePass() && !density.view.lighting);
    CHECK(density.baseBatches.IsEmpty() && density.batches.IsEmpty() &&
          density.translucentBatches.IsEmpty() && density.skyBatches.IsEmpty() &&
          density.waterBatches.IsEmpty() && density.wireframeBatches.IsEmpty());
    uint32 drawn[DensityBench::MaterialCount] = {};
    for (const render::InstanceBatch& batch : density.lightmapDensityBatches) {
        REQUIRE(batch.material.slot.index < DensityBench::MaterialCount);
        drawn[batch.material.slot.index] += batch.count;
    }

    CHECK((drawn[0] == 1u && drawn[1] == 1u && drawn[2] == 0u && drawn[3] == 0u && drawn[4] == 0u));

    // 다른 보기 모드로 돌아가면 남지 않는다.
    bench.view.viewMode = render::RenderViewMode::Lit;
    REQUIRE(bench.Frame());
    CHECK(bench.renderer.Views()[0].lightmapDensityBatches.IsEmpty());
    CHECK(!bench.renderer.Views()[0].baseBatches.IsEmpty());
    (void)logs.Pump();
    CHECK(capture.missingShaders == 1u);
}

// Stationary Light Overlap view도 셰이더가 없으면 Lit이다. 있으면 depth 묶음만 만든다. 위치 전용
// 묶음은 불투명, 머티리얼 depth 묶음은 마스크다. 앞 프레임에 이어져도 velocity가 없다.
TEST(StationaryLightOverlap_ViewNeedsShadersAndDrawsDepthOnly) {
    DensityBench bench;
    REQUIRE(bench.ready);
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    DensityLogCapture capture;
    LogSystem logs(bench.allocator, config);
    REQUIRE((logs.Start() && logs.AddSink(capture)));
    LogInstallScope installed(logs);

    bench.view.viewMode = render::RenderViewMode::StationaryLightOverlap;
    REQUIRE(bench.Start());
    REQUIRE(bench.Frame());
    CHECK(bench.renderer.Views()[0].view.viewMode == render::RenderViewMode::Lit);
    CHECK(!bench.renderer.Views()[0].baseBatches.IsEmpty());
    (void)logs.Pump();
    CHECK((capture.missingOverlapShaders == 1u && capture.missingShaders == 0u));

    bench.renderer.SetStationaryLightOverlapShaders(true);
    for (uint32 frame = 0; frame < 2; ++frame) {
        REQUIRE(bench.Frame());
        const render::RenderViewResult& overlap = bench.renderer.Views()[0];
        CHECK((overlap.view.stationaryLightOverlap && overlap.view.IsViewModePass()));
        CHECK((!overlap.batches.IsEmpty() && !overlap.materialDepthBatches.IsEmpty()));
        CHECK((overlap.baseBatches.IsEmpty() && overlap.translucentBatches.IsEmpty() &&
               overlap.skyBatches.IsEmpty() && overlap.waterBatches.IsEmpty() &&
               overlap.velocityBatches.IsEmpty() && overlap.materialVelocityBatches.IsEmpty() &&
               overlap.lightmapDensityBatches.IsEmpty()));
        uint32 drawn = 0;
        for (const render::InstanceBatch& batch : overlap.materialDepthBatches) {
            drawn += batch.count;
        }

        CHECK(drawn == 1u);
    }

    (void)logs.Pump();
    CHECK(capture.missingOverlapShaders == 1u);
}

// 장면 상수에는 기준의 제곱이 실린다. 틀린 기준은 기본값으로 바꾸고 Warning을 바뀔 때 한 번 낸다.
TEST(LightmapDensity_SceneConstantsHoldTheSquaredThresholds) {
    DensityBench bench;
    REQUIRE(bench.ready);
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    DensityLogCapture capture;
    LogSystem logs(bench.allocator, config);
    REQUIRE((logs.Start() && logs.AddSink(capture)));
    LogInstallScope installed(logs);
    REQUIRE(bench.Start());
    const auto holds = [&bench](float ideal, float max) noexcept {
        const render::SceneConstants& constants = bench.renderer.LastSceneConstants();
        return platform::BitCast<float>(constants.lightmapDensityIdealSquaredBits) ==
                   ideal * ideal &&
               platform::BitCast<float>(constants.lightmapDensityMaxSquaredBits) == max * max;
    };
    CHECK(holds(0.2f, 0.8f));

    render::RendererSystemSettings settings;
    settings.lightmapDensity = {0.5f, 2.0f};
    bench.renderer.SetSystemSettings(settings);
    REQUIRE(bench.Frame());
    CHECK(holds(0.5f, 2.0f));

    settings.lightmapDensity = {2.0f, 0.5f};
    bench.renderer.SetSystemSettings(settings);
    bench.renderer.SetSystemSettings(settings);
    REQUIRE(bench.Frame());
    CHECK(holds(0.2f, 0.8f));
    (void)logs.Pump();
    CHECK(capture.invalidSettings == 1u);
}

} // namespace lightmap_density_view_tests_file

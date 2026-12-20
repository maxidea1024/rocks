#include "RendererTestMaterials.h"

#include "../../../../Shaders/Shared/AlphaHoldoutDefinitions.h"
#include "../../../../Shaders/Shared/SubsurfaceProfileLayout.h"

#include <Core/Memory/SystemAllocator.h>
#include <Renderer/AlphaHoldout.h>
#include <Renderer/DistortionGpu.h>
#include <Renderer/Renderer.h>
#include <Renderer/TranslucencyComposeGpu.h>
#include <Renderer/TranslucencyComposition.h>
#include <Renderer/TranslucentHoldoutGpu.h>
#include <Renderer/VolumetricCloudGpu.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// primitive alpha holdout(Docs/Design/Renderer 46.5절 HO2)의 판정과 View 표지 시험이다.
using namespace rocks;

namespace alpha_holdout_tests_file {

constexpr uint32 FrameSlots = 2;

// 판정은 지원·전파·view 허용이 모두 참이고 capture view가 아닐 때만 참이다(16 조합 — UE
// IsPrimitiveAlphaHoldoutEnabled). holdout bit는 HLSL 정의와 같고 subsurface bit와 겹치지 않는다.
TEST(AlphaHoldout_EnabledNeedsSupportPropagateAllowAndNoCapture) {
    for (uint32 mask = 0; mask < 16; ++mask) {
        const bool support = (mask & 1u) != 0;
        const bool propagate = (mask & 2u) != 0;
        const bool allowed = (mask & 4u) != 0;
        const bool capture = (mask & 8u) != 0;
        CHECK(render::PrimitiveAlphaHoldoutEnabled(support, propagate, allowed, capture) ==
              (mask == 7u));
    }

    static_assert(render::ViewFlagPrimitiveAlphaHoldout == VIEW_FLAG_PRIMITIVE_ALPHA_HOLDOUT);
    static_assert(render::MeshDrawFlagAlphaHoldout == MESH_DRAW_FLAG_ALPHA_HOLDOUT);
    CHECK((render::ViewFlagPrimitiveAlphaHoldout &
           (render::SubsurfaceViewDualSpecular | render::SubsurfaceViewScattering)) == 0u);
    CHECK((render::MeshDrawFlagAlphaHoldout &
           (render::MeshDrawFlagReceivesDecals | render::MeshDrawFlagCastContactShadow)) == 0u);
}

// Renderer가 View 상수에 holdout bit를 싣는다(AddViewResult): 지원 켠 렌더러에서는 전파를 켜고
// 허용한 view(Forward+·Deferred)만 켜진다. 허용 끈 view, 전파 끈 view, 지원 끈 렌더러는 꺼진다.
// Deferred view의 subsurface bit(SubsurfaceViewDualSpecular)는 그대로다.
TEST(AlphaHoldout_RendererSetsViewFlag) {
    constexpr uint32 ViewCount = 4;
    render::ViewDesc views[ViewCount];
    for (uint32 index = 0; index < ViewCount; ++index) {
        views[index].id = render::ViewId{SlotHandle{index, 1}};
        views[index].renderSize = IntVec2(64, 64);
        views[index].bufferSize = IntVec2(64, 64);
        views[index].post.propagateAlpha = true;
    }

    views[1].renderPath = render::RenderPath::Deferred;
    views[2].allowPrimitiveAlphaHoldout = false;
    views[3].post.propagateAlpha = false;
    const bool supportModes[] = {true, false};
    for (const bool support : supportModes) {
        SystemAllocator allocator;
        WorkerScheduler scheduler(allocator);
        render::RendererDesc desc{&scheduler, FrameSlots};
        desc.supportPrimitiveAlphaHoldout = support;
        render::Renderer renderer(allocator, desc);
        renderer_test::TestMaterialContext context;
        renderer.SetMaterialContext(&context.context);
        render::RendererFramePacket packet;
        packet.scene = render::RenderSceneId{3, 1, 0};
        packet.views = views;
        REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
        REQUIRE(renderer.Views().Size() == ViewCount);
        const auto holdout = [&](uint32 index) noexcept {
            return (renderer.Views()[index].constants.viewFlags &
                    render::ViewFlagPrimitiveAlphaHoldout) != 0u;
        };
        CHECK(holdout(0) == support);
        CHECK(holdout(1) == support);
        CHECK(!holdout(2));
        CHECK(!holdout(3));
        CHECK((renderer.Views()[1].constants.viewFlags & render::SubsurfaceViewDualSpecular) !=
              0u);
    }
}

// 환경 holdout 표지(46.6절 HO3 — UE EnvironmentComponentsFlags)는 view 허용 ∧ capture 아님일 때만
// 환경마다 bit 하나다. bit는 HLSL 정의와 같고 앞 bit와 겹치지 않는다.
// 반투명 holdout 블렌드(46.7절 HO4 — UE GetTranslucentBlendState): AlphaHoldout 블렌드 모드의 보통
// pass 블렌드, 누적 pass(모든 블렌드 모드·ThinTranslucent 같은 블렌드), 합성 pass(alpha만 씀).
TEST(AlphaHoldout_TranslucentBlends) {
    using graphics::BlendFactor;
    static_assert(render::MeshDrawFlagTranslucentHoldoutPass ==
                  MESH_DRAW_FLAG_TRANSLUCENT_HOLDOUT_PASS);
    static_assert((render::MeshDrawFlagTranslucentHoldoutPass &
                   (render::MeshDrawFlagReceivesDecals | render::MeshDrawFlagCastContactShadow |
                    render::MeshDrawFlagAlphaHoldout)) == 0);
    const render::TranslucentBlendPass passes[] = {render::TranslucentBlendPass::Standard,
                                                   render::TranslucentBlendPass::Separated,
                                                   render::TranslucentBlendPass::Modulate};
    for (const render::TranslucentBlendPass pass : passes) {
        const graphics::ColorTargetBlend blend = render::TranslucentBlendFor(
            BlendMode::AlphaHoldout, render::ThinTranslucentBlend::None, pass);
        CHECK(blend.enable);
        CHECK(blend.sourceColor == BlendFactor::Zero);
        CHECK(blend.destinationColor == BlendFactor::InverseSourceAlpha);
        CHECK(blend.sourceAlpha == BlendFactor::One);
        CHECK(blend.destinationAlpha == BlendFactor::InverseSourceAlpha);
        CHECK(blend.writeMask == graphics::ColorWriteMask::All);
    }

    const BlendMode modes[] = {BlendMode::Translucent, BlendMode::Additive, BlendMode::Modulate,
                               BlendMode::AlphaComposite, BlendMode::AlphaHoldout};
    const render::ThinTranslucentBlend thins[] = {render::ThinTranslucentBlend::None,
                                                  render::ThinTranslucentBlend::DualSource,
                                                  render::ThinTranslucentBlend::GreyTransmittance};
    for (const BlendMode mode : modes) {
        for (const render::ThinTranslucentBlend thin : thins) {
            const graphics::ColorTargetBlend blend =
                render::TranslucentBlendFor(mode, thin, render::TranslucentBlendPass::Holdout);
            CHECK(blend.enable);
            CHECK(blend.sourceColor == BlendFactor::One);
            CHECK(blend.destinationColor == BlendFactor::SourceAlpha);
            CHECK(blend.sourceAlpha == BlendFactor::Zero);
            CHECK(blend.destinationAlpha == BlendFactor::SourceAlpha);
            CHECK(blend.writeMask == graphics::ColorWriteMask::All);
        }
    }

    const graphics::ColorTargetBlend compose = render::TranslucentHoldoutComposeBlend();
    CHECK(!compose.enable);
    CHECK(compose.writeMask == graphics::ColorWriteMask::Alpha);
}

TEST(AlphaHoldout_EnvironmentViewFlags) {
    for (uint32 mask = 0; mask < 32; ++mask) {
        const bool sky = (mask & 1u) != 0;
        const bool cloud = (mask & 2u) != 0;
        const bool fog = (mask & 4u) != 0;
        const bool allowed = (mask & 8u) != 0;
        const bool capture = (mask & 16u) != 0;
        const uint32 expected = allowed && !capture
                                    ? (sky ? render::ViewFlagSkyAtmosphereHoldout : 0u) |
                                          (cloud ? render::ViewFlagVolumetricCloudHoldout : 0u) |
                                          (fog ? render::ViewFlagHeightFogHoldout : 0u)
                                    : 0u;
        CHECK(render::EnvironmentHoldoutViewFlags(sky, cloud, fog, allowed, capture) == expected);
    }

    static_assert(render::ViewFlagPropagateAlpha == VIEW_FLAG_PROPAGATE_ALPHA);
    static_assert(render::ViewFlagSkyAtmosphereHoldout == VIEW_FLAG_SKY_ATMOSPHERE_HOLDOUT);
    static_assert(render::ViewFlagVolumetricCloudHoldout == VIEW_FLAG_VOLUMETRIC_CLOUD_HOLDOUT);
    static_assert(render::ViewFlagHeightFogHoldout == VIEW_FLAG_HEIGHT_FOG_HOLDOUT);
    const uint32 bits[] = {render::SubsurfaceViewDualSpecular,
                           render::SubsurfaceViewScattering,
                           render::ViewFlagPrimitiveAlphaHoldout,
                           render::ViewFlagPropagateAlpha,
                           render::ViewFlagSkyAtmosphereHoldout,
                           render::ViewFlagVolumetricCloudHoldout,
                           render::ViewFlagHeightFogHoldout};
    uint32 all = 0;
    for (const uint32 bit : bits) {
        CHECK((all & bit) == 0u);
        all |= bit;
    }
}

// 합성 blend 선택(46.6절 HO3): 전파가 없으면 Rgb다. 안개는 안개 holdout ∧ view holdout 켬이면
// Holdout이고, 대기는 대기 holdout bit만 보면 Holdout이다(UE host와 같다). blend 값 셋은 UE 값이다.
TEST(AlphaHoldout_EnvironmentAlphaBlend) {
    using render::EnvironmentAlphaBlend;
    const uint32 propagate = render::ViewFlagPropagateAlpha;
    const uint32 primitive = render::ViewFlagPrimitiveAlphaHoldout;
    const uint32 fog = render::ViewFlagHeightFogHoldout;
    const uint32 sky = render::ViewFlagSkyAtmosphereHoldout;
    CHECK(render::HeightFogAlphaBlendFor(fog | primitive) == EnvironmentAlphaBlend::Rgb);
    CHECK(render::HeightFogAlphaBlendFor(propagate) == EnvironmentAlphaBlend::Propagate);
    CHECK(render::HeightFogAlphaBlendFor(propagate | fog) == EnvironmentAlphaBlend::Propagate);
    CHECK(render::HeightFogAlphaBlendFor(propagate | primitive) ==
          EnvironmentAlphaBlend::Propagate);
    CHECK(render::HeightFogAlphaBlendFor(propagate | fog | primitive) ==
          EnvironmentAlphaBlend::Holdout);
    CHECK(render::HeightFogAlphaBlendFor(propagate | sky | primitive) ==
          EnvironmentAlphaBlend::Propagate);
    CHECK(render::SkyAtmosphereAlphaBlendFor(sky | primitive) == EnvironmentAlphaBlend::Rgb);
    CHECK(render::SkyAtmosphereAlphaBlendFor(propagate) == EnvironmentAlphaBlend::Propagate);
    CHECK(render::SkyAtmosphereAlphaBlendFor(propagate | sky) == EnvironmentAlphaBlend::Holdout);
    CHECK(render::SkyAtmosphereAlphaBlendFor(propagate | fog | primitive) ==
          EnvironmentAlphaBlend::Propagate);

    using graphics::BlendFactor;
    const graphics::ColorTargetBlend rgb =
        render::EnvironmentAlphaBlendState(EnvironmentAlphaBlend::Rgb);
    CHECK(rgb.enable && rgb.sourceColor == BlendFactor::One &&
          rgb.destinationColor == BlendFactor::SourceAlpha &&
          rgb.writeMask == (graphics::ColorWriteMask::Red | graphics::ColorWriteMask::Green |
                            graphics::ColorWriteMask::Blue));
    const graphics::ColorTargetBlend propagated =
        render::EnvironmentAlphaBlendState(EnvironmentAlphaBlend::Propagate);
    CHECK(propagated.enable && propagated.sourceColor == BlendFactor::One &&
          propagated.destinationColor == BlendFactor::InverseSourceAlpha &&
          propagated.sourceAlpha == BlendFactor::Zero &&
          propagated.destinationAlpha == BlendFactor::InverseSourceAlpha &&
          propagated.writeMask == graphics::ColorWriteMask::All);
    const graphics::ColorTargetBlend holdout =
        render::EnvironmentAlphaBlendState(EnvironmentAlphaBlend::Holdout);
    CHECK(holdout.enable && holdout.sourceColor == BlendFactor::One &&
          holdout.destinationColor == BlendFactor::InverseSourceAlpha &&
          holdout.sourceAlpha == BlendFactor::One &&
          holdout.destinationAlpha == BlendFactor::InverseSourceAlpha &&
          holdout.writeMask == graphics::ColorWriteMask::All);
}

// 볼륨 구름 합성 blend(44.5f절 VC6i): 색은 늘 One·SrcAlpha, 전파면 RGBA·알파 Zero·SrcAlpha, 아니면
// (holdout bit만 있어도) RGB만·알파 Zero·One이다.
TEST(AlphaHoldout_VolumetricCloudComposeBlend) {
    using graphics::BlendFactor;
    const graphics::ColorWriteMask rgbMask = graphics::ColorWriteMask::Red |
                                             graphics::ColorWriteMask::Green |
                                             graphics::ColorWriteMask::Blue;
    const uint32 holdoutFlags =
        render::ViewFlagVolumetricCloudHoldout | render::ViewFlagPrimitiveAlphaHoldout;
    const uint32 rgbFlags[] = {0u, holdoutFlags};
    for (const uint32 flags : rgbFlags) {
        const graphics::ColorTargetBlend rgb = render::VolumetricCloudComposeBlendFor(flags);
        CHECK(rgb.enable && rgb.sourceColor == BlendFactor::One &&
              rgb.destinationColor == BlendFactor::SourceAlpha &&
              rgb.sourceAlpha == BlendFactor::Zero && rgb.destinationAlpha == BlendFactor::One &&
              rgb.writeMask == rgbMask);
    }

    const uint32 propagateFlags[] = {render::ViewFlagPropagateAlpha,
                                     render::ViewFlagPropagateAlpha | holdoutFlags};
    for (const uint32 flags : propagateFlags) {
        const graphics::ColorTargetBlend rgba = render::VolumetricCloudComposeBlendFor(flags);
        CHECK(rgba.enable && rgba.sourceColor == BlendFactor::One &&
              rgba.destinationColor == BlendFactor::SourceAlpha &&
              rgba.sourceAlpha == BlendFactor::Zero &&
              rgba.destinationAlpha == BlendFactor::SourceAlpha &&
              rgba.writeMask == graphics::ColorWriteMask::All);
    }

    const render::VolumetricCloudPassInputs inputs;
    CHECK(inputs.viewFlags == 0u);
}

// 볼륨 구름 holdout 덮개 누적(44.5g절 VC8e2 — UE bAccumulateAlphaHoldOut): Mode 3 ∧ view holdout 켬
// ∧ 환경 holdout bit 하나라도다. 덮개 합성 blend는 알파만 One·One 더하기다.
TEST(AlphaHoldout_VolumetricCloudAccumulatesHoldout) {
    const uint32 view = render::ViewFlagPrimitiveAlphaHoldout | render::ViewFlagPropagateAlpha;
    const uint32 environments[] = {render::ViewFlagSkyAtmosphereHoldout,
                                   render::ViewFlagVolumetricCloudHoldout,
                                   render::ViewFlagHeightFogHoldout};
    for (const uint32 environment : environments) {
        CHECK(render::VolumetricCloudAccumulatesHoldout(3, view | environment));
        for (uint32 mode = 0; mode < 3; ++mode) {
            CHECK(!render::VolumetricCloudAccumulatesHoldout(mode, view | environment));
        }

        // view holdout이 꺼지면(전파만) 누적하지 않는다.
        CHECK(!render::VolumetricCloudAccumulatesHoldout(
            3, render::ViewFlagPropagateAlpha | environment));
    }

    CHECK(!render::VolumetricCloudAccumulatesHoldout(3, view));
    CHECK(!render::VolumetricCloudAccumulatesHoldout(3, 0u));

    using graphics::BlendFactor;
    const graphics::ColorTargetBlend blend = render::VolumetricCloudHoldoutComposeBlend();
    CHECK(blend.enable && blend.sourceColor == BlendFactor::One &&
          blend.destinationColor == BlendFactor::One && blend.sourceAlpha == BlendFactor::One &&
          blend.destinationAlpha == BlendFactor::One &&
          blend.colorOperation == graphics::BlendOperation::Add &&
          blend.alphaOperation == graphics::BlendOperation::Add &&
          blend.writeMask == graphics::ColorWriteMask::Alpha);
}

// Renderer가 전파 표지와 환경 holdout 표지를 싣는다(46.6절 HO3): 장면 안개·대기가 holdout이면
// 허용 view만 두 bit를 받고, 전파 표지는 전파 view만이다. 허용 끈 view는 환경 bit가 없다.
TEST(AlphaHoldout_RendererSetsEnvironmentFlags) {
    constexpr uint32 ViewCount = 3;
    render::ViewDesc views[ViewCount];
    for (uint32 index = 0; index < ViewCount; ++index) {
        views[index].id = render::ViewId{SlotHandle{index, 1}};
        views[index].renderSize = IntVec2(64, 64);
        views[index].bufferSize = IntVec2(64, 64);
        views[index].post.propagateAlpha = true;
    }

    views[1].allowPrimitiveAlphaHoldout = false;
    views[2].post.propagateAlpha = false;
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, {&scheduler, FrameSlots});
    renderer_test::TestMaterialContext context;
    renderer.SetMaterialContext(&context.context);
    render::RendererFramePacket packet;
    packet.scene = render::RenderSceneId{4, 1, 0};
    packet.views = views;
    packet.changes.fogChanged = true;
    packet.changes.fog.present = true;
    packet.changes.fog.holdout = true;
    packet.changes.skyAtmosphereChanged = true;
    packet.changes.skyAtmosphere.present = true;
    packet.changes.skyAtmosphere.holdout = true;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    REQUIRE(renderer.Views().Size() == ViewCount);
    const uint32 environment =
        render::ViewFlagHeightFogHoldout | render::ViewFlagSkyAtmosphereHoldout;
    const auto flags = [&](uint32 index) noexcept {
        return renderer.Views()[index].constants.viewFlags;
    };
    CHECK((flags(0) & environment) == environment);
    CHECK((flags(0) & render::ViewFlagVolumetricCloudHoldout) == 0u);
    CHECK((flags(0) & render::ViewFlagPropagateAlpha) != 0u);
    CHECK((flags(1) & environment) == 0u);
    CHECK((flags(1) & render::ViewFlagPropagateAlpha) != 0u);
    CHECK((flags(2) & environment) == environment);
    CHECK((flags(2) & render::ViewFlagPropagateAlpha) == 0u);
}

// 시험: 굴절 적용 쓰기 mask(46.8절 HO5 — holdout view는 RGB로 alpha를 보존)와 TAA 뒤 합성 상수
// 크기(alpha 통과 칸 — 48 byte)다. 입력 기본값은 보존·통과 끔이다.
TEST(AlphaHoldout_ConsumersPreserveAlpha) {
    using graphics::ColorWriteMask;
    static_assert(render::DistortionApplyWriteMask(false) == ColorWriteMask::All);
    static_assert(render::DistortionApplyWriteMask(true) ==
                  (ColorWriteMask::Red | ColorWriteMask::Green | ColorWriteMask::Blue));
    static_assert(sizeof(render::PostTranslucencyComposeConstants) == 48);
    CHECK((render::DistortionApplyWriteMask(true) & ColorWriteMask::Alpha) ==
          ColorWriteMask::None);
    CHECK((render::DistortionApplyWriteMask(false) & ColorWriteMask::Alpha) ==
          ColorWriteMask::Alpha);
    const render::DistortionApplyInputs inputs;
    CHECK(!inputs.preserveAlpha);
    const render::TranslucencyComposeInputs compose;
    CHECK(!compose.passthroughAlpha);
}

} // namespace alpha_holdout_tests_file

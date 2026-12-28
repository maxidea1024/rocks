#include <Graphics/DeviceTypes.h>
#include <Graphics/PipelineState.h>
#include <RenderData/MaterialEnums.h>
#include <Renderer/DeferredLightingGpu.h>
#include <Renderer/RendererGpu.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <TestSupport/Test.h>

// GBuffer D 그리기 규칙 시험이다(Docs/Design/Renderer 32.3절 RS9a1): 거부 원인(형식에 GBuffer pass
// 없음 → 타깃별 mask 없음 → D 없는 pass의 D PS 순서)과 base pass 파이프라인 색 타깃(수·형식·D 쓰기
// mask)이다. self-test 장치는 모두 independentBlend가 있어 그 거부는 여기서만 실행된다.
using namespace rocks;

namespace gbuffer_draw_rules_tests_file {

// 원인은 앞선 것 하나다: GBuffer pass가 없으면 다른 조건과 무관하게 NoPass, D를 쓰지 않는 PS는 늘
// 그린다(D 유무·장치 기능 무관), D를 쓰는 PS는 타깃별 mask가 없으면 NoIndependentBlend, D 없는
// pass면 MissingTarget이다.
TEST(RendererGBuffer_DrawFailureCauses) {
    for (uint32 bits = 0; bits < 8; ++bits) {
        const bool writesD = (bits & 1u) != 0;
        const bool passHasD = (bits & 2u) != 0;
        const bool independentBlend = (bits & 4u) != 0;
        CHECK(render::GBufferDrawFailureOf(true, writesD, passHasD, independentBlend) ==
              render::GBufferDrawFailureNoPass);
        const uint8 failure =
            render::GBufferDrawFailureOf(false, writesD, passHasD, independentBlend);
        const uint8 expected = !writesD            ? uint8{0}
                               : !independentBlend ? render::GBufferDrawFailureNoIndependentBlend
                               : !passHasD         ? render::GBufferDrawFailureMissingTarget
                                                   : uint8{0};
        CHECK(failure == expected);
    }

    // 원인 bit는 서로 겹치지 않는다(원인마다 Error 한 번 — MaterialGpu::gbufferFailuresReported).
    CHECK((render::GBufferDrawFailureNoPass & render::GBufferDrawFailureNoIndependentBlend) == 0);
    CHECK((render::GBufferDrawFailureNoPass & render::GBufferDrawFailureMissingTarget) == 0);
    CHECK((render::GBufferDrawFailureNoIndependentBlend &
           render::GBufferDrawFailureMissingTarget) == 0);
}

// Forward+는 장면 색 하나, Deferred는 넷(A·B·C), D가 붙으면 다섯이고 D 쓰기 mask는 PS가 D를 쓸
// 때만 켜진다. 같은 pass의 D 쓰는 PS·안 쓰는 PS 파이프라인은 mask로만 갈린다.
// ClearCoat 아래 법선 설정 불일치(32.4절 RS9a2): ClearCoat를 내는 머티리얼만 traits 값과 렌더러
// 값을 비교한다(다른 모델은 설정을 읽지 않는다 — traits 값은 늘 false).
TEST(RendererGBuffer_ClearCoatBottomNormalMismatch) {
    material::MaterialShaderTraitsFixed traits;
    const uint32 clearCoat = 1u << static_cast<uint32>(ShadingModel::ClearCoat);
    const uint32 defaultLit = 1u << static_cast<uint32>(ShadingModel::DefaultLit);
    for (uint32 combination = 0; combination < 8; ++combination) {
        const bool hasClearCoat = (combination & 1u) != 0;
        const bool compiled = (combination & 2u) != 0;
        const bool renderer = (combination & 4u) != 0;
        traits.shadingModels = hasClearCoat ? clearCoat | defaultLit : defaultLit;
        traits.clearCoatBottomNormal = compiled;
        CHECK(render::ClearCoatBottomNormalMismatch(traits, renderer) ==
              (hasClearCoat && compiled != renderer));
    }
}

// Eye 홍채 법선 설정 불일치(32.10.4절 RS9b5b): Eye를 내는 머티리얼만 비교한다.
TEST(RendererGBuffer_IrisNormalMismatch) {
    material::MaterialShaderTraitsFixed traits;
    const uint32 eye = 1u << static_cast<uint32>(ShadingModel::Eye);
    const uint32 defaultLit = 1u << static_cast<uint32>(ShadingModel::DefaultLit);
    for (uint32 combination = 0; combination < 8; ++combination) {
        const bool hasEye = (combination & 1u) != 0;
        const bool compiled = (combination & 2u) != 0;
        const bool renderer = (combination & 4u) != 0;
        traits.shadingModels = hasEye ? eye | defaultLit : defaultLit;
        traits.irisNormal = compiled;
        CHECK(render::IrisNormalMismatch(traits, renderer) == (hasEye && compiled != renderer));
    }
}

// Forward+ screen-space 반사 설정 불일치(34.2절 RS10d): 설정을 읽은 머티리얼(None 아님)만 비교한다.
TEST(RendererGBuffer_ForwardScreenSpaceReflectionsMismatch) {
    using material::ForwardScreenSpaceReflectionUse;
    material::MaterialShaderTraitsFixed traits;
    const ForwardScreenSpaceReflectionUse uses[] = {ForwardScreenSpaceReflectionUse::None,
                                                    ForwardScreenSpaceReflectionUse::Off,
                                                    ForwardScreenSpaceReflectionUse::On};
    for (const ForwardScreenSpaceReflectionUse use : uses) {
        for (uint32 renderer = 0; renderer < 2; ++renderer) {
            traits.forwardScreenSpaceReflections = use;
            const bool expected = use != ForwardScreenSpaceReflectionUse::None &&
                                  (use == ForwardScreenSpaceReflectionUse::On) != (renderer == 1);
            CHECK(render::ForwardScreenSpaceReflectionsMismatch(traits, renderer == 1) == expected);
        }
    }
}

TEST(RendererGBuffer_BasePassColorTargets) {
    constexpr render::GBufferOptionalTargets CustomData{true, false};
    graphics::PipelineDesc forward;
    render::SetBasePassColorTargets(forward, false, {}, {});
    CHECK(forward.colorTargetCount == 1);
    CHECK(forward.colorFormats[0] == render::RendererSceneColorFormat);

    graphics::PipelineDesc deferred;
    render::SetBasePassColorTargets(deferred, true, {}, CustomData);
    CHECK(deferred.colorTargetCount == 4);
    CHECK(deferred.colorFormats[0] == render::RendererSceneColorFormat);
    CHECK(deferred.colorFormats[1] == render::RendererGBufferAFormat);
    CHECK(deferred.colorFormats[2] == render::RendererGBufferBFormat);
    CHECK(deferred.colorFormats[3] == render::RendererGBufferCFormat);
    CHECK(deferred.blend[render::RendererGBufferDTarget].writeMask ==
          graphics::ColorWriteMask::All);

    graphics::PipelineDesc writes;
    render::SetBasePassColorTargets(writes, true, CustomData, CustomData);
    CHECK(writes.colorTargetCount == render::GBufferPassTargetsWithCustomData);
    CHECK(writes.colorFormats[render::RendererGBufferDTarget] == render::RendererGBufferDFormat);
    CHECK(writes.blend[render::RendererGBufferDTarget].writeMask == graphics::ColorWriteMask::All);

    graphics::PipelineDesc keeps;
    render::SetBasePassColorTargets(keeps, true, CustomData, {});
    CHECK(keeps.colorTargetCount == render::GBufferPassTargetsWithCustomData);
    CHECK(keeps.colorFormats[render::RendererGBufferDTarget] == render::RendererGBufferDFormat);
    CHECK(keeps.blend[render::RendererGBufferDTarget].writeMask == graphics::ColorWriteMask::None);
    for (uint32 target = 0; target < render::RendererGBufferDTarget; ++target) {
        CHECK(keeps.colorFormats[target] == writes.colorFormats[target]);
        CHECK(keeps.blend[target].writeMask == writes.blend[target].writeMask);
    }
}

// 구운 그림자 mask(E)가 붙은 pass다(30.6.7절 RS7e2b): 번호는 D = 4, E = 5로 고정이고, 둘의 쓰기
// mask는 따로 정한다.
TEST(RendererGBuffer_StaticShadowTarget) {
    constexpr render::GBufferOptionalTargets Attached{true, true};
    constexpr bool Choices[] = {false, true};
    for (const bool writesD : Choices) {
        for (const bool writesE : Choices) {
            graphics::PipelineDesc state;
            render::SetBasePassColorTargets(state, true, Attached,
                                            render::GBufferOptionalTargets{writesD, writesE});
            CHECK(state.colorTargetCount == render::GBufferPassTargetsWithStaticShadow);
            CHECK(state.colorFormats[render::RendererGBufferDTarget] ==
                  render::RendererGBufferDFormat);
            CHECK(state.colorFormats[render::RendererGBufferETarget] ==
                  render::RendererGBufferDFormat);
            CHECK(state.blend[render::RendererGBufferDTarget].writeMask ==
                  (writesD ? graphics::ColorWriteMask::All : graphics::ColorWriteMask::None));
            CHECK(state.blend[render::RendererGBufferETarget].writeMask ==
                  (writesE ? graphics::ColorWriteMask::All : graphics::ColorWriteMask::None));
        }
    }
}

// DefaultLit 전용 Deferred 조명 PS 선택(43.5b절 BW2)이다: mask가 비지 않고 DefaultLit·Unlit 비트만
// 있으며 GBuffer D가 없을 때만 참이다.
TEST(RendererGBuffer_DefaultLitLightingSelection) {
    const auto bit = [](ShadingModel model) noexcept { return 1u << static_cast<uint32>(model); };
    const uint32 defaultLit = bit(ShadingModel::DefaultLit);
    const uint32 unlit = bit(ShadingModel::Unlit);
    CHECK(!render::DeferredLightingUsesDefaultLitPixel(0u, false));
    CHECK(render::DeferredLightingUsesDefaultLitPixel(defaultLit, false));
    CHECK(render::DeferredLightingUsesDefaultLitPixel(defaultLit | unlit, false));
    // Unlit만이어도 조명 pass는 모든 픽셀을 거른다 — 전용 PS로 충분하다.
    CHECK(render::DeferredLightingUsesDefaultLitPixel(unlit, false));
    CHECK(!render::DeferredLightingUsesDefaultLitPixel(defaultLit | bit(ShadingModel::Subsurface),
                                                       false));
    CHECK(!render::DeferredLightingUsesDefaultLitPixel(defaultLit | bit(ShadingModel::ClearCoat),
                                                       false));
    CHECK(!render::DeferredLightingUsesDefaultLitPixel(defaultLit, true));
}

} // namespace gbuffer_draw_rules_tests_file

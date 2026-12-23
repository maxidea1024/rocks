#include <Renderer/TranslucencyComposition.h>
#include <TestSupport/Test.h>

// RS5c3 반투명 묶음·합성 자리 판정 시험이다(Docs/Design/Renderer 28.4.2절 — UE
// ShouldDrawInTranslucentBasePass·RenderTranslucency·PostProcessing).
using namespace rocks;

namespace translucency_composition_tests_file {

// 분리가 허용되면 머티리얼 pass가 묶음을 정하고(BeforeDOF → Standard), 허용이 아니면 모두
// Standard(UE AllTranslucency)다.
TEST(TranslucencyComposition_BucketFollowsPass) {
    using material::TranslucencyPass;
    using render::TranslucencyBucket;
    CHECK(render::TranslucencyBucketOf(TranslucencyPass::BeforeDepthOfField, true) ==
          TranslucencyBucket::Standard);
    CHECK(render::TranslucencyBucketOf(TranslucencyPass::AfterDepthOfField, true) ==
          TranslucencyBucket::AfterDepthOfField);
    CHECK(render::TranslucencyBucketOf(TranslucencyPass::AfterMotionBlur, true) ==
          TranslucencyBucket::AfterMotionBlur);
    CHECK(render::TranslucencyBucketOf(TranslucencyPass::BeforeDepthOfField, false) ==
          TranslucencyBucket::Standard);
    CHECK(render::TranslucencyBucketOf(TranslucencyPass::AfterDepthOfField, false) ==
          TranslucencyBucket::Standard);
    CHECK(render::TranslucencyBucketOf(TranslucencyPass::AfterMotionBlur, false) ==
          TranslucencyBucket::Standard);
}

// 초점보다 충분히 먼 AfterDOF 반투명은 DOF 앞(Standard)에 그린다(51.5.9절 PP2d — UE
// r.Translucency.AutoBeforeDOF).
TEST(TranslucencyComposition_AutoBeforeDepthOfField) {
    using material::TranslucencyPass;
    using render::TranslucencyBucket;
    CHECK(render::TranslucencyDepthOfFieldBoundary(true, 200.0f, 0.5f) == 400.0f);
    CHECK(render::TranslucencyDepthOfFieldBoundary(true, 200.0f, 0.0f) == 200.0f);
    // 비율은 0.99에서 멈춘다.
    const float farthest = render::TranslucencyDepthOfFieldBoundary(true, 200.0f, 5.0f);
    CHECK(farthest > 19999.0f && farthest < 20001.0f);
    CHECK(render::TranslucencyDepthOfFieldBoundary(true, 200.0f, -1.0f) == 0.0f);
    CHECK(render::TranslucencyDepthOfFieldBoundary(false, 200.0f, 0.5f) == 0.0f);

    const auto bucketOf = [](TranslucencyPass pass, float distance, float boundary) noexcept {
        return render::TranslucencyBucketOf(pass, true, distance, boundary);
    };
    CHECK(bucketOf(TranslucencyPass::AfterDepthOfField, 401.0f, 400.0f) ==
          TranslucencyBucket::Standard);
    CHECK(bucketOf(TranslucencyPass::AfterDepthOfField, 400.0f, 400.0f) ==
          TranslucencyBucket::AfterDepthOfField);
    CHECK(bucketOf(TranslucencyPass::AfterDepthOfField, 1000.0f, 0.0f) ==
          TranslucencyBucket::AfterDepthOfField);
    CHECK(bucketOf(TranslucencyPass::AfterMotionBlur, 1000.0f, 400.0f) ==
          TranslucencyBucket::AfterMotionBlur);
    CHECK(bucketOf(TranslucencyPass::BeforeDepthOfField, 100.0f, 400.0f) ==
          TranslucencyBucket::Standard);
}

// AfterMotionBlur는 1표본이고 TAA나 motion blur가 있는 view만 후처리에서 합성한다.
TEST(TranslucencyComposition_AfterMotionBlurPlacement) {
    using render::AntiAliasingMethod;
    CHECK(render::AfterMotionBlurComposedInPost(1, AntiAliasingMethod::TemporalAA, false));
    CHECK(render::AfterMotionBlurComposedInPost(1, AntiAliasingMethod::TemporalAA, true));
    CHECK(render::AfterMotionBlurComposedInPost(1, AntiAliasingMethod::None, true));
    CHECK(render::AfterMotionBlurComposedInPost(1, AntiAliasingMethod::Fxaa, true));
    CHECK(!render::AfterMotionBlurComposedInPost(1, AntiAliasingMethod::None, false));
    CHECK(!render::AfterMotionBlurComposedInPost(1, AntiAliasingMethod::Fxaa, false));
    CHECK(!render::AfterMotionBlurComposedInPost(2, AntiAliasingMethod::TemporalAA, true));
    CHECK(!render::AfterMotionBlurComposedInPost(4, AntiAliasingMethod::TemporalAA, false));
}

// ThinTranslucent 블렌드(Renderer 32.12절 RS9d2 — UE
// IsDualBlendingEnabled·GetTranslucentBlendState): ThinTranslucent 모델이 있을 때만 형식 사실로
// dual·회색이 갈리고, dual 블렌드는 pass 자리마다 UE 표와 같으며, Modulate 투과 pass는 Modulate
// 블렌드와 dual만 그린다.
TEST(TranslucencyComposition_ThinTranslucentBlend) {
    using graphics::BlendFactor;
    using render::ThinTranslucentBlend;
    using render::TranslucentBlendPass;
    const uint32 thin = 1u << static_cast<uint32>(ShadingModel::ThinTranslucent);
    const uint32 lit = 1u << static_cast<uint32>(ShadingModel::DefaultLit);
    CHECK(render::ThinTranslucentBlendOf(thin, true) == ThinTranslucentBlend::DualSource);
    CHECK(render::ThinTranslucentBlendOf(thin, false) == ThinTranslucentBlend::GreyTransmittance);
    CHECK(render::ThinTranslucentBlendOf(lit, true) == ThinTranslucentBlend::None);

    const struct {
        TranslucentBlendPass pass;
        BlendFactor sourceColor;
        BlendFactor sourceAlpha;
        BlendFactor destinationAlpha;
    } dual[] = {
        {TranslucentBlendPass::Standard, BlendFactor::One, BlendFactor::One,
         BlendFactor::Source1Alpha},
        {TranslucentBlendPass::Separated, BlendFactor::One, BlendFactor::Zero, BlendFactor::One},
        {TranslucentBlendPass::Modulate, BlendFactor::Zero, BlendFactor::Zero, BlendFactor::One}};
    for (const auto& entry : dual) {
        const graphics::ColorTargetBlend blend = render::TranslucentBlendFor(
            BlendMode::Translucent, ThinTranslucentBlend::DualSource, entry.pass);
        CHECK(blend.enable && blend.sourceColor == entry.sourceColor &&
              blend.destinationColor == BlendFactor::Source1Color &&
              blend.sourceAlpha == entry.sourceAlpha &&
              blend.destinationAlpha == entry.destinationAlpha &&
              blend.writeMask == graphics::ColorWriteMask::All);
    }

    // 회색 투과는 premultiplied다(pass와 무관).
    const graphics::ColorTargetBlend grey =
        render::TranslucentBlendFor(BlendMode::Translucent, ThinTranslucentBlend::GreyTransmittance,
                                    TranslucentBlendPass::Standard);
    CHECK(grey.sourceColor == BlendFactor::One &&
          grey.destinationColor == BlendFactor::InverseSourceAlpha &&
          grey.sourceAlpha == BlendFactor::Zero &&
          grey.destinationAlpha == BlendFactor::InverseSourceAlpha);
    // 블렌드 모드 갈래(ThinTranslucent 아님)는 pass와 무관하다.
    const graphics::ColorTargetBlend modulate = render::TranslucentBlendFor(
        BlendMode::Modulate, ThinTranslucentBlend::None, TranslucentBlendPass::Separated);
    CHECK(modulate.sourceColor == BlendFactor::DestinationColor &&
          modulate.destinationColor == BlendFactor::Zero &&
          modulate.destinationAlpha == BlendFactor::One);
    const graphics::ColorTargetBlend translucent = render::TranslucentBlendFor(
        BlendMode::Translucent, ThinTranslucentBlend::None, TranslucentBlendPass::Modulate);
    CHECK(translucent.sourceColor == BlendFactor::SourceAlpha &&
          translucent.destinationColor == BlendFactor::InverseSourceAlpha);

    CHECK(render::DrawsInTranslucentModulatePass(BlendMode::Modulate, ThinTranslucentBlend::None));
    CHECK(render::DrawsInTranslucentModulatePass(BlendMode::Translucent,
                                                 ThinTranslucentBlend::DualSource));
    CHECK(!render::DrawsInTranslucentModulatePass(BlendMode::Translucent,
                                                  ThinTranslucentBlend::GreyTransmittance));
    CHECK(!render::DrawsInTranslucentModulatePass(BlendMode::Translucent,
                                                  ThinTranslucentBlend::None));
}

} // namespace translucency_composition_tests_file

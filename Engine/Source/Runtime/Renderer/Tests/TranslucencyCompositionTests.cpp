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

// AfterMotionBlur는 1표본 TAA view만 후처리 TAA 뒤에서 합성한다.
TEST(TranslucencyComposition_AfterMotionBlurPlacement) {
    using render::AntiAliasingMethod;
    CHECK(render::AfterMotionBlurComposedInPost(1, AntiAliasingMethod::TemporalAA));
    CHECK(!render::AfterMotionBlurComposedInPost(1, AntiAliasingMethod::None));
    CHECK(!render::AfterMotionBlurComposedInPost(1, AntiAliasingMethod::Fxaa));
    CHECK(!render::AfterMotionBlurComposedInPost(2, AntiAliasingMethod::TemporalAA));
    CHECK(!render::AfterMotionBlurComposedInPost(4, AntiAliasingMethod::TemporalAA));
}

} // namespace translucency_composition_tests_file

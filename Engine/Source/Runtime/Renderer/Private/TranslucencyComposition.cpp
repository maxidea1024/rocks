#include <Renderer/TranslucencyComposition.h>

namespace rocks::render {

TranslucencyBucket TranslucencyBucketOf(material::TranslucencyPass pass,
                                        bool separateAllowed) noexcept {
    if (!separateAllowed) {
        return TranslucencyBucket::Standard;
    }

    switch (pass) {
    case material::TranslucencyPass::AfterDepthOfField:
        return TranslucencyBucket::AfterDepthOfField;
    case material::TranslucencyPass::AfterMotionBlur:
        return TranslucencyBucket::AfterMotionBlur;
    case material::TranslucencyPass::BeforeDepthOfField:
        break;
    }

    return TranslucencyBucket::Standard;
}

bool AfterMotionBlurComposedInPost(uint32 sampleCount, AntiAliasingMethod antiAliasing) noexcept {
    return sampleCount == 1 && antiAliasing == AntiAliasingMethod::TemporalAA;
}

} // namespace rocks::render

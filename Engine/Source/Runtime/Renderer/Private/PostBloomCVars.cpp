#include "PostBloomCVars.h"

#include <Config/CVar.h>
#include <Renderer/PostConvolutionBloom.h>
#include <Renderer/RendererSettings.h>

// convolution bloom 설정이다(Docs/Design/Renderer 51.8.11절 PP5c — UE r.Bloom.ScreenPercentage·
// r.Bloom.CacheKernel). 범위 밖 대입은 거부한다.
namespace rocks::render {

namespace post_bloom_cvars_detail {

constexpr ViewBloomSettings Defaults;

constinit CVar<float> ScreenPercentageVar =
    cvar::Var("render.bloom.screen_percentage", Defaults.screenPercentage)
        .Help("Resolution of the convolution bloom in percent of the render resolution (UE "
              "r.Bloom.ScreenPercentage).")
        .Range(MinBloomScreenPercentage, MaxBloomScreenPercentage);

constinit CVar<int32> CacheKernelVar =
    cvar::Var("render.bloom.cache_kernel", 1)
        .Help("Keep the transformed convolution bloom kernel between frames (UE "
              "r.Bloom.CacheKernel).")
        .Range(0, 1);

} // namespace post_bloom_cvars_detail

Result<void> RegisterBloomCVars(config::ConfigContext& context) noexcept {
    namespace cvars = post_bloom_cvars_detail;
    return context.Register(cvars::ScreenPercentageVar, cvars::CacheKernelVar);
}

void FillViewBloomSettings(ViewBloomSettings& out) noexcept {
    namespace cvars = post_bloom_cvars_detail;
    out.screenPercentage = cvars::ScreenPercentageVar.Get();
    out.cacheKernel = cvars::CacheKernelVar.Get() != 0;
}

} // namespace rocks::render

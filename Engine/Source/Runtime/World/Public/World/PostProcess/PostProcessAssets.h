#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/SoftObjectRef.h>
#include <World/PostProcess/WeightedBlendable.h>

namespace rocks {

// 후처리 설정 가운데 에셋을 가리키는 값이다(UE FPostProcessSettings의 텍스처·커브 —
// Docs/Design/Renderer 51.9.3절). 에셋 참조는 복사할 수 없어 PostProcessSettings와 나눈다. 뜻은
// 같다: override가 켜진 값만 아래 층을 덮는다. 켠 채 비우면 아래 층의 텍스처·커브를 없앤다.
//
// 텍스처는 2D 텍스처(ambientCubemap만 cube 텍스처), 커브는 FloatCurveAsset, weightedBlendables는
// PostProcess 영역 머티리얼이다. 종류가 다르면 쓰지 않고 경고한다(WorldIntegration
// PostProcessAssetCache).
//
// 사용 예:
//   PostProcessAssets assets(allocator);
//   assets.overrideColorGradingLut = true;
//   assets.colorGradingLut.asset = sunsetLut;
//   (void)postProcess.SetAssets(assets);
ROCKS_STRUCT()
struct ROCKS_WORLD_API PostProcessAssets {
    ROCKS_GENERATED_BODY()

    explicit PostProcessAssets(Allocator& allocator) noexcept
        : colorGradingLut(allocator), bloomConvolutionTexture(allocator), bloomDirtMask(allocator),
          autoExposureMeterMask(allocator), autoExposureBiasCurve(allocator),
          localExposureHighlightContrastCurve(allocator),
          localExposureShadowContrastCurve(allocator), lensFlareBokehShape(allocator),
          vignetteTexture(allocator), filmGrainTexture(allocator), ambientCubemap(allocator),
          weightedBlendables(allocator) {
    }

    // other를 복사한다. 실패(OutOfMemory)하면 값은 그대로다.
    Result<void> TryCopyFrom(const PostProcessAssets& other) noexcept;

    // 참조가 규칙에 맞고 숫자가 범위 안인지다.
    bool IsValid() const noexcept;

    // 범위를 벗어난 숫자를 가까운 끝으로 옮긴다. 바뀌었으면 참이다(편집한 값을 맞출 때 쓴다).
    bool ClampValues() noexcept;

    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideColorGradingLut = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Misc", EnableIf = "overrideColorGradingLut",
                   DisplayName = "Color Grading LUT",
                   Help = "Unwrapped lookup texture, 256 by 16 texels. Must not be sRGB.")
    SoftObjectRef<Object> colorGradingLut;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideColorGradingIntensity = false;
    ROCKS_PROPERTY(Edit, Category = "Color Grading|Misc",
                   EnableIf = "overrideColorGradingIntensity", Min = 0, Max = 1,
                   DisplayName = "Color Grading LUT Intensity")
    float colorGradingIntensity = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideBloomConvolutionTexture = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Bloom|Convolution",
                   EnableIf = "overrideBloomConvolutionTexture", DisplayName = "Kernel",
                   Help = "Shape of a bright point. Empty uses the built-in shape.")
    SoftObjectRef<Object> bloomConvolutionTexture;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideBloomDirtMask = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Dirt Mask", EnableIf = "overrideBloomDirtMask",
                   DisplayName = "Dirt Mask Texture",
                   Help = "Dirt on the lens that shows where the bloom is bright.")
    SoftObjectRef<Object> bloomDirtMask;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAutoExposureMeterMask = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Exposure", EnableIf = "overrideAutoExposureMeterMask",
                   DisplayName = "Exposure Metering Mask",
                   Help = "Bright areas of the mask weigh more when metering.")
    SoftObjectRef<Object> autoExposureMeterMask;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAutoExposureBiasCurve = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Exposure", EnableIf = "overrideAutoExposureBiasCurve",
                   DisplayName = "Exposure Compensation Curve",
                   Help = "Exposure offset in stops for each average scene brightness in EV100.")
    SoftObjectRef<Object> autoExposureBiasCurve;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideLocalExposureHighlightContrastCurve = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Local Exposure",
                   EnableIf = "overrideLocalExposureHighlightContrastCurve",
                   DisplayName = "Highlight Contrast Curve",
                   Help = "Scales the highlight contrast by the average scene brightness in EV100.")
    SoftObjectRef<Object> localExposureHighlightContrastCurve;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideLocalExposureShadowContrastCurve = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Local Exposure",
                   EnableIf = "overrideLocalExposureShadowContrastCurve",
                   DisplayName = "Shadow Contrast Curve",
                   Help = "Scales the shadow contrast by the average scene brightness in EV100.")
    SoftObjectRef<Object> localExposureShadowContrastCurve;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideLensFlareBokehShape = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Lens Flares", EnableIf = "overrideLensFlareBokehShape",
                   DisplayName = "Bokeh Shape", Help = "Empty uses the built-in circle.")
    SoftObjectRef<Object> lensFlareBokehShape;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle) bool overrideVignetteTexture = false;
    ROCKS_PROPERTY(Edit, Category = "Lens|Image Effects", EnableIf = "overrideVignetteTexture",
                   Advanced, DisplayName = "Vignette Texture",
                   Help = "Used when the vignette type is Texture.")
    SoftObjectRef<Object> vignetteTexture;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideFilmGrainTexture = false;
    ROCKS_PROPERTY(Edit, Category = "Film Grain", EnableIf = "overrideFilmGrainTexture",
                   Help = "Tileable grain. Empty uses the built-in grain.")
    SoftObjectRef<Object> filmGrainTexture;
    ROCKS_PROPERTY(
        Edit, Category = "Rendering Features|Ambient Cubemap", DisplayName = "Cubemap Texture",
        Help = "Cube texture that lights the scene from every side. Used when Intensity is on.")
    SoftObjectRef<Object> ambientCubemap;
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAmbientCubemapTint = false;
    ROCKS_PROPERTY(Edit, Category = "Rendering Features|Ambient Cubemap",
                   EnableIf = "overrideAmbientCubemapTint", NoAlpha, DisplayName = "Tint")
    LinearColor ambientCubemapTint = LinearColor::White();
    ROCKS_PROPERTY(Edit, Category = "Overrides", InlineToggle)
    bool overrideAmbientCubemapIntensity = false;
    ROCKS_PROPERTY(Edit, Category = "Rendering Features|Ambient Cubemap",
                   EnableIf = "overrideAmbientCubemapIntensity", Min = 0, SliderMax = 4,
                   DisplayName = "Intensity")
    float ambientCubemapIntensity = 1.0f;
    // 아래 층의 것을 덮지 않고 더한다(51.9.7절).
    ROCKS_PROPERTY(Edit, Category = "Rendering Features", DisplayName = "Post Process Materials",
                   Help = "Materials drawn over the whole view. Instances of one base material are "
                          "blended into a single draw.")
    Array<WeightedBlendable> weightedBlendables;

    friend bool operator==(const PostProcessAssets&, const PostProcessAssets&) noexcept = default;
};

} // namespace rocks

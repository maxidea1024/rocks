#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/UiMaterialShaders.h>
#include <ShaderCore/ShaderType.h>

// UiRender가 등록하는 엔진 셰이더 타입이다(Docs/Design/UiToolkit 9.1절 UW1a, 엔진 셰이더 A19).
// 원문은 Engine/Shaders/Private/Ui에 있다. 공개 헤더에는 이름·해시와 텍스처 이름만 두고 desc는
// cpp에 둔다(ShaderSystem 12.2.1절 SSD2 — RenderBase EngineShaderTypes와 같다). 엔진 호스트는
// UiRender 모듈 수명 객체가 호스트 등록부에 넣고, 등록부를 직접 만드는 호스트(UiDemo·시험)는
// UiShaderTypes()를 RenderBase EngineShaderTypes()와 함께 등록한다.
//
// 사용 예:
//   auto pipeline = ui::CreateUiPipeline(device, shaders, ui::UiSolidVertexType,
//                                        ui::UiSolidPixelType, desc);
namespace rocks::ui {

// UiElements.rsf: 단색·텍스처·mask·보관 표면 합성·알파 마스크.
ROCKS_SHADER_TYPE_NAME(UiSolidVertexType, "UiSolidVertex");
ROCKS_SHADER_TYPE_NAME(UiSolidPixelType, "UiSolidPixel");
ROCKS_SHADER_TYPE_NAME(UiImageVertexType, "UiImageVertex");
ROCKS_SHADER_TYPE_NAME(UiImagePixelType, "UiImagePixel");
ROCKS_SHADER_TYPE_NAME(UiMaskPixelType, "UiMaskPixel");
ROCKS_SHADER_TYPE_NAME(UiRetainedPixelType, "UiRetainedPixel");
// 알파 마스크(모양 그림자 — Docs/Design/UiToolkit 45.6절 6항).
ROCKS_SHADER_TYPE_NAME(UiAlphaMaskPixelType, "UiAlphaMaskPixel");
// 섞는 방법이 Translucent가 아닌 단색과 텍스처다(Docs/Design/ScreenCanvas 5.3절).
ROCKS_SHADER_TYPE_NAME(UiSolidPremultipliedPixelType, "UiSolidPremultipliedPixel");
ROCKS_SHADER_TYPE_NAME(UiImageBlendPixelType, "UiImageBlendPixel");

// UiBackdropBlur.rsf: 배경 흐림 합성(Docs/Design/UiToolkit 18.9절 BQ1).
ROCKS_SHADER_TYPE_NAME(UiBlurVertexType, "UiBlurVertex");
ROCKS_SHADER_TYPE_NAME(UiBlurPixelType, "UiBlurPixel");
// UiBackdropBlurChain.rsf: Dual Kawase 사슬 pass(RenderBase FullscreenTriangleVertex와 짝).
ROCKS_SHADER_TYPE_NAME(UiBlurResamplePixelType, "UiBlurResamplePixel");
ROCKS_SHADER_TYPE_NAME(UiBlurUpsamplePixelType, "UiBlurUpsamplePixel");
// UiColorVision.rsf: 창 전체의 색각 보정·흉내(Docs/Design/Renderer 51.8.8절 — RenderBase
// FullscreenTriangleVertex와 짝).
ROCKS_SHADER_TYPE_NAME(UiColorVisionPixelType, "UiColorVisionPixel");
// UiHdrComposite.rsf: 창의 장면 층과 UI 층을 합친다(Docs/Design/Renderer 51.8.17절 — RenderBase
// FullscreenTriangleVertex와 짝).
ROCKS_SHADER_TYPE_NAME(UiHdrCompositePixelType, "UiHdrCompositePixel");
// UiGlass.rsf: liquid glass 합성(Docs/Design/UiToolkit 43장 LQ1).
ROCKS_SHADER_TYPE_NAME(UiGlassVertexType, "UiGlassVertex");
ROCKS_SHADER_TYPE_NAME(UiGlassPixelType, "UiGlassPixel");

// UiRoundedBox.rsf: 둥근 상자(채움 + 안쪽 외곽선 — UW3a).
ROCKS_SHADER_TYPE_NAME(UiRoundedBoxVertexType, "UiRoundedBoxVertex");
ROCKS_SHADER_TYPE_NAME(UiRoundedBoxPixelType, "UiRoundedBoxPixel");
// 채움색에 직선 알파 텍스처를 곱하는 둥근 상자다(UE FSlateRoundedBoxBrush의 브러시 텍스처).
ROCKS_SHADER_TYPE_NAME(UiRoundedImageVertexType, "UiRoundedImageVertex");
ROCKS_SHADER_TYPE_NAME(UiRoundedImagePixelType, "UiRoundedImagePixel");
// 안티에일리어싱 선이다(Docs/Design/UiToolkit 30.2절 — UiLines.rsf).
ROCKS_SHADER_TYPE_NAME(UiLineVertexType, "UiLineVertex");
ROCKS_SHADER_TYPE_NAME(UiLinePixelType, "UiLinePixel");
// UiDistanceFieldText.rsf: 거리장 글자(Docs/Design/UiToolkit 49.2절 UO1a — UE SdfFont·MsdfFont).
ROCKS_SHADER_TYPE_NAME(UiDistanceFieldTextVertexType, "UiDistanceFieldTextVertex");
ROCKS_SHADER_TYPE_NAME(UiSdfTextPixelType, "UiSdfTextPixel");
ROCKS_SHADER_TYPE_NAME(UiMsdfTextPixelType, "UiMsdfTextPixel");

// UiMaterial.rsf: UI 머티리얼 pass의 이름과 순열이다. 렌더러도 이 셰이더로 그려서 RenderBase에 있다
// (머티리얼을 render target에 그리기 — Docs/Design/RenderTargetTexture 7.3절).
using render::UiMaterialPixelPermutation;
using render::UiMaterialPixelPermutationCount;
using render::UiMaterialPixelType;
using render::UiMaterialShape;
using render::UiMaterialShapeCount;
using render::UiMaterialVertexType;

// 그림을 읽는 UI 픽셀 셰이더의 텍스처다(UI_SOURCE — Docs/Design/UiToolkit 53.8절 4항).
// UiRetainedPixel은 앞의 둘만 받는다.
enum class UiPictureSource : uint8 {
    // 선형 값을 주는 그림이다.
    Linear,
    // 부호화된 값을 담은 감마 렌더 타깃이다.
    Gamma,
    // R이 덮임률이다. rgb는 1이다.
    Coverage,
    // R만 있는 회색 그림이다. 알파는 1이다.
    Grayscale
};

inline constexpr uint32 UiPictureSourceCount = static_cast<uint32>(UiPictureSource::Grayscale) + 1;

// 그림을 만드는 UI 픽셀 셰이더의 순열 id다(Docs/Design/UiToolkit 53.8절 4항). outputGamma
// (UI_OUTPUT_GAMMA)는 대상이 감마 공간이라 셰이더가 끝에서 rgb를 sRGB로 부호화하는 것이다.
// source는 UiImagePixel·UiRetainedPixel·UiRoundedImagePixel에만 준다.
inline constexpr uint32
UiPixelPermutation(bool outputGamma, UiPictureSource source = UiPictureSource::Linear) noexcept {
    return (outputGamma ? 1u : 0u) + 2u * static_cast<uint32>(source);
}

// UiImageBlendPixel이 블렌드 상태에 넘기는 값이다(UI_BLEND_OUTPUT —
// Docs/Design/ScreenCanvas 5.3절).
enum class UiBlendOutput : uint8 {
    // 색에 알파를 곱한다(Additive, Modulate).
    Premultiplied,
    // 텍스처의 알파를 읽지 않고 정점 알파로 덮는다(Opaque).
    Coverage,
    // 알파가 이미 곱해진 텍스처다(AlphaComposite).
    PremultipliedTexture
};

inline constexpr uint32 UiBlendOutputCount =
    static_cast<uint32>(UiBlendOutput::PremultipliedTexture) + 1;

// UiImageBlendPixel의 순열 id다. 앞의 두 값은 UiPixelPermutation과 같다.
inline constexpr uint32 UiImageBlendPermutation(bool outputGamma, UiPictureSource source,
                                                UiBlendOutput output) noexcept {
    return UiPixelPermutation(outputGamma, source) +
           2u * UiPictureSourceCount * static_cast<uint32>(output);
}

// UI 머티리얼 pass 거르기다(41.4절 결정 2): UserInterface 영역 머티리얼 또는 엔진 기본 머티리얼이고
// 형식 능력 등급 ≥ traits.minimumTier다. traits는 MaterialShaderTraits 정규 바이트이고 읽지 못하면
// 계약 위반(Error 로그와 false — 쿠커가 넘기기 전에 검사한다)이다. 두 UI 머티리얼 타입 desc의
// materialShouldCompile이다(정점 입력·순열과 무관 — 순열을 모두 컴파일한다).
ROCKS_UIRENDER_API bool
UiMaterialPassShouldCompile(Span<const uint8> traits, shader::VertexInputTypeId vertexInputType,
                            uint32 permutationId, const shader::ShaderFormatFacts& format) noexcept;

// 셰이더의 텍스처 이름이다. slot은 셰이더 바인딩 layout에서 이 이름으로 찾는다(RenderBase 9.13절 —
// UiPixelTextureSlot).
inline constexpr char UiTextureName[] = "UiTexture";
inline constexpr char UiBackdropName[] = "UiBackdrop";
// 흐림 합성이 읽는 사슬 결과, 사슬 pass가 읽는 입력이다(18.9절).
inline constexpr char UiBlurResultName[] = "UiBlurResult";
inline constexpr char UiBlurSourceName[] = "UiBlurSource";
// 색각 pass가 읽는 창 색의 사본이다.
inline constexpr char UiColorVisionSourceName[] = "UiColorVisionSource";
// 창 층 합성이 읽는 장면 층과 UI 층이다.
inline constexpr char UiHdrSceneName[] = "UiHdrScene";
inline constexpr char UiHdrLayerName[] = "UiHdrLayer";
// 유리 모양 배열 상수 버퍼 이름이다(43.7절 4 — UiPixelConstantBufferSlot).
inline constexpr char UiGlassShapesName[] = "UiGlassShapes";
// 유리 거리장 페이지 텍스처 이름이다(43.8절 6).
inline constexpr char UiGlassFieldName[] = "UiGlassField";

// UiRender가 등록하는 셰이더 타입 목록이다(정적 수명).
ROCKS_UIRENDER_API Span<const shader::ShaderTypeDesc* const> UiShaderTypes() noexcept;

// pixel 셰이더 타입의 텍스처 name이 묶이는 slot(backend 위치 — D3D t register, Vulkan binding,
// GLES 텍스처 유닛)이다. CommandContext::SetTexture(ShaderStage::Pixel, slot, …)에 준다. 실패:
// 집합이 Ready가 아님 NotReady, 타입·이름이 없음 NotFound.
ROCKS_UIRENDER_API Result<uint32> UiPixelTextureSlot(render::ShaderSet& shaders,
                                                     const shader::ShaderTypeName& pixel,
                                                     StringView name) noexcept;

// pixel 셰이더 타입의 상수 버퍼 name이 묶이는 slot이다. CommandContext::SetConstantData
// (ShaderStage::Pixel, slot, …)에 준다. 실패는 UiPixelTextureSlot과 같다.
ROCKS_UIRENDER_API Result<uint32> UiPixelConstantBufferSlot(render::ShaderSet& shaders,
                                                            const shader::ShaderTypeName& pixel,
                                                            StringView name) noexcept;

// shaders에서 두 타입의 장치 셰이더를 찾아 desc로 파이프라인을 만든다(desc의 셰이더 handle은
// 덮어쓴다). pixelPermutation은 픽셀 셰이더 순열 id다(UiPixelPermutation — 순열 없는 타입은 0).
// 실패: 집합이 Ready가 아님 NotReady, 타입이 없음 NotFound, 장치 셰이더·파이프라인 생성 오류.
ROCKS_UIRENDER_API Result<graphics::PipelineHandle>
CreateUiPipeline(graphics::Device& device, render::ShaderSet& shaders,
                 const shader::ShaderTypeName& vertex, const shader::ShaderTypeName& pixel,
                 graphics::PipelineDesc desc, uint32 pixelPermutation = 0) noexcept;

} // namespace rocks::ui

#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <RenderBase/ShaderSet.h>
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
// 안티에일리어싱 선이다(Docs/Design/UiToolkit 30.2절 — UiLines.rsf).
ROCKS_SHADER_TYPE_NAME(UiLineVertexType, "UiLineVertex");
ROCKS_SHADER_TYPE_NAME(UiLinePixelType, "UiLinePixel");
// UiDistanceFieldText.rsf: 거리장 글자(Docs/Design/UiToolkit 49.2절 UO1a — UE SdfFont·MsdfFont).
ROCKS_SHADER_TYPE_NAME(UiDistanceFieldTextVertexType, "UiDistanceFieldTextVertex");
ROCKS_SHADER_TYPE_NAME(UiSdfTextPixelType, "UiSdfTextPixel");
ROCKS_SHADER_TYPE_NAME(UiMsdfTextPixelType, "UiMsdfTextPixel");

// UiWorldPlane.rsf: 월드 공간 위젯 평면(색, 색 + 속도).
ROCKS_SHADER_TYPE_NAME(UiWorldPlaneVertexType, "UiWorldPlaneVertex");
ROCKS_SHADER_TYPE_NAME(UiWorldPlanePixelType, "UiWorldPlanePixel");
ROCKS_SHADER_TYPE_NAME(UiWorldPlaneVelocityPixelType, "UiWorldPlaneVelocityPixel");

// UiMaterial.rsf: UI 머티리얼 pass(Docs/Design/UiToolkit 41.4절 b1, UE FSlateMaterialShaderVS·PS).
// 머티리얼 셰이더 타입(ShaderTypeMaterialShader — 정점 입력 축 없음)이라 머티리얼 쿠킹이
// UserInterface 영역 머티리얼과 엔진 기본 머티리얼마다 컴파일하고, Project 셰이더 집합에서
// FindMaterialEntry(묶음, 타입, NoVertexInputType, 순열)로 찾는다.
ROCKS_SHADER_TYPE_NAME(UiMaterialVertexType, "UiMaterialVertex");
ROCKS_SHADER_TYPE_NAME(UiMaterialPixelType, "UiMaterialPixel");

// UiMaterialPixel 순열 UI_MATERIAL_SHAPE다(UE ST_Default·ST_RoundedBox 머티리얼 순열).
enum class UiMaterialShape : uint32 {
    // 사각형(Image·Box·Border).
    Default = 0,
    // 둥근 상자 덮임률 × 머티리얼 색, 외곽선은 상수 색.
    RoundedBox = 1
};

inline constexpr uint32 UiMaterialShapeCount = 2;

// 그림을 만드는 UI 픽셀 셰이더의 순열 id다(Docs/Design/UiToolkit 53.8절 4항). outputGamma
// (UI_OUTPUT_GAMMA)는 대상이 감마 공간이라 셰이더가 끝에서 rgb를 sRGB로 부호화하는 것이고,
// sourceGamma(UI_SOURCE_GAMMA — UiImagePixel·UiRetainedPixel만)는 읽는 텍스처가 부호화된 값을 담은
// 감마 렌더 타깃인 것이다. 나머지 셰이더에는 sourceGamma를 주지 않는다.
inline constexpr uint32 UiPixelPermutation(bool outputGamma, bool sourceGamma = false) noexcept {
    return (outputGamma ? 1u : 0u) + (sourceGamma ? 2u : 0u);
}

// UiMaterialPixel 순열 수다(모양 × 대상 공간).
inline constexpr uint32 UiMaterialPixelPermutationCount = UiMaterialShapeCount * 2;

// UiMaterialPixel 순열 id다(UI_MATERIAL_SHAPE, UI_OUTPUT_GAMMA).
inline constexpr uint32 UiMaterialPixelPermutation(UiMaterialShape shape,
                                                   bool outputGamma) noexcept {
    return static_cast<uint32>(shape) + (outputGamma ? UiMaterialShapeCount : 0u);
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
inline constexpr char UiSurfaceName[] = "UiSurface";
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

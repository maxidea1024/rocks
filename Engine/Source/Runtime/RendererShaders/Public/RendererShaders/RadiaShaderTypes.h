#pragma once

#include <ShaderCore/ShaderType.h>

// Radia 엔진 셰이더 타입 이름이다(Docs/Design/Renderer 37장). 원문은 /Engine/Private/Radia/ 아래의
// .rsf, 파라미터 구조체는 RendererShaders/RadiaShaderParameters.h다. OpenGL에는 없다(전역
// 거리장과 같다).
//
// 사용 예:
//   auto entry = set.FindEntry(render::RadiaSceneSampleComputeType.hash,
//                              shader::NoVertexInputType);
namespace rocks::render {

// 장면 표 대조 CS다(64 스레드 — 시험·진단).
ROCKS_SHADER_TYPE_NAME(RadiaSceneSampleComputeType, "RadiaSceneSampleCompute");

// 카드 배치 시각화의 VS·PS다.
ROCKS_SHADER_TYPE_NAME(RadiaCardPlacementVertexType, "RadiaCardPlacementVertex");
ROCKS_SHADER_TYPE_NAME(RadiaCardPlacementPixelType, "RadiaCardPlacementPixel");

// 카드 캡처의 머티리얼 타입 VS·PS다(37.5g절 3.1 — 불투명·마스크 Surface 머티리얼과 엔진 기본
// 머티리얼, StaticMesh 정점 입력만, 묶음 필수 pass 아님). 파라미터는 메시 pass 넷이고 View는 카드
// 페이지마다의 것(Renderer/RadiaCardView.h)이다.
ROCKS_SHADER_TYPE_NAME(RadiaCardCaptureVertexType, "RadiaCardCaptureVertex");
ROCKS_SHADER_TYPE_NAME(RadiaCardCapturePixelType, "RadiaCardCapturePixel");

// 캡처한 페이지를 surface cache atlas로 옮기는 VS·PS다.
ROCKS_SHADER_TYPE_NAME(RadiaSurfaceUpdateVertexType, "RadiaSurfaceUpdateVertex");
ROCKS_SHADER_TYPE_NAME(RadiaSurfaceUpdatePixelType, "RadiaSurfaceUpdatePixel");

// 버퍼의 이름이다(PipelineBindingNames에 적는다).
inline constexpr char RadiaCardsName[] = "radiaCards";
inline constexpr char RadiaMeshCardsName[] = "radiaMeshCards";
inline constexpr char RadiaPagesName[] = "radiaPages";
inline constexpr char RadiaCardPagesName[] = "radiaCardPages";
inline constexpr char RadiaInstancesName[] = "radiaInstances";
inline constexpr char RadiaSampleInputsName[] = "radiaSampleInputs";
inline constexpr char RadiaSampleResultsName[] = "radiaSampleResults";
inline constexpr char RadiaPlacementCardsName[] = "radiaPlacementCards";
inline constexpr char RadiaSurfacePagesName[] = "radiaSurfacePages";

} // namespace rocks::render

#pragma once

#include <ShaderCore/ShaderType.h>

// 지형을 전역 거리장에 합치는 엔진 셰이더 타입 이름이다(Docs/Design/Renderer 37.5s절 3.2). 원문은
// /Engine/Private/DistanceField/ 아래 같은 이름의 .rsf, 파라미터 구조체는
// RendererShaders/GlobalDistanceFieldTerrainShaderParameters.h다. OpenGL에는 없다(RDD16).
namespace rocks::render {

// 지형이 가까운 page 표시(64 스레드 간접), 합치기(4³ 간접), 객체 격자에 끼우기(4³ 간접)다.
ROCKS_SHADER_TYPE_NAME(GlobalDistanceFieldTerrainPagesComputeType,
                       "GlobalDistanceFieldTerrainPagesCompute");
ROCKS_SHADER_TYPE_NAME(GlobalDistanceFieldTerrainCompositeComputeType,
                       "GlobalDistanceFieldTerrainCompositeCompute");
ROCKS_SHADER_TYPE_NAME(GlobalDistanceFieldTerrainObjectsComputeType,
                       "GlobalDistanceFieldTerrainObjectsCompute");

// 버퍼의 이름이다(PipelineBindingNames에 적는다). 나머지 이름은 RendererShaderTypes.h에 있다.
inline constexpr char GlobalFieldTerrainsName[] = "globalFieldTerrains";
inline constexpr char GlobalFieldTerrainPagesName[] = "globalFieldTerrainPages";
inline constexpr char GlobalFieldTerrainPagesOutputName[] = "globalFieldTerrainPagesOutput";

} // namespace rocks::render

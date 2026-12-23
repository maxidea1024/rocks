#pragma once

#include <Base/Types.h>
#include <ShaderCore/ShaderType.h>

// motion blur 엔진 셰이더 타입 이름과 퍼뮤테이션이다(Docs/Design/Renderer 51.6.5절 PP3b). 원문은
// /Engine/Private/PostProcess/MotionBlur/, 파라미터 구조체는
// RendererShaders/MotionBlurShaderParameters.h다. 모든 형식에서 컴파일한다.
//
// 사용 예:
//   auto entry = set.FindEntry(render::MotionBlurFilterComputeType.hash, shader::NoVertexInputType,
//                              render::MotionBlurDirectionsPermutation(plan.directions));
namespace rocks::render {

// 깊이·velocity를 텍스처 하나로 펴는 CS다.
ROCKS_SHADER_TYPE_NAME(MotionBlurFlattenComputeType, "MotionBlurFlattenCompute");
// 타일의 움직임 범위를 구하는 CS와, 그 범위를 닿는 타일까지 넓히는 CS·VS·PS다.
ROCKS_SHADER_TYPE_NAME(MotionBlurTileReduceComputeType, "MotionBlurTileReduceCompute");
ROCKS_SHADER_TYPE_NAME(MotionBlurTileGatherComputeType, "MotionBlurTileGatherCompute");
ROCKS_SHADER_TYPE_NAME(MotionBlurTileScatterVertexType, "MotionBlurTileScatterVertex");
ROCKS_SHADER_TYPE_NAME(MotionBlurTileScatterPixelType, "MotionBlurTileScatterPixel");
// 장면 색을 흐리는 CS다.
ROCKS_SHADER_TYPE_NAME(MotionBlurFilterComputeType, "MotionBlurFilterCompute");

// 한 픽셀에서 겹쳐 흐리는 움직임 방향 수(1–2) 차원이다. 타일 범위·넓히기 CS·필터가 같이 쓴다.
inline constexpr char MotionBlurDirectionsDimension[] = "MOTION_BLUR_DIRECTIONS";
inline constexpr uint32 MotionBlurDirectionsCount = 2;

// 방향 수 directions(1–2)의 퍼뮤테이션 번호다.
constexpr uint32 MotionBlurDirectionsPermutation(int32 directions) noexcept {
    return directions > 1 ? 1u : 0u;
}

} // namespace rocks::render

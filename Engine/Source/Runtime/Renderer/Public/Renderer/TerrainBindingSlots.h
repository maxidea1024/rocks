#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 지형 heightmap 묶기 자리의 "없음" 마커다(셰이더가 그 단계에서 읽지 않는다).
inline constexpr uint32 NoTerrainBindingSlot = 0xFFFF'FFFFu;
// 묶는 단계 수(정점·픽셀)다.
inline constexpr uint32 TerrainBindingStageCount = 2;

// 지형 정점 입력 셰이더의 heightmap 텍스처·샘플러 자리다(Docs/Design/Renderer 45.2.10절
// TNR1b3b1). 장면 자원 지도 밖이라(그리기마다 다른 텍스처) pass 셰이더를 열 때 단계마다 이름으로
// 찾아 두고, 그리기가 그 자리에 그 행의 heightmap을 묶는다. 배열 번호는 단계다(0 정점, 1 픽셀).
//
// 사용 예:
//   if (slots.textures[0] != NoTerrainBindingSlot) {
//       commands.SetTexture(graphics::ShaderStage::Vertex, slots.textures[0], heightmap);
//   }
struct TerrainBindingSlots {
    uint32 textures[TerrainBindingStageCount] = {NoTerrainBindingSlot, NoTerrainBindingSlot};
    uint32 samplers[TerrainBindingStageCount] = {NoTerrainBindingSlot, NoTerrainBindingSlot};
};

} // namespace rocks::render

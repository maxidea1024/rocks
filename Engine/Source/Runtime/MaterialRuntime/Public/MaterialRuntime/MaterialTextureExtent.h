#pragma once

#include <Base/Types.h>

// 텍스처 slot 하나의 크기다(Docs/Design/MaterialSystem 9.4절 MS4a — UE
// GetResource()->GetSizeX/Y/Z). 렌더러가 해석한 텍스처의 크기를 상수 평가의 TextureSize 명령에
// 넘긴다. 텍스처가 없으면 모두 0이다(평가 결과도 0 — UE와 같다).
namespace rocks::material {

struct MaterialTextureExtent {
    uint32 x = 0;
    uint32 y = 0;
    uint32 z = 0;
};

} // namespace rocks::material

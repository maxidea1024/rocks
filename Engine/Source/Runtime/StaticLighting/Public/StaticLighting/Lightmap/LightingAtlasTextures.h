#pragma once

#include <Object/AssetId.h>

namespace rocks {

// 라이트맵 atlas 한 장 묶음의 텍스처 AssetId다(Docs/Design/Ignis 14.6.8절 — LightmapAtlas의 네
// 참조를 등록부가 읽어 둔 값). 없는 종류는 빈 id다. 렌더러는 이 id로 텍스처 사용자를 잡는다.
struct LightingAtlasTextures {
    AssetId hqCoefficients;
    AssetId lqCoefficients;
    AssetId skyOcclusion;
    AssetId staticShadow;
};

} // namespace rocks

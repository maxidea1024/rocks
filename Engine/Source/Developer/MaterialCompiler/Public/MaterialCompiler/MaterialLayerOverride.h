#pragma once

#include <Base/Guid.h>

// 레이어 노드 목록 override의 레이어 하나다(Docs/Design/MaterialSystem 12.10절 MS7a 3항 — 인스턴스
// 유효 레이어 스택). 아래(0)부터 위 순서로 담는다.
//
// 사용 예:
//   const MaterialLayerOverride layers[] = {{layerId, layerFunction, Guid{}, true}};
//   input.layers = layers;
//   input.overridesLayers = true;
namespace rocks::material {

struct MaterialLayerOverride {
    // 레이어 Guid다(파라미터 scope 키·합성 호출 id).
    Guid layerId{};
    // 레이어 함수와 아래 레이어와 섞는 혼합 함수의 AssetId 값이다(0번 레이어의 혼합은 null).
    Guid layer{};
    Guid blend{};
    bool visible = true;
};

} // namespace rocks::material

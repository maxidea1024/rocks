#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Object/AssetId.h>

namespace rocks {

// 충돌 데이터를 만들 때 칠 layer info 하나에서 읽는 값이다(Docs/Design/Terrain 4.6절 4 — UE
// ULandscapeLayerInfoObject::MinimumCollisionRelevanceWeight·PhysMaterial).
// TerrainCollisionSource가 layer info 에셋에서 채운다.
//
// - minimumCollisionRelevanceWeight: 이 값 × 255(버림) 이상의 weight여야 우세 layer가 될 수 있다
//   (유한한 [0, 1] — 밖이면 만들기가 InvalidArgument).
// - physicalMaterial: 이 layer가 우세한 칸의 물리 재질 에셋 id다(빈 id면 proxy 기본 재질).
//
// 사용 예(시험 표의 한 줄):
//   TerrainCollisionLayer rock;
//   rock.minimumCollisionRelevanceWeight = 0.5f;   // weight 127 이상만 이긴다
//   rock.physicalMaterial = rockMaterialId;
struct TerrainCollisionLayer {
    float minimumCollisionRelevanceWeight = 0.0f;
    AssetId physicalMaterial{};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

#pragma once

#include <Base/Types.h>

namespace rocks {

// 배치 기록을 다시 만드는 까닭이다(World::SyncLevelPlacements — Docs/Design/Prefab 15.29.19절).
// 기록을 받는 쪽마다 담을 수 있는 것이 다르다: 레벨 에셋(Save)은 편집 세션 몫(prefab 추가 중첩)을
// 담지 못하고, Tryout 복제(Tryout)는 편집 World와 같은 구성으로 다시 spawn하므로 담는다.
enum class LevelPlacementSyncPurpose : uint8 {
    // 레벨 저장(LevelAssetsEditor SaveLevel·SaveLevelCopy)이다.
    Save,
    // Tryout 복제 직전(SyncLevelsForTryout)이다 — 기록은 에셋에 쓰지 않는다.
    Tryout
};

} // namespace rocks

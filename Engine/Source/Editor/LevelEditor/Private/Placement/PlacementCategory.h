#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 배치 목록의 분류다(Docs/Design/RocksStrata STD184·36.3절 14 — UE
// Place Actors 분류와 같은 순서). Favorites는 PA7a, Shapes 항목은 PA7b(`/Engine/BasicShapes`)다.
enum class PlacementCategory : uint8 {
    // 최근 배치(사용자 설정 이름 순서 — PA2b).
    Recent,
    Basic,
    Lights,
    // 기본 도형 다섯(StaticMeshActor + `/Engine/BasicShapes` 메시 — 36.3절 24).
    Shapes,
    VisualEffects,
    // `Volume` 파생.
    Volumes,
    // 고를 수 있는 Actor 파생 전부.
    All
};

// 분류 수다(PlacementCategory 값 수).
inline constexpr usize PlacementCategoryCount = 7;
static_assert(static_cast<usize>(PlacementCategory::All) + 1 == PlacementCategoryCount);

} // namespace rocks::editor

#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 지형 도구를 쓸 때 Ctrl을 어떻게 보는가다(Docs/Design/Terrain 7.9.4절 — UE
// ELandscapeFoliageEditorControlType, 값 순서도 같다).
ROCKS_ENUM()
enum class TerrainEditorControlType : uint8 {
    // Ctrl과 무관하게 왼쪽 단추로 도구를 쓴다.
    IgnoreCtrl ROCKS_ENUMERATOR(DisplayName = "Ignore Ctrl") = 0,
    // Ctrl을 누른 채일 때만 도구를 쓴다.
    RequireCtrl ROCKS_ENUMERATOR(DisplayName = "Require Ctrl") = 1,
    // Ctrl을 누르지 않았을 때만 도구를 쓴다.
    RequireNoCtrl ROCKS_ENUMERATOR(DisplayName = "Require No Ctrl") = 2
};

} // namespace rocks

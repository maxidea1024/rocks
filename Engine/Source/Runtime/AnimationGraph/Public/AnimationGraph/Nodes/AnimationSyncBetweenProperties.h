#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 동기 그룹이 두 마커의 사이에 있는지 읽는 노드의 속성이다(Docs/Design/AnimationGraph 18.8절, UE
// IsSyncGroupBetweenMarkers). 이름을 비우면 컴파일하지 못한다.
ROCKS_STRUCT()
struct AnimationSyncBetweenProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Sync") Name syncGroup;
    ROCKS_PROPERTY(Edit, Category = "Sync", DisplayName = "Previous Marker") Name previous;
    ROCKS_PROPERTY(Edit, Category = "Sync", DisplayName = "Next Marker") Name next;
    // 끄면 두 마커의 순서를 바꾼 사이도 참이다.
    ROCKS_PROPERTY(Edit, Category = "Sync", DisplayName = "Respect Order") bool ordered = true;
};

} // namespace rocks

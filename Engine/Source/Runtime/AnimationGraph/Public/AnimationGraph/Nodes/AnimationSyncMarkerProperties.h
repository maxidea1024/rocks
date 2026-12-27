#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 동기 그룹의 마커 하나를 읽는 노드의 속성이다(Docs/Design/AnimationGraph 18.8절). 이름을 비우면
// 컴파일하지 못한다.
ROCKS_STRUCT()
struct AnimationSyncMarkerProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Sync") Name syncGroup;
    ROCKS_PROPERTY(Edit, Category = "Sync") Name marker;
};

} // namespace rocks

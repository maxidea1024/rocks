#pragma once

#include <Base/Guid.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// GrassOutput 노드의 grass 종류 하나다(Docs/Design/Terrain 14.6.3절, UE FGrassInput). grass 에셋
// 참조는 그 에셋을 만드는 TN11이 더한다.
ROCKS_STRUCT()
struct TerrainGrassInput {
    ROCKS_GENERATED_BODY()

    // 핀 키(G_<id>)를 만드는 id다. 노드 안에서 겹치지 않고 0이 아니다.
    ROCKS_PROPERTY() Guid id {};
    // 핀 표시 이름이다.
    ROCKS_PROPERTY(Edit, Category = "Grass") Name name;
};

} // namespace rocks

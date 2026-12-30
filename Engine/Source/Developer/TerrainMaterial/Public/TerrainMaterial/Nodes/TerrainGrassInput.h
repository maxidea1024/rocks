#pragma once

#include <Base/Guid.h>
#include <Core/Text/Name.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <Meta/Annotations.h>

namespace rocks {

// GrassOutput 노드의 grass 종류 하나다(Docs/Design/Terrain 14.6.3절, UE FGrassInput).
ROCKS_STRUCT()
struct TerrainGrassInput {
    ROCKS_GENERATED_BODY()

    // 핀 키(G_<id>)를 만드는 id다. 노드 안에서 겹치지 않고 0이 아니다.
    ROCKS_PROPERTY() Guid id {};
    // 핀 표시 이름이다.
    ROCKS_PROPERTY(Edit, Category = "Grass") Name name;
    // 놓을 grass 종류다(기대 클래스 TerrainGrassType, 6.8.1절). 지형의 grassTypeOverrides가
    // 이름으로 바꿀 수 있다. 비면 바꾸는 지형에서만 자라고, 번역은 Warning을 낸다.
    ROCKS_PROPERTY(Edit, Category = "Grass")
    material::MaterialAssetReference grassType;
};

} // namespace rocks

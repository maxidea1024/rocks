#pragma once

#include <Base/Guid.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <TerrainMaterial/Nodes/TerrainLayerBlendType.h>

namespace rocks {

// LayerBlend 노드의 layer 하나다(Docs/Design/Terrain 14.6.3절, UE FLayerBlendInput). UE의 입력
// 칸(LayerInput, HeightInput)은 그래프 연결이 대신한다.
ROCKS_STRUCT()
struct TerrainBlendLayer {
    ROCKS_GENERATED_BODY()

    // 핀 키(L_<id>, H_<id>)를 만드는 id다. 노드 안에서 겹치지 않고 0이 아니다. 이름을 바꾸거나
    // 순서를 옮겨도 연결이 이 id를 따라간다.
    ROCKS_PROPERTY() Guid id {};
    // 칠 layer 이름이다(TerrainLayerInfo::layerName — 대소문자를 구분하지 않는다).
    ROCKS_PROPERTY(Edit, Category = "Layer") Name layerName;
    ROCKS_PROPERTY(Edit, Category = "Layer")
    TerrainLayerBlendType blendType = TerrainLayerBlendType::WeightBlend;
    // 머티리얼 미리보기에서 칠한 weight 대신 쓰는 값이다. 0 이하면 미리보기에 이 layer가 없다.
    ROCKS_PROPERTY(Edit, Category = "Layer") float previewWeight = 0.0f;
    // layer 입력을 연결하지 않았을 때의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Layer") Vec3 constLayerInput;
    // height 입력을 연결하지 않았을 때의 값이다(HeightBlend만).
    ROCKS_PROPERTY(Edit, Category = "Layer") float constHeightInput = 0.0f;
};

} // namespace rocks

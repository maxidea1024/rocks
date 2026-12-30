#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <Terrain/Layers/TerrainLayerInfo.h>

namespace rocks {

// component 칠 layer 하나가 놓인 weightmap 자리다(Docs/Design/Terrain 2.4절 렌더 데이터 규칙 6 —
// UE FWeightmapLayerAllocationInfo, L/Classes/LandscapeComponent.h:141–152). TN1d2 도구 출력
// (TerrainWeightmapLayerChannel)의 칠 layer 번호를 layerInfo로 바꾼 리플렉션 판이고
// TerrainComponent::weightmapLayerAllocations의 원소다.
//
// - layerInfo: 칠 layer 정의 대표 에셋.
// - layerName: 병합할 때의 layerInfo 이름. 조합 머티리얼의 키라서 에셋을 열지 않고 읽게 여기에 둔다
//   (14.7.1절).
// - textureIndex: component 자기 weightmap 텍스처 목록의 번호.
// - channel: 0 – 3(R·G·B·A).
//
// 사용 예:
//   TerrainWeightmapAllocation grass(allocator);
//   grass.textureIndex = 0;
//   grass.channel = 1;
ROCKS_STRUCT()
struct TerrainWeightmapAllocation {
    ROCKS_GENERATED_BODY()

    explicit TerrainWeightmapAllocation(Allocator& allocator) noexcept : layerInfo(allocator) {
    }

    ROCKS_PROPERTY(DisplayOnly, Category = "Weightmap",
                   Help = "Paint layer definition stored in this channel.")
    SoftObjectRef<TerrainLayerInfo> layerInfo;

    ROCKS_PROPERTY(DisplayOnly, Category = "Weightmap",
                   Help = "Name of the paint layer when it was merged into this channel.")
    Name layerName;

    ROCKS_PROPERTY(DisplayOnly, Category = "Weightmap",
                   Help = "Index into the component's own weightmap texture list.")
    int32 textureIndex = 0;

    ROCKS_PROPERTY(DisplayOnly, Category = "Weightmap", Min = 0, Max = 3,
                   Help = "Texture channel (0 red, 1 green, 2 blue, 3 alpha).")
    int32 channel = 0;
};

} // namespace rocks

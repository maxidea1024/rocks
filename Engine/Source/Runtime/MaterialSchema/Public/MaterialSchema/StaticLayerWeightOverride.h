#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

// 칠 layer weight의 정적 값이다(Docs/Design/Terrain 14.6.2절, static 변형). 이 layer의 weight가 몇
// 번 weightmap 텍스처에 있는지를 적는다. 텍스처의 어느 채널인지는 런타임 파라미터(layer mask)다.
//
// 다른 정적 override와 달리 노드의 id가 아니라 layer 이름이 키다. 목록에 없는 layer는 그 변형에
// 없는 것이다. 이름은 대소문자를 구분하지 않는다.
//
// 사용 예(풀은 0번, 바위는 1번 weightmap):
//   material::StaticLayerWeightOverride grass;
//   grass.layerName = names.TryIntern("Grass").Value();
//   grass.weightmapIndex = 0;
//   instance->staticLayerWeights.TryPushBack(grass);
namespace rocks::material {

// 텍스처를 읽지 않고 weight가 늘 1이라는 weightmapIndex다. 칠 layer 하나의 썸네일이 쓴다
// (Docs/Design/Terrain 14.5.2절).
inline constexpr uint32 FullLayerWeight = NumericLimits<uint32>::Max();

ROCKS_STRUCT()
struct StaticLayerWeightOverride {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Name layerName;
    ROCKS_PROPERTY() uint32 weightmapIndex = 0;
};

} // namespace rocks::material

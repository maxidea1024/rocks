#pragma once

#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <Terrain/Layers/TerrainLayerInfo.h>

namespace rocks {

// New 도구에서 머티리얼의 칠 layer 하나에 정한 값이다(Docs/Design/Terrain 8.10.6절 TN8e3 — UE
// FLandscapeImportLayer). TerrainToolSettings::newLayers에 기본값이 아닌 layer만 있고 이름으로
// 찾는다(TerrainToolSettings::FindNewLayer). 머티리얼을 바꿨다가 되돌리면 앞의 값이 돌아온다.
// 바꾸는 길은 TerrainToolDocument::SetNewLayers다.
ROCKS_STRUCT()
struct TerrainNewLayerSettings {
    ROCKS_GENERATED_BODY()

    explicit TerrainNewLayerSettings(Allocator& allocator) noexcept
        : layerName(allocator), layerInfo(allocator), file(allocator) {
    }

    // 칠 layer 이름이다. 지금 머티리얼에 없는 이름도 남는다.
    ROCKS_PROPERTY(Edit, Category = "Layer", DisplayName = "Layer Name")
    String layerName;

    // 새 지형의 목록에 넣을 layer info다. 비어 있으면 layer만 만든다.
    ROCKS_PROPERTY(Edit, Category = "Layer", DisplayName = "Layer Info")
    SoftObjectRef<TerrainLayerInfo> layerInfo;

    // 파일에서 만들 때 함께 읽을 weight 파일이다.
    ROCKS_PROPERTY(Edit, Category = "Layer", DisplayName = "Layer File")
    String file;
};

} // namespace rocks

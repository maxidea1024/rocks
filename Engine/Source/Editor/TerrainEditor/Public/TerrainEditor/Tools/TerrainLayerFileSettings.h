#pragma once

#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks {

// Import/Export 도구나 Copy/Paste 상자가 칠 layer 하나에 쓰는 파일이다(Docs/Design/Terrain 8.10.6절
// — UE FLandscapeImportLayer, FGizmoImportLayer). TerrainToolSettings::layerFiles와
// regionLayerFiles에 기본값이 아닌 layer만 있고 이름으로
// 찾는다(TerrainToolSettings::FindLayerFile). 바꾸는 길은 TerrainToolDocument::SetLayerFile이다.
ROCKS_STRUCT()
struct TerrainLayerFileSettings {
    ROCKS_GENERATED_BODY()

    explicit TerrainLayerFileSettings(Allocator& allocator) noexcept
        : layerName(allocator), importFile(allocator), exportFile(allocator) {
    }

    // 칠 layer 이름이다. 지형의 목록에 지금 없는 이름도 남는다.
    ROCKS_PROPERTY(Edit, Category = "Layer", DisplayName = "Layer Name")
    String layerName;

    // 가져오거나 내보낼지다. 둘이 함께 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Layer", DisplayName = "Selected")
    bool isSelected = false;

    ROCKS_PROPERTY(Edit, Category = "Layer", DisplayName = "Import File")
    String importFile;

    ROCKS_PROPERTY(Edit, Category = "Layer", DisplayName = "Export File")
    String exportFile;
};

} // namespace rocks

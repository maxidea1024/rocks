#pragma once

#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <Terrain/Layers/TerrainLayerInfo.h>

namespace rocks {

// 지형의 칠 layer 하나의 설정이다(Docs/Design/Terrain 2.2절 TN2b 세부 — UE
// FLandscapeTargetLayerSettings). TerrainProxy::targetLayers가 칠 layer 이름 → 이 값으로 잇는다. UE
// 에디터 전용 ReimportLayerFilePath는 가져오기 단계(TN11)가 더한다.
//
// 사용 예:
//   TerrainTargetLayerSettings grass(allocator);
//   (void)grass.layerInfo.TryAssign(grassLayerInfoId, StringView());
ROCKS_STRUCT()
struct TerrainTargetLayerSettings {
    ROCKS_GENERATED_BODY()

    explicit TerrainTargetLayerSettings(Allocator& allocator) noexcept : layerInfo(allocator) {
    }

    // 칠 layer 정의 에셋이다(UE LayerInfoObj — 비면 아직 만들지 않은 layer).
    ROCKS_PROPERTY(Edit, Category = "Target Layer", DisplayName = "Layer Info",
                   Help = "Paint layer definition asset of this target layer.")
    SoftObjectRef<TerrainLayerInfo> layerInfo;
};

} // namespace rocks

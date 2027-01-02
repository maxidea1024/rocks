#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <PlantGraph/PlantExportRecord.h>
#include <PlantGraphTools/Export/PlantExportDraft.h>

// 다시 내보낼 때 사람이 바꾼 머티리얼을 지킨다(Docs/Design/Foliage 19.5절).
namespace rocks::plant {

// 다시 쓰기 전에 메시에 있던 슬롯이다.
struct PlantMeshSlot {
    // MeshMaterialSlot::importedSlotName이다.
    StringView name{};
    AssetId material{};
};

// slots마다 적을 머티리얼을 materials에 쓴다. 사람이 바꾼 슬롯이면 그 머티리얼, 아니면 그래프의
// 것이다.
//
// before: 메시에 있던 슬롯이다.
// record: 이 메시를 마지막으로 만든 기록이다. 없으면 null이고, 그러면 이름이 같은 슬롯을 모두
// 사람이 바꾼 것으로 본다.
//
// 오류: 할당 실패. 실패하면 materials는 그대로다.
ROCKS_PLANTGRAPHTOOLS_API Result<void> KeepPlantSlotMaterials(Span<const PlantExportSlot> slots,
                                                              Span<const PlantMeshSlot> before,
                                                              const PlantExportRecord* record,
                                                              Array<AssetId>& materials) noexcept;

} // namespace rocks::plant

#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <PlantGraphTools/Export/PlantExportDraft.h>

namespace rocks::plant {

// 내보낼 메시의 슬롯을 모은다(Docs/Design/Foliage 19.3절 "슬롯").
class PlantSlotList {
public:
    explicit PlantSlotList(Array<PlantExportSlot>& slots) noexcept : slots_(slots) {
    }

    // material의 슬롯을 찾고, 없거나 material이 비었으면 name으로 더한다. 돌려주는 값은 슬롯의
    // 색인이다. 오류: 슬롯이 너무 많으면 CapacityExceeded, 할당 실패.
    ROCKS_PLANTGRAPHTOOLS_API Result<uint32> Add(const SoftObjectRef<MaterialBase>& material,
                                                 StringView name) noexcept;

private:
    bool IsTaken(StringView name) const noexcept;

    Array<PlantExportSlot>& slots_;
};

} // namespace rocks::plant

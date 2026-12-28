#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks {

// StaticMeshPort의 섹션 필터다(UE FNDIStaticMeshSectionFilter — Docs/Design/Plume/09-DataPorts/
// 09.20-Pu8g3StaticMeshPort.ko.md 9.20.5절 4). allowedMaterialSlots가 비면 모든 섹션이 "걸러진
// 섹션"이고, 아니면 그 머티리얼 슬롯 번호를 쓰는 섹션만이다.
//
// 사용 예:
//   PlumeStaticMeshSectionFilter filter(allocator);
//   (void)filter.allowedMaterialSlots.TryPushBack(1);
ROCKS_STRUCT()
struct PlumeStaticMeshSectionFilter {
    ROCKS_GENERATED_BODY()

    explicit PlumeStaticMeshSectionFilter(Allocator& allocator) noexcept
        : allowedMaterialSlots(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Section Filter",
                   Help = "Only allow sections these material slots.")
    Array<int32> allowedMaterialSlots;
};

} // namespace rocks

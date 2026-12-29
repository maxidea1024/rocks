#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 표본 영역에 머티리얼로 삼각형을 넣는 필터다(UE FSkeletalMeshSamplingRegionMaterialFilter —
// Docs/Design/Plume/09-DataPorts/09.21.7-Pu8g4Foundation.ko.md). 이름은 메시 머티리얼 슬롯
// 이름이다.
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct SkeletalMeshSamplingMaterialFilter {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Material Filter") Name materialName;
};

} // namespace rocks

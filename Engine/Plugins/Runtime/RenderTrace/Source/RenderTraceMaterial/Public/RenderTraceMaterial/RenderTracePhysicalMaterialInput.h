#pragma once

#include <Base/Guid.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <Meta/Annotations.h>

namespace rocks {

// PhysicalMaterialOutput 노드의 입력 하나다(Docs/Design/MaterialSystem 21.4절, UE
// FPhysicalMaterialTraceInput).
ROCKS_STRUCT()
struct RenderTracePhysicalMaterialInput {
    ROCKS_GENERATED_BODY()

    // 핀 키(M_<id>)를 만드는 id다. 노드 안에서 겹치지 않고 0이 아니다.
    ROCKS_PROPERTY() Guid id {};
    // 이 입력의 값이 가장 큰 곳의 물리 재질이다(기대 클래스 PhysicalMaterial). 비면 번역 오류다.
    ROCKS_PROPERTY(Edit, Category = "Physical Material")
    material::MaterialAssetReference physicalMaterial;
};

} // namespace rocks

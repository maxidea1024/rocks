#pragma once

#include <Collision/MaterialMaskColor.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <PhysicsAssets/PhysicalMaterial.h>

namespace rocks {

// 물리 재질 마스크의 색마다 주는 물리 재질이다(Docs/Design/PhysicsModule 14.7절, UE
// PhysicalMaterialMap[8]). 비운 색에 맞으면 표면의 물리 재질을 쓴다. hard 참조라 머티리얼과 함께
// 로드된다.
//
// 사용 예(에셋 Registry의 소유 스레드):
//   registry.SetReference(access, handle, material.physicalMaterialMap.red, brick);
//   const ObjectHandle hit = material.physicalMaterialMap.At(MaterialMaskColor::Red).Handle();
ROCKS_STRUCT()
struct MaskPhysicalMaterials {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Physical Material Mask") ObjectRef<PhysicalMaterial> red;
    ROCKS_PROPERTY(Edit, Category = "Physical Material Mask") ObjectRef<PhysicalMaterial> green;
    ROCKS_PROPERTY(Edit, Category = "Physical Material Mask") ObjectRef<PhysicalMaterial> blue;
    ROCKS_PROPERTY(Edit, Category = "Physical Material Mask") ObjectRef<PhysicalMaterial> cyan;
    ROCKS_PROPERTY(Edit, Category = "Physical Material Mask") ObjectRef<PhysicalMaterial> magenta;
    ROCKS_PROPERTY(Edit, Category = "Physical Material Mask") ObjectRef<PhysicalMaterial> yellow;
    ROCKS_PROPERTY(Edit, Category = "Physical Material Mask") ObjectRef<PhysicalMaterial> white;
    ROCKS_PROPERTY(Edit, Category = "Physical Material Mask") ObjectRef<PhysicalMaterial> black;

    // color의 칸이다. color는 여덟 색 가운데 하나여야 한다.
    ROCKS_MATERIAL_API const ObjectRef<PhysicalMaterial>&
    At(MaterialMaskColor color) const noexcept;
};

} // namespace rocks

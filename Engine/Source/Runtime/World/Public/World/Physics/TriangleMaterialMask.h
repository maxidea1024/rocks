#pragma once

#include <Base/Types.h>
#include <Collision/BodyMaterial.h>
#include <Collision/MaterialMaskColor.h>
#include <Collision/MaterialMaskData.h>
#include <Core/Memory/SharedPtr.h>

namespace rocks {

// 머티리얼 하나의 물리 재질 마스크와 색마다의 재질 값이다(Docs/Design/PhysicsModule 14.8절, UE
// FChaosPhysicsMaterialMask와 PhysicalMaterialMap). 삼각형에 맞은 질의가 hit의 물리 재질을 고르는
// 데만 쓰고 접촉에는 쓰지 않는다. 만든 뒤 바꾸지 않으므로 슬롯·body들이 SharedPtr로 나눠 쥔다.
//
// 사용 예:
//   if (const BodyMaterial* material = slotMask->MaterialAt(uv.x, uv.y)) {
//       hit.physicalMaterial = material->source;
//   }
struct TriangleMaterialMask {
    // 색 color에 재질을 둔다.
    void SetMaterial(MaterialMaskColor color, const BodyMaterial& material) noexcept {
        const auto index = static_cast<usize>(color);
        materials[index] = material;
        present = static_cast<uint8>(present | (1u << index));
    }

    // UV (u, v)의 재질이다. 마스크가 없거나, 여덟 색이 아닌 텍셀이거나, 그 색에 재질이 없으면
    // null이다.
    const BodyMaterial* MaterialAt(double u, double v) const noexcept {
        if (!mask) {
            return nullptr;
        }

        const uint8 color = mask->ColorAt(u, v);
        return color < MaterialMaskColorCount && (present & (1u << color)) != 0 ? &materials[color]
                                                                                : nullptr;
    }

    SharedPtr<const MaterialMaskData> mask;
    BodyMaterial materials[MaterialMaskColorCount];
    // 재질이 있는 색의 bit다.
    uint8 present = 0;
};

} // namespace rocks

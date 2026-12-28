// 머티리얼 셰이더의 텍스처 slot이 지금 읽는 텍스처를 찾는다(WorldIntegration 내부).
#pragma once

#include <Base/Types.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <MaterialSchema/MaterialReferenceIndex.h>
#include <MaterialSchema/MaterialTextureSlot.h>
#include <RenderData/RenderMaterialDesc.h>

namespace rocks {

// slot이 지금 읽는 텍스처의 칸 번호다(desc.textures 번호). 파라미터 slot이면 desc.parameters의 값을
// 본다. 텍스처가 없거나 번호가 표 밖이면 NoMaterialReference다. 렌더러의 검증보다 먼저 부르므로
// 손상된 값을 주어도 안전하다. sparse volume texture slot은 번호가 다른 표의 것이라 부르지 않는다.
inline uint32 MaterialSlotTexture(const material::MaterialTextureSlot& slot,
                                  const render::RenderMaterialDesc& desc) noexcept {
    uint32 texture = slot.texture;
    if (slot.parameter != material::NoMaterialReference) {
        texture = slot.parameter < desc.parameters.Size() ? desc.parameters[slot.parameter].texture
                                                          : material::NoMaterialReference;
    }

    return texture < desc.referencedTextureCount ? texture : material::NoMaterialReference;
}

} // namespace rocks

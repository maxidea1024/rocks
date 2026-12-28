#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Object/Object.h>
#include <Object/SoftObjectRef.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderPrimitiveVirtualTexture.h>

// 물체와 지형의 가상 텍스처 목록을 렌더 데이터의 목록으로 바꾸는
// 규칙이다(Docs/Design/VirtualTexture 8.1절).
namespace rocks {

// 목록에서 그릴 수 있는 항목인가다. 비었거나 에셋 안의 다른 객체를 가리키는 항목은 없는 것으로
// 본다.
inline bool IsVirtualTextureReference(const SoftObjectRef<Object>& reference) noexcept {
    return !reference.asset.IsNull() && reference.objectPath.IsEmpty();
}

// 물체 하나가 그려 넣을 가상 텍스처들이다.
struct VirtualTextureIds {
    render::RenderVirtualTextureId ids[render::RenderMaxVirtualTexturesPerInstance];
    usize count = 0;

    Span<const render::RenderVirtualTextureId> View() const noexcept {
        return Span<const render::RenderVirtualTextureId>(ids, count);
    }
};

// 그릴 수 없는 항목과 되풀이된 항목을 뺀 앞의 RenderMaxVirtualTexturesPerInstance개다.
//
// 사용 예:
//   const VirtualTextureIds textures = CollectVirtualTextures(component.VirtualTextures());
//   desc.virtualTexture.textures = textures.View(); // textures보다 오래 쓰지 않는다
ROCKS_WORLDINTEGRATION_API VirtualTextureIds
CollectVirtualTextures(Span<const SoftObjectRef<Object>> references) noexcept;

} // namespace rocks

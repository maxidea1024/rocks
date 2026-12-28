#pragma once

#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <World/Lights/LightingChannels.h>
#include <World/SceneComponent.h>

namespace rocks {

// 캐릭터가 밟고 오를 수 있는지다(UE ECanBeCharacterBase — PrimitiveComponent.h:87).
ROCKS_ENUM()
enum class CanBeCharacterBase : uint8 {
    No,
    Yes,
    // 소유 Actor가 정한다(UE AActor::CanBeBaseForCharacter).
    Owner ROCKS_ENUMERATOR(DisplayName = "(Owner)")
};

// custom depth stencil 쓰기 mask다(UE ERendererStencilMask — PrimitiveComponent.h:122, 순번 값).
ROCKS_ENUM()
enum class RendererStencilMask : uint8 {
    Default,
    Mask255 ROCKS_ENUMERATOR(DisplayName = "All bits (255), ignore depth"),
    Mask1 ROCKS_ENUMERATOR(DisplayName = "First bit (1), ignore depth"),
    Mask2 ROCKS_ENUMERATOR(DisplayName = "Second bit (2), ignore depth"),
    Mask4 ROCKS_ENUMERATOR(DisplayName = "Third bit (4), ignore depth"),
    Mask8 ROCKS_ENUMERATOR(DisplayName = "Fourth bit (8), ignore depth"),
    Mask16 ROCKS_ENUMERATOR(DisplayName = "Fifth bit (16), ignore depth"),
    Mask32 ROCKS_ENUMERATOR(DisplayName = "Sixth bit (32), ignore depth"),
    Mask64 ROCKS_ENUMERATOR(DisplayName = "Seventh bit (64), ignore depth"),
    Mask128 ROCKS_ENUMERATOR(DisplayName = "Eighth bit (128), ignore depth")
};

// 런타임 가상 텍스처에 그리는 물체를 주 pass에도 그리는지다(UE ERuntimeVirtualTextureMainPassType —
// Docs/Design/VirtualTexture 8.2절). 저장 형식이라 순서를 바꾸지 않는다.
ROCKS_ENUM()
enum class VirtualTextureMainPass : uint8 {
    // 주 pass에 그리지 않는다. 가상 텍스처가 없거나 꺼졌으면 보이지 않는다.
    Never,
    // 그려 넣을 가상 텍스처가 켜져 있고 그 볼륨이 물체를 숨기면 주 pass에서 뺀다.
    FromVirtualTexture ROCKS_ENUMERATOR(DisplayName = "From Virtual Texture"),
    Always
};

} // namespace rocks

#include <Texture/TextureLightProfile.h>

// IES light profile 텍스처의 기본값이다(Docs/Design/Renderer 32.14.6절).
namespace rocks {

TextureLightProfile::TextureLightProfile(Allocator& allocator) noexcept : Texture2D(allocator) {
    // UE UTextureLightProfile 생성자(TextureLightProfile.cpp:16–21) 값이다.
    neverStream = 1;
}

} // namespace rocks

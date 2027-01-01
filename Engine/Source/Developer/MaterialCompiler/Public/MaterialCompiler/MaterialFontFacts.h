#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>

// 번역 입력의 글꼴 에셋 사실 하나다(Docs/Design/MaterialSystem 6.15절 2항). 쿠킹과 에디터가 Font
// 에셋에서 채운다. 페이지는 보통 텍스처이므로 그 사실은 MaterialTextureFacts로 따로 준다.
//
// 사용 예:
//   const Guid pages[] = {firstPageId, secondPageId};
//   MaterialFontFacts facts{.asset = fontId, .isPrebaked = true, .pages = pages};
//   input.fonts = Span<const MaterialFontFacts>(&facts, 1);
//
// 수명: pages는 주는 쪽의 배열을 빌린다.
namespace rocks::material {

struct MaterialFontFacts {
    // 에셋의 AssetId Guid다.
    Guid asset;
    // 미리 구운 글꼴인가다. 아니면 페이지 텍스처가 없다.
    bool isPrebaked = false;
    // 페이지 텍스처의 AssetId Guid다. 텍스처가 없는 칸은 null이다.
    Span<const Guid> pages{};
};

// font의 page번 페이지 텍스처다. 미리 구운 글꼴이 아니거나 번호가 범위 밖이거나 칸이 비었으면
// null이다(다른 페이지로 바꾸지 않는다).
inline Guid MaterialFontPage(const MaterialFontFacts& font, int32 page) noexcept {
    return font.isPrebaked && page >= 0 && static_cast<usize>(page) < font.pages.Size()
               ? font.pages[static_cast<usize>(page)]
               : Guid{};
}

} // namespace rocks::material

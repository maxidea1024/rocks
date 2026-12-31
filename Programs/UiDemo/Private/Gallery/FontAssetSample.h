#pragma once

#include <Core/Memory/SharedPtr.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// Text 탭 "FONT ASSET" 묶음의 견본이다(Docs/Design/Font 14.7절). 라틴·한글·아랍을 섞은 글을
// 갤러리 콘텐츠 쿠킹의 글꼴 에셋(GalleryFont)으로 보인다. GalleryWindow가 소유하고 self-test가
// 본다.
namespace rocks::ui::gallery {

struct FontAssetSample {
    // 글꼴 에셋을 푸는 셰이퍼다(GalleryMaterials::FontSource).
    SharedPtr<TextShaper> shaper;
    // 같은 글이다: 보통 크기, 큰 크기, 큰 크기에 외곽선.
    SharedPtr<TextLabel> normal;
    SharedPtr<TextLabel> large;
    SharedPtr<TextLabel> outlined;
    // 안내 글자를 보였다(쿠킹 없음).
    bool notice = false;
};

} // namespace rocks::ui::gallery

#pragma once

#include "FontAssetSample.h"
#include "GalleryParts.h"
#include "RichText/GalleryRichTextSamples.h"

// 텍스트 탭이다(Docs/Design/UiToolkit 16.3절). 위쪽은 UE SStarshipGallery::ConstructTextGallery
// (519–640행)의 세 열과 Rocks 데모 글꼴의 문자 체계 열이고, 그 아래로 UE 에디터 글꼴 지정 전부
// (핵심·제목·용도별), typeface 목록, 문자 체계, 문단 기능 견본을 둔다. 한 행은 [스타일 이름(UE 키)]
// [typeface·크기][견본]이다.
namespace rocks::ui::gallery {

// richText는 RICH TEXT 묶음 견본을 받는다(self-test 접근자 — 27.13절). fontAsset은 FONT ASSET
// 묶음 견본을 받는다(Docs/Design/Font 14.7절).
Result<SharedPtr<Element>> BuildTextPage(GalleryContext& context, GalleryRichTextSamples& richText,
                                         FontAssetSample& fontAsset) noexcept;

} // namespace rocks::ui::gallery

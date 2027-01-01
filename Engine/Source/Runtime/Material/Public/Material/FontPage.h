#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Material/FontPageIssue.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class Font;
struct ObjectAccessContext;
class ObjectRegistry;

// 머티리얼이 읽을 글꼴 페이지다(ResolveFontPage).
struct FontPage {
    // 페이지의 Texture2D다. issue가 None이 아니면 null이다.
    ObjectHandle texture{};
    FontPageIssue issue = FontPageIssue::None;
    // 글꼴의 페이지 수다. 미리 구운 글꼴이 아니면 0이다.
    int32 pageCount = 0;
};

// 글꼴의 page번 페이지 텍스처를 고른다(Docs/Design/MaterialSystem 6.15절 1항). 인스턴스 해석,
// 쿠킹, 쓰는 텍스처 목록, 편집기 알림이 모두 이 규칙을 쓴다. 다른 페이지로 바꾸지 않는다.
//
// 사용 예:
//   const FontPage page = ResolveFontPage(font, item.page);
//   if (page.issue != FontPageIssue::None) {
//       Report(FontPageIssueText(page.issue));
//   }
ROCKS_MATERIAL_API FontPage ResolveFontPage(const Font& font, int32 page) noexcept;

// 글꼴을 handle로 준다. null이면 MissingFont다. 에셋 Registry 접근 범위 안에서 부른다.
// 오류: font가 Font가 아니면 TypeMismatch, 객체를 열지 못함(Resolve의 오류).
ROCKS_MATERIAL_API Result<FontPage> ResolveFontPage(ObjectRegistry& registry,
                                                    const ObjectAccessContext& access,
                                                    ObjectHandle font, int32 page) noexcept;

} // namespace rocks

#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Font/Font.h>
#include <Font/TypefaceDesc.h>
#include <Object/ObjectHandle.h>
#include <TextLayout/CompositeFont.h>

namespace rocks {
class ObjectRegistry;
struct ObjectAccessContext;
} // namespace rocks

// 조합 글꼴을 짓는 명령들이 함께 쓰는 것이다(갤러리 견본, 엔진 기본 글꼴 — Docs/Design/Font 14.7절,
// 15.3절). 모두 소유 스레드의 쓰기 범위(ObjectAccessScope) 안에서 부른다.
namespace rocks::ui {

// typeface에 넣을 entry 하나다.
struct FontEntrySource {
    StringView name;
    ObjectHandle face;
    int32 subFace = 0;
};

// owner 안의 typeface 끝에 entry를 차례로 더한다. 오류: 이름 등록, 할당, 참조 설정의 오류.
Result<void> AddFontEntries(ObjectRegistry& objects, const ObjectAccessContext& access,
                            ObjectHandle owner, TypefaceDesc& typeface,
                            Span<const FontEntrySource> entries) noexcept;

// font에 ranges를 맡는 보조 typeface name을 더한다. owner는 font를 빌린 것이다. 오류: 객체 생성,
// 할당, 참조 설정의 오류.
//
// 사용 예:
//   const FontEntrySource arabic[] = {{"Regular", face}};
//   auto added = AddFontSubTypeface(objects, access, font, owner, "Arabic", ranges, arabic);
Result<void> AddFontSubTypeface(ObjectRegistry& objects, const ObjectAccessContext& access,
                                ObjectHandle font, Font& owner, StringView name,
                                Span<const text::CodePointRange> ranges,
                                Span<const FontEntrySource> entries) noexcept;

} // namespace rocks::ui

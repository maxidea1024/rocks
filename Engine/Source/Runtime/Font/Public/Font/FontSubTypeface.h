#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Font/FontCodePointRange.h>
#include <Font/TypefaceDesc.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks {

// 특정 문자 구간에 쓰는 typeface다(UE FCompositeSubFont — Docs/Design/Font 4.3.1절). Font 안의
// 객체(Outer = Font)이고 CompositeFontDesc::subTypefaces에 넣는다.
//
// 예(한국어에서만 한글을 다른 글꼴로): characterRanges = [{0xAC00, 0xD7A3}], cultures = ["ko"]
//
// 구간이 겹치면 좁은 구간이 이기고, 너비가 같으면 앞의 typeface가 이긴다.
ROCKS_CLASS()
class ROCKS_FONT_API FontSubTypeface final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit FontSubTypeface(Allocator& allocator) noexcept
        : typeface(allocator), characterRanges(allocator), cultures(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          editorName(allocator)
#endif
    {
    }

    ROCKS_PROPERTY(Edit, Category = "Sub Typeface") TypefaceDesc typeface;
    // 기본 글꼴과 크기를 맞추는 배율이다.
    ROCKS_PROPERTY(Edit, Category = "Sub Typeface", Min = 0, ExclusiveMin)
    float scalingFactor = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Sub Typeface") Array<FontCodePointRange> characterRanges;
    // 이 언어(와 그 하위)에서만 쓴다. 이 언어에서는 언어를 적지 않은 typeface보다 먼저 본다.
    // 비면 모든 언어에서 쓴다. 예: "ko", "zh-Hant".
    ROCKS_PROPERTY(Edit, Category = "Sub Typeface",
                   Help = "Cultures this typeface is limited to. Leave empty to use it for every "
                          "culture.")
    Array<Name> cultures;
#if ROCKS_WITH_EDITOR_DATA
    // 편집기에 보이는 이름이다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Sub Typeface", DisplayName = "Name")
    String editorName;
#endif
};

} // namespace rocks

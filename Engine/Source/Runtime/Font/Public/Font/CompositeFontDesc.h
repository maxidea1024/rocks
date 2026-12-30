#pragma once

#include <Core/Memory/Allocator.h>
#include <Font/FallbackFontDesc.h>
#include <Font/FontSubTypeface.h>
#include <Font/TypefaceDesc.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>

namespace rocks {

// 저장하는 조합 글꼴이다(UE FCompositeFont — Docs/Design/Font 4.3.1절). 글자마다 보조 typeface →
// 기본 typeface → fallback typeface 순서로 face를 찾는다.
ROCKS_STRUCT()
struct CompositeFontDesc {
    ROCKS_GENERATED_BODY()

    explicit CompositeFontDesc(Allocator& allocator) noexcept
        : defaultTypeface(allocator), fallbackTypeface(allocator), subTypefaces(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Composite Font") TypefaceDesc defaultTypeface;
    ROCKS_PROPERTY(Edit, Category = "Composite Font") FallbackFontDesc fallbackTypeface;
    ROCKS_PROPERTY(Edit, Category = "Composite Font") ObjectRefArray<FontSubTypeface> subTypefaces;
    // 켜면 줄 높이를 정할 때 face의 ascent·descent 재정의를 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Composite Font",
                   DisplayName = "Enable Ascent and Descent Override",
                   Help = "Use the ascent and descent overrides of the font faces.")
    bool enableAscentDescentOverride = true;
};

} // namespace rocks

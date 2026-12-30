#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Memory/Allocator.h>
#include <Font/FontCharacter.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>
#include <Texture/Texture.h>

namespace rocks {

// 미리 구운 글꼴의 문자 표와 페이지다(UE UFont의 Offline 필드 — Docs/Design/Font 4.3.2절). 글꼴
// 임포트가 만든다.
ROCKS_STRUCT()
struct PrebakedFontData {
    ROCKS_GENERATED_BODY()

    explicit PrebakedFontData(Allocator& allocator) noexcept
        : characters(allocator), pages(allocator), codePointMap(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Prebaked Font") Array<FontCharacter> characters;
    // 페이지 텍스처다. Font 옆의 다른 패키지다.
    ROCKS_PROPERTY(DisplayOnly, Category = "Prebaked Font") ObjectRefArray<Texture2D> pages;
    // code point → characters의 번호다. 비면 code point가 곧 번호다.
    ROCKS_PROPERTY() OrderedMap<uint32, uint16> codePointMap;

    ROCKS_PROPERTY(Edit, Category = "Prebaked Font") float emScale = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Prebaked Font") float ascent = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Prebaked Font") float descent = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Prebaked Font") float leading = 0.0f;
    // 문자 사이에 늘 더하는 간격(화소)이다.
    ROCKS_PROPERTY(Edit, Category = "Prebaked Font") int32 kerning = 0;
};

} // namespace rocks

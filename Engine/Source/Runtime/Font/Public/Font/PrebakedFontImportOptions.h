#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Font/FontCodePointRange.h>
#include <Font/FontBoxExtension.h>
#include <Font/FontEnums.h>
#include <Font/FontPagePadding.h>
#include <Meta/Annotations.h>

namespace rocks {

// 미리 구운 글꼴을 만드는 설정이다(UE FFontImportOptionsData — Docs/Design/Font 16.3절). 임포터
// prebaked_font의 옵션이고 임포트 기록에 남는다. 글꼴 파일과 문자 파일은 임포트 원본이라 여기에
// 없다. 기본값은 UE와 같다.
//
// Min·Max는 편집 칸의 범위다. 명령과 기록에서 온 값은 지켜지지 않으므로 임포터가 다시 본다.
ROCKS_STRUCT()
struct PrebakedFontImportOptions {
    ROCKS_GENERATED_BODY()

    explicit PrebakedFontImportOptions(Allocator& allocator) noexcept
        : characters(allocator), unicodeRanges(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Source", Min = 0, Max = 65535,
                   Help = "Which font of a collection file (ttc or otc) to bake.")
    int32 subFaceIndex = 0;

    ROCKS_PROPERTY(Edit, Category = "Glyphs", Min = 1, Max = 1024,
                   Help = "Height of the font in pixels.")
    int32 height = 16;
    ROCKS_PROPERTY(Edit, Category = "Glyphs") bool antialiasing = true;
    ROCKS_PROPERTY(Edit, Category = "Glyphs") bool bold = false;
    ROCKS_PROPERTY(Edit, Category = "Glyphs") bool italic = false;
    ROCKS_PROPERTY(Edit, Category = "Glyphs") bool underline = false;
    ROCKS_PROPERTY(Edit, Category = "Glyphs",
                   Help = "Store only the glyph mask. The color comes from the text that uses the "
                          "font.")
    bool alphaOnly = false;
    ROCKS_PROPERTY(Edit, Category = "Glyphs")
    LinearColor foregroundColor{1.0f, 1.0f, 1.0f, 1.0f};
    ROCKS_PROPERTY(Edit, Category = "Glyphs") bool dropShadow = false;

    // 굽는 문자는 characters, unicodeRanges, 문자 파일의 합이다. 셋이 모두 비었거나,
    // includeAsciiRange가 켜졌고 characters가 비었으면 characterSet의 기본 구간을 더한다(16.4절).
    ROCKS_PROPERTY(Edit, Category = "Characters")
    FontImportCharacterSet characterSet = FontImportCharacterSet::Default;
    ROCKS_PROPERTY(Edit, Category = "Characters",
                   Help = "Characters to bake. If this isn't empty, the ASCII range isn't added.")
    String characters;
    ROCKS_PROPERTY(Edit, Category = "Characters") Array<FontCodePointRange> unicodeRanges;
    ROCKS_PROPERTY(Edit, Category = "Characters") bool printableOnly = false;
    ROCKS_PROPERTY(Edit, Category = "Characters", DisplayName = "Include ASCII Range")
    bool includeAsciiRange = true;

    ROCKS_PROPERTY(Edit, Category = "Pages", Min = 4, Max = 8192) int32 pageWidth = 256;
    ROCKS_PROPERTY(Edit, Category = "Pages", Min = 4, Max = 8192) int32 pageMaxHeight = 256;
    ROCKS_PROPERTY(Edit, Category = "Pages") FontPagePadding padding;
    ROCKS_PROPERTY(Edit, Category = "Pages") FontBoxExtension extendBox;
    ROCKS_PROPERTY(Edit, Category = "Pages", Min = -1024, Max = 1024,
                   Help = "Extra space between characters in pixels.")
    int32 kerning = 0;

    ROCKS_PROPERTY(Edit, Category = "Distance Field",
                   Help = "Store distance fields in the pages instead of glyph masks.")
    bool distanceFieldAlpha = false;
    ROCKS_PROPERTY(Edit, Category = "Distance Field", EnableIf = "distanceFieldAlpha", Min = 2,
                   Max = 64,
                   Help = "How much larger the glyphs are drawn before the distance fields are "
                          "made. Rounded up to a power of two.")
    int32 distanceFieldScale = 16;
    ROCKS_PROPERTY(Edit, Category = "Distance Field", EnableIf = "distanceFieldAlpha", Min = 0,
                   Max = 4)
    float distanceFieldScanRadiusScale = 1.0f;
};

} // namespace rocks

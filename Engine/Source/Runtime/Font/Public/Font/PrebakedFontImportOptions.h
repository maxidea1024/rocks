#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Font/FontCodePointRange.h>
#include <Font/FontBoxExtension.h>
#include <Font/FontEnums.h>
#include <Font/FontFace.h>
#include <Font/FontPagePadding.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// 미리 구운 글꼴을 만드는 설정이다(UE FFontImportOptionsData — Docs/Design/Font 5.2절). 다시
// 임포트할 때 쓰려고 Font에 저장하고 쿠킹한 에셋에는 남기지 않는다. 기본값은 UE와 같다.
ROCKS_STRUCT()
struct PrebakedFontImportOptions {
    ROCKS_GENERATED_BODY()

    explicit PrebakedFontImportOptions(Allocator& allocator) noexcept
        : face(allocator), sourceFile(allocator), characters(allocator), unicodeRanges(allocator),
          charactersFile(allocator) {
    }

    // 굽는 글꼴이다. face가 비면 sourceFile을 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Source") SoftObjectRef<FontFace> face;
    ROCKS_PROPERTY(Edit, Category = "Source") String sourceFile;
    ROCKS_PROPERTY(Edit, Category = "Source", Min = 0) int32 subFaceIndex = 0;

    ROCKS_PROPERTY(Edit, Category = "Glyphs", Min = 0, ExclusiveMin,
                   Help = "Height of the font in pixels.")
    float height = 16.0f;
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

    // 굽는 문자는 아래 칸들이 고른 것의 합이다.
    ROCKS_PROPERTY(Edit, Category = "Characters")
    FontImportCharacterSet characterSet = FontImportCharacterSet::Default;
    ROCKS_PROPERTY(Edit, Category = "Characters",
                   Help = "Characters to bake in addition to the character set.")
    String characters;
    ROCKS_PROPERTY(Edit, Category = "Characters") Array<FontCodePointRange> unicodeRanges;
    // 이 파일에 나온 문자를 모두 굽는다.
    ROCKS_PROPERTY(Edit, Category = "Characters") String charactersFile;
    ROCKS_PROPERTY(Edit, Category = "Characters") bool printableOnly = false;
    ROCKS_PROPERTY(Edit, Category = "Characters", DisplayName = "Include ASCII Range")
    bool includeAsciiRange = true;

    ROCKS_PROPERTY(Edit, Category = "Pages", Min = 1) int32 pageWidth = 256;
    ROCKS_PROPERTY(Edit, Category = "Pages", Min = 1) int32 pageMaxHeight = 256;
    ROCKS_PROPERTY(Edit, Category = "Pages") FontPagePadding padding;
    ROCKS_PROPERTY(Edit, Category = "Pages") FontBoxExtension extendBox;
    ROCKS_PROPERTY(Edit, Category = "Pages", Help = "Extra space between characters in pixels.")
    int32 kerning = 0;

    ROCKS_PROPERTY(Edit, Category = "Distance Field",
                   Help = "Store distance fields in the pages instead of glyph masks.")
    bool distanceFieldAlpha = false;
    ROCKS_PROPERTY(Edit, Category = "Distance Field", EnableIf = "distanceFieldAlpha", Min = 2,
                   Help = "How much larger the glyphs are drawn before the distance fields are "
                          "made. Rounded up to a power of two.")
    int32 distanceFieldScale = 16;
    ROCKS_PROPERTY(Edit, Category = "Distance Field", EnableIf = "distanceFieldAlpha", Min = 0,
                   Max = 4)
    float distanceFieldScanRadiusScale = 1.0f;
};

} // namespace rocks

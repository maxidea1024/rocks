#pragma once

#include <AssetRuntime/BulkData.h>
#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Font/FontDistanceFieldSettings.h>
#include <Font/FontEnums.h>
#include <Meta/Annotations.h>

namespace rocks {

// 글꼴 파일(ttf·otf·ttc·otc) 하나와 그 래스터 설정이다(Docs/Design/Font 4.2절, UE 5.8 UFontFace).
// TTC·OTC는 한 파일에 하위 face가 여럿이고 Font의 entry가 번호로 고른다. 글자를 쓰는 쪽은 이것을
// 바로 쓰지 않고 Font를 쓴다.
//
// 글꼴 파일을 임포트해 만든다(FontTools의 FontFaceImporter). 임포터는 sourceData와 subFaceCount만
// 채우고, 나머지는 사용자의 설정이라 재임포트해도 남는다.
//
// 사용 예:
//   face.loadingPolicy = FontLoadingPolicy::Stream;   // 큰 CJK 글꼴
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다.
ROCKS_CLASS()
class ROCKS_FONT_API FontFace final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit FontFace(Allocator& allocator) noexcept {
        (void)allocator;
    }

    ROCKS_PROPERTY(Edit, Category = "Font Face", Help = "How glyph outlines are fitted to pixels.")
    FontHinting hinting = FontHinting::Default;
    ROCKS_PROPERTY(Edit, Category = "Font Face",
                   Help = "How the font file is loaded at runtime. Stream keeps only the parts in "
                          "use in memory and suits large fonts.")
    FontLoadingPolicy loadingPolicy = FontLoadingPolicy::LazyLoad;
    ROCKS_PROPERTY(Edit, Category = "Font Face", Advanced,
                   Help = "Where the line height comes from.")
    FontLayoutMethod layoutMethod = FontLayoutMethod::Metrics;

    // 재정의 값의 단위는 글꼴 단위다(UE와 같다).
    ROCKS_PROPERTY(Edit, Category = "Font Face", Advanced)
    bool overrideAscent = false;
    ROCKS_PROPERTY(Edit, Category = "Font Face", Advanced, ShowIf = "overrideAscent", Min = -100,
                   Max = 100)
    int32 ascentOverride = 0;
    ROCKS_PROPERTY(Edit, Category = "Font Face", Advanced)
    bool overrideDescent = false;
    ROCKS_PROPERTY(Edit, Category = "Font Face", Advanced, ShowIf = "overrideDescent", Min = -100,
                   Max = 100)
    int32 descentOverride = 0;

    ROCKS_PROPERTY(Edit, Category = "Font Face", Advanced, DisplayName = "Strikethrough Height",
                   Min = 0, Max = 100, Units = "Percentage",
                   Help = "Height of the strikethrough line as a percentage of the font height.")
    int32 strikeHeightPercent = 60;

    ROCKS_PROPERTY(Edit, Category = "Distance Field") FontDistanceFieldSettings distanceField;

    // 원본 파일의 byte 그대로다. 서버 쿠킹에서는 비어 있다(5.4절).
    ROCKS_PROPERTY() BulkDataRef sourceData;

#if ROCKS_WITH_EDITOR_DATA
    // 원본에 든 하위 face의 수다. 임포터가 채운다. 0이면 모른다(원본이 없다).
    ROCKS_PROPERTY(EditorOnly, Edit, ReadOnly, Category = "Font Face", DisplayName = "Face Count",
                   Help = "Number of faces in the font file.")
    int32 subFaceCount = 0;
#endif
};

} // namespace rocks

#pragma once

#include <Font/FontEnums.h>
#include <Meta/Annotations.h>

namespace rocks {

// 글꼴 파일을 임포트하는 옵션이다(Docs/Design/Font 14.4절). 새로 임포트할 때만 뜻이 있다.
// 재임포트는 Font를 만들지 않는다. 에셋 명령이 등록하는 이 모듈에 둔다.
ROCKS_STRUCT()
struct FontFaceImportOptions {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Import", DisplayName = "Create Font Asset",
                   Help = "Create a Font asset that uses the new font face.")
    FontCreateMode createFont = FontCreateMode::Yes;
    // 파일(ttc·otc)에 하위 face가 여럿일 때만 뜻이 있다. 끄면 첫 하위 face만 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Import", DisplayName = "One Typeface Entry per Face",
                   EnableIf = "createFont != FontCreateMode::No",
                   Help = "Add a typeface entry for every face of a font collection.")
    bool entryPerSubFace = false;
};

} // namespace rocks

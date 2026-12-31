#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <Font/FontFace.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>

namespace rocks {

// typeface의 이름 있는 face 하나다(UE FTypefaceEntry — Docs/Design/Font 4.3.1절). 예: "Bold".
// TypefaceDesc::entries의 원소로만 둔다.
ROCKS_STRUCT()
struct TypefaceEntryDesc {
    ROCKS_GENERATED_BODY()

    // 글자 스타일이 고르는 이름이다. 한 typeface 안에서 겹치지 않아야 한다.
    ROCKS_PROPERTY(Edit, Category = "Typeface") Name name;
    // 강한 참조다. 글꼴을 읽으면 face 에셋도 읽는다. 원본 byte를 언제 읽는지는 face의
    // loadingPolicy가 정한다.
    ROCKS_PROPERTY(Edit, Category = "Typeface") ObjectRef<FontFace> face;
    // TTC·OTC 안의 번호다. 하위 face가 하나면 0이다.
    ROCKS_PROPERTY(Edit, Category = "Typeface", Min = 0) int32 subFaceIndex = 0;
};

} // namespace rocks

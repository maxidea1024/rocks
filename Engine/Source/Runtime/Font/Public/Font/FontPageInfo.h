#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Hash/ContentHash.h>
#include <Meta/Annotations.h>

namespace rocks {

// 미리 구운 글꼴의 페이지 하나를 구웠을 때의 크기와 내용이다(Docs/Design/Font 16.3절).
//
// 문자 칸은 이 크기의 화소로 적혀 있다. 그리는 쪽은 UV를 이 크기로 나눈다. 쿠킹한 텍스처의 크기로
// 나누면 최대 크기나 LOD 설정이 페이지를 줄였을 때 모든 글자가 어긋난다.
//
// 사용 예:
//   const float u = static_cast<float>(character.startU) / static_cast<float>(info.width);
ROCKS_STRUCT()
struct FontPageInfo {
    ROCKS_GENERATED_BODY()

    // 화소 수다. 바른 글꼴이면 1 이상이다.
    ROCKS_PROPERTY(DisplayOnly, Category = "Font Page") int32 width = 0;
    ROCKS_PROPERTY(DisplayOnly, Category = "Font Page") int32 height = 0;
#if ROCKS_WITH_EDITOR_DATA
    // 구운 원본 화소의 해시다. 페이지는 다른 패키지라, 글꼴을 복제한 뒤 원본을 다시 구우면 사본의
    // 문자 표가 틀린 자리를 가리킨다. ValidateFont가 이 값으로 알아낸다. 모두 0이면 모르는 것이다.
    ROCKS_PROPERTY(EditorOnly) ContentHash sourceHash {};
#endif

    friend bool operator==(const FontPageInfo&, const FontPageInfo&) noexcept = default;
};

} // namespace rocks

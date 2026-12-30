#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

// 글꼴 typeface다(UE 기본 합성 글꼴의 TypefaceFontName — LegacySlateFontInfoCache.cpp 111–122행).
// 문자열 대신 열거라 스타일이 이름 수명을 갖지 않는다. 아래에 없는 이름(글꼴 에셋이 정한 이름)은
// FindOrAddTypeface가 번호를 준다(Docs/Design/UiToolkit 53.21.3절).
enum class Typeface : uint16 {
    Regular,
    Medium,
    Light,
    VeryLight,
    Bold,
    Black,
    Italic,
    BoldItalic,
    BlackItalic,
    BoldCondensed,
    BoldCondensedItalic,
    Mono,
    // 이름을 정하지 않는다(UE의 None). 이름으로 찾지 않고 조합 글꼴의 첫 entry를 쓴다.
    First
};

// typeface의 조합 글꼴 이름이다(UE TypefaceFontName 값 그대로 — "Regular"·"BoldCondensed"·"Mono"
// 등). First는 빈 문자열이다. 돌려주는 문자열은 프로세스가 끝날 때까지 산다. 어느 스레드에서나
// 부른다.
ROCKS_UICORE_API StringView TypefaceName(Typeface typeface) noexcept;

// name의 typeface다. 열거자의 이름이면 그 값이고, None(빈 문자열도)이면 First다. 그 밖의 이름은
// 프로세스의 이름 테이블에 넣고 번호를 준다. 같은 이름은 늘 같은 값이다(Name처럼 ASCII 대소문자를
// 가리지 않는다). 테이블은 줄지 않으므로 글꼴 에셋이나 위젯에 저장된 이름에만 쓴다. 번호는 실행마다
// 다르다 — 저장할 때는 이름을 저장한다. 어느 스레드에서나 부른다.
//
// 오류: 잘못된 UTF-8은 InvalidArgument, 번호를 다 썼으면 CapacityExceeded, 할당 실패는
// OutOfMemory다. 실패하면 테이블은 그대로다.
//
// 사용 예:
//   auto heading = ui::FindOrAddTypeface("Heading");
//   const ui::FontStyle font{.typeface = heading.Value(), .size = 24, .font = titleFontKey};
ROCKS_UICORE_API Result<Typeface> FindOrAddTypeface(StringView name) noexcept;

} // namespace rocks::ui

#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <TextLayout/FontTypes.h>

namespace rocks {

// 이름이 없거나 하나뿐인 entry의 이름이다.
inline constexpr StringView DefaultFontEntryName = "Default";

// 하위 face마다 typeface entry의 이름을 하나씩 out에 둔다(Docs/Design/Font 14.4절). style
// 이름이고, 겹치는 style이 있으면 모두 "family style"이다. 그래도 겹치면 뒤의 것에 " 2"부터 번호를
// 붙인다. 겹침은 Name과 같은 규칙(ASCII 대소문자 무시)으로 본다. 오류: 할당 실패.
//
// ROCKS_FONTTOOLS_API는 모듈 시험이 직접 부르기 위한 것이다.
ROCKS_FONTTOOLS_API Result<void> MakeFontEntryNames(Span<const text::FontFaceInfo> faces,
                                                    Array<String>& out) noexcept;

} // namespace rocks

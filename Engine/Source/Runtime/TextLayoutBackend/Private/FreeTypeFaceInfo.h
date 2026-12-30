#pragma once

#include <Core/Result.h>
#include <TextLayout/FontTypes.h>
#include <freetype/freetype.h>

namespace rocks::text::detail {

// 연 face의 정보를 out에 채운다. 오류: 글을 옮기는 할당 실패.
Result<void> ReadFreeTypeFaceInfo(FT_Face face, FontFaceInfo& out) noexcept;

} // namespace rocks::text::detail

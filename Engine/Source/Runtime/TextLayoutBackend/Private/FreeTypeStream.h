#pragma once

#include "FreeTypeLibrary.h"

#include <Core/Result.h>
#include <TextLayout/FontFaceData.h>
#include <freetype/freetype.h>
#include <freetype/ftsystem.h>

namespace rocks::text::detail {

// data의 하위 face index를 연다(−1이면 FreeType 규약대로 하위 face 수만 아는 face다). Stream
// 자료면 stream을 채워 필요한 범위만 읽고, 그 밖은 전체 byte를 읽어 연다. data와 stream은 돌려준
// face를 FT_Done_Face할 때까지 그 자리에 있어야 한다.
//
// 오류: 글꼴이 아니거나 index가 범위 밖이면 InvalidArgument(원본 오류를 로그), 메모리 부족은
// OutOfMemory, 자료를 읽지 못하면 그 오류다. 열면서 읽기 오류나 메모리 부족이 있었으면 FreeType이
// 성공했거나 다른 오류를 냈다고 해도 그 오류다.
Result<FT_Face> OpenFreeTypeFace(FreeTypeLibrary& library, const FontFaceData& data, FT_Long index,
                                 FT_StreamRec& stream) noexcept;

} // namespace rocks::text::detail

#pragma once

#include <Core/Error.h>
#include <freetype/freetype.h>
#include <freetype/fterrors.h>

namespace rocks::text::detail {

// 로그에 남길 FreeType 오류 글자다(정적 수명).
inline const char* FreeTypeErrorText(FT_Error error) noexcept {
    const char* text = FT_Error_String(error);
    return text != nullptr ? text : "unknown FreeType error";
}

// FreeType 오류의 코드다. 메모리 부족은 다시 시도할 수 있으므로 OutOfMemory로 구분하고, 그 밖은
// 호출의 뜻에 맞는 otherwise다. Could_Not_Find_Context는 TrueType hinting 문맥의 할당이 실패한
// 것이다(ttobjs.c tt_size_init_bytecode — FreeType이 이 자리에서만 낸다).
constexpr ErrorCode FreeTypeErrorCode(FT_Error error, ErrorCode otherwise) noexcept {
    const FT_Error base = FT_ERROR_BASE(error);
    return base == FT_Err_Out_Of_Memory || base == FT_Err_Could_Not_Find_Context
               ? ErrorCode::OutOfMemory
               : otherwise;
}

} // namespace rocks::text::detail

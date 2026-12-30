#pragma once

#include <Core/Text/StringView.h>

namespace rocks::sparks {

// bytecode 모듈과 선언 묶음의 머리에 적는 compiler version이다(형식·코드 생성이 바뀌면 올린다).
inline constexpr StringView SparksCompilerVersion = "sparks 0.4.0";

} // namespace rocks::sparks

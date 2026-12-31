#pragma once

#include <Core/Text/StringView.h>

namespace rocks::sparks {

// bytecode 모듈과 선언 묶음의 머리에 적는 compiler version이다. 형식이나 코드 생성이 바뀌면 올린다.
// 구운 레벨·prefab의 키에도 들어가므로(ScriptClassKeys), 올리면 Sparks 클래스를 쓰는 것이 다시
// 구워진다.
inline constexpr StringView SparksCompilerVersion = "sparks 0.8.0";

} // namespace rocks::sparks

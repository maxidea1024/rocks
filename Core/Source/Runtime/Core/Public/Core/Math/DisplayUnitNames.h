#pragma once

#include <Core/Math/DisplayUnit.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

// unit의 정규 이름(열거자 이름 — 지정자 값과 같은 철자)이다. None은 빈 문자열, 범위 밖 값은
// "Unknown"이다.
ROCKS_CORE_API StringView DisplayUnitName(DisplayUnit unit) noexcept;

// 정규 이름(대소문자 구분 — 지정자 값은 정규형이다)을 단위로 바꾼다. 빈 문자열·None 철자·모르는
// 이름은 NotFound다. UE는 약어·대소문자 무시도 받지만(UnitConversion.cpp:690-706) Rocks 지정자는
// 정규 이름만 받는다(약어 대응은 이관 기록 — EditorMetadata 2.4절).
ROCKS_CORE_API Result<DisplayUnit> ParseDisplayUnit(StringView name) noexcept;

} // namespace rocks

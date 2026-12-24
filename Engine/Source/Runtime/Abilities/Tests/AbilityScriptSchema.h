#pragma once

#include <Core/Text/StringView.h>

namespace rocks::ability_test {

// 능력을 쓰는 Sparks에 보이는 것이다. 생성한 schema와 같고 쓰지 않는 멤버만 뺐다. 글자의 @{...}는
// ExpandSchema가 안정 ID로 바꾼다.
StringView AbilityScriptSchema() noexcept;

} // namespace rocks::ability_test

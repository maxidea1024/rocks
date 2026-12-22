#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks {

// SaveGame 모듈의 로그 범주다. 저장 폴더의 전체 경로는 사용자 이름이 들어갈 수 있어 넣지 않는다.
inline constexpr LogCategory LogSaveGame{"SaveGame"};

} // namespace rocks

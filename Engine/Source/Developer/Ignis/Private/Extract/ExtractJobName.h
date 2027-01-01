#pragma once

#include "ExtractJobKind.h"

#include <Core/Text/StringView.h>

namespace rocks::bake_extract {

// 보고에 쓰는 이름이다("ReadMesh" 등, LightBakeGameThreadJob::name). 프로그램이 끝날 때까지 산다.
StringView ExtractJobName(ExtractJobKind kind) noexcept;

} // namespace rocks::bake_extract

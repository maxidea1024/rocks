#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>

namespace rocks {

// Level의 굽기 중간 파일과 굽기 잠금(LevelBakeLock)을 두는 폴더다:
// `<intermediateDirectory>/Ignis/<Level id>`(Docs/Design/Ignis 14.16.4절). 폴더를 만들지는 않는다.
// 실패: OutOfMemory.
ROCKS_LEVELASSETSEDITOR_API Result<String> LevelBakeDirectory(StringView intermediateDirectory,
                                                              AssetId level) noexcept;

} // namespace rocks

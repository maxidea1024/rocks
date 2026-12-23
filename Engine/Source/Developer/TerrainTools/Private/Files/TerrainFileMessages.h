#pragma once

#include <Core/Error.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <TerrainTools/Files/TerrainFileReport.h>

namespace rocks {

// 형식들이 함께 쓰는 까닭이다(Docs/Design/Terrain 7.9.5절).
struct TerrainFileMessages {
    // 까닭에 보이는 이름이다: path의 마지막 부분. 나누지 못하면 path 그대로다.
    static Text FileName(StringView path) noexcept;

    // 파일을 읽는 함수의 오류를 까닭으로 바꾼다.
    static TerrainFileReport ReadFailed(StringView path, ErrorCode error) noexcept;
    static TerrainFileReport NotFound(StringView path) noexcept;
    static TerrainFileReport Corrupt(StringView path) noexcept;
    static TerrainFileReport TooLarge(StringView path) noexcept;
    static TerrainFileReport OutOfMemory() noexcept;
};

} // namespace rocks

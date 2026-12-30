#pragma once

#include <Core/Error.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <TerrainTools/Files/TerrainFileReport.h>

namespace rocks {

// 파일을 읽거나 쓰지 못한 까닭의 글이다(Docs/Design/Terrain 7.9.5절). 이 모듈의 형식과 다른 모듈이
// 더하는 형식이 같은 말로 알린다.
//
// 사용 예:
//   if (!Decode(bytes)) { return TerrainFileMessages::Corrupt(path); }
struct ROCKS_TERRAINTOOLS_API TerrainFileMessages {
    // 까닭에 보이는 이름이다: path의 마지막 부분. 나누지 못하면 path 그대로다.
    static Text FileName(StringView path) noexcept;

    // 파일을 읽는 함수의 오류를 까닭으로 바꾼다.
    static TerrainFileReport ReadFailed(StringView path, ErrorCode error) noexcept;
    // 파일을 쓰는 함수의 오류를 까닭으로 바꾼다.
    static TerrainFileReport WriteFailed(StringView path, ErrorCode error) noexcept;
    // 등록되지 않은 형식이다(Unsupported).
    static TerrainFileReport UnknownFormat(StringView path) noexcept;
    // 쓸 수 없는 형식이다(Unsupported).
    static TerrainFileReport NotWritable(StringView path) noexcept;
    static TerrainFileReport NotFound(StringView path) noexcept;
    static TerrainFileReport Corrupt(StringView path) noexcept;
    static TerrainFileReport TooLarge(StringView path) noexcept;
    static TerrainFileReport OutOfMemory() noexcept;
};

} // namespace rocks

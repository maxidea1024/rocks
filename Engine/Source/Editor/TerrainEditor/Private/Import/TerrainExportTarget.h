#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Text/StringView.h>

namespace rocks {

class TerrainFileFormat;

// 한 번에 내보낼 파일 하나와 그 형식이다(HasTerrainExportClash). 둘 다 빌리고, 형식은 null이
// 아니다.
struct TerrainExportTarget {
    StringView path;
    const TerrainFileFormat* format = nullptr;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

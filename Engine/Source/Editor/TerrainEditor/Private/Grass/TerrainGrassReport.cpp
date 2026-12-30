// 만들지 못한 grass map의 까닭(Docs/Design/Terrain 6.8.2절 명령, 6.8.5절 메뉴).
#include "TerrainGrassReport.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

StringView TerrainGrassOutdatedText(TerrainGrassOutdated::Reason reason) noexcept {
    switch (reason) {
    case TerrainGrassOutdated::Reason::Hidden:
        return "its terrain is hidden";
    case TerrainGrassOutdated::Reason::Material:
        return "its material has unsaved changes or cannot be read";
    case TerrainGrassOutdated::Reason::Failed:
        return "it could not be drawn, see the log";
    case TerrainGrassOutdated::Reason::NotBuilt:
        break;
    }

    return "it was not drawn yet";
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

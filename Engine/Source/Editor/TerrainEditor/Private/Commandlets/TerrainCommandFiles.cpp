// 지형 명령이 다루는 파일들의 이름(Docs/Design/Terrain 8.10.6절 TN8e4).
#include "TerrainCommandFiles.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Text/StringBuilder.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

Result<void> ListTerrainCommandFiles(StringView heightmap, Span<const TerrainCommandPair> weights,
                                     String& out) noexcept {
    const usize count = weights.Size() + (heightmap.IsEmpty() ? 0u : 1u);
    if (count == 0) {
        out.Clear();
        return Result<void>::Success();
    }

    constexpr usize TextBytes = 256;
    StringBuilder<TextBytes> text(TerrainAllocator());
    text.Append(heightmap.IsEmpty() ? weights[0].value : heightmap);
    if (count > 1) {
        text.AppendFormat(" and {} more", count - 1);
    }

    auto made = text.Status();
    return made ? out.TryAssign(text.View()) : Move(made);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

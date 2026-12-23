// 내보낼 파일의 경로(Docs/Design/Terrain 8.9.8절).
#include "TerrainExportPath.h"

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

namespace {

constexpr StringView ExportPathExtension("png");

} // namespace

Result<void> MakeTerrainExportPath(StringView file, String& out) noexcept {
    const auto extension = Path::Extension(file);
    if (file.IsEmpty() || !extension || !extension.Value().IsEmpty()) {
        return out.TryAssign(file);
    }

    auto named = Path::SetExtension(TerrainAllocator(), file, ExportPathExtension);
    return named ? out.TryAssign(named.Value().View()) : Result<void>::Failure(named.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

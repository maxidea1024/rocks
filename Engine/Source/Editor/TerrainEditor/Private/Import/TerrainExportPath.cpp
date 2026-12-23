// 내보낼 파일의 경로(Docs/Design/Terrain 8.9.8절).
#include "TerrainExportPath.h"

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainExportTarget.h"

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainFileFormat.h>

namespace rocks {

namespace {

constexpr StringView ExportPathExtension("png");

// target이 쓰는 파일을 비교할 모양으로 paths에 더한다.
Result<void> ExportPathsOf(const TerrainExportTarget& target, Array<String>& paths) noexcept {
    Array<String> written(TerrainAllocator());
    auto listed = target.format->Companions(target.path, written);
    String path(TerrainAllocator());
    if (listed) {
        listed = path.TryAssign(target.path);
    }

    if (listed) {
        listed = written.TryPushBack(Move(path));
    }

    for (usize index = 0; listed && index < written.Size(); ++index) {
        auto normalized = Path::Normalize(TerrainAllocator(), written[index].View());
        if (!normalized && normalized.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(normalized.Error());
        }

        // 풀 수 없는 경로는 친 그대로 견준다. 쓸 때 실패한다.
        listed = paths.TryPushBack(normalized ? Move(normalized.Value()) : Move(written[index]));
    }

    return listed;
}

} // namespace

Result<void> MakeTerrainExportPath(StringView file, String& out) noexcept {
    const auto extension = Path::Extension(file);
    if (file.IsEmpty() || !extension || !extension.Value().IsEmpty()) {
        return out.TryAssign(file);
    }

    auto named = Path::SetExtension(TerrainAllocator(), file, ExportPathExtension);
    return named ? out.TryAssign(named.Value().View()) : Result<void>::Failure(named.Error());
}

Result<bool> HasTerrainExportClash(Span<const TerrainExportTarget> targets) noexcept {
    Array<String> paths(TerrainAllocator());
    for (const TerrainExportTarget& target : targets) {
        const usize previous = paths.Size();
        if (auto listed = ExportPathsOf(target, paths); !listed) {
            return Result<bool>::Failure(listed.Error());
        }

        for (usize added = previous; added < paths.Size(); ++added) {
            for (usize index = 0; index < previous; ++index) {
                if (EqualsIgnoringAsciiCase(paths[added].View(), paths[index].View())) {
                    return Result<bool>::Success(true);
                }
            }
        }
    }

    return Result<bool>::Success(false);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

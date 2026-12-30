// 내보낼 파일의 경로(Docs/Design/Terrain 8.9.8절).
#include "TerrainExportPath.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainExportFiles.h"
#include "TerrainExportProblem.h"

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainFileFormat.h>

namespace rocks {

namespace {

constexpr StringView ExportPathExtension("png");

// format으로 file에 쓸 때의 파일들을 비교할 모양으로 paths에 더한다.
Result<void> ExportPathsOf(StringView file, const TerrainFileFormat& format,
                           Array<String>& paths) noexcept {
    Array<String> written(TerrainAllocator());
    auto listed = format.Companions(file, written);
    String path(TerrainAllocator());
    if (listed) {
        listed = path.TryAssign(file);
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

// file을 더했을 때의 까닭이다. 쓸 수 있으면 그 파일들을 paths에 더한다.
template <class TSample>
Result<TerrainExportProblem> ExportProblemOf(const TerrainSampleExport<TSample>& file,
                                             Array<String>& paths) noexcept {
    using Problem = Result<TerrainExportProblem>;
    if (file.path.IsEmpty()) {
        return Problem::Success(TerrainExportProblem::None);
    }

    if (!file.format || !file.format->CanWrite()) {
        return Problem::Success(TerrainExportProblem::UnknownFormat);
    }

    const usize previous = paths.Size();
    if (auto listed = ExportPathsOf(file.path.View(), *file.format.format, paths); !listed) {
        return Problem::Failure(listed.Error());
    }

    for (usize added = previous; added < paths.Size(); ++added) {
        for (usize index = 0; index < previous; ++index) {
            if (EqualsIgnoringAsciiCase(paths[added].View(), paths[index].View())) {
                return Problem::Success(TerrainExportProblem::Clash);
            }
        }
    }

    return Problem::Success(TerrainExportProblem::None);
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

Result<TerrainExportProblem> CheckTerrainExport(const TerrainExportFiles& files) noexcept {
    using Problem = Result<TerrainExportProblem>;
    Array<String> paths(TerrainAllocator());
    TerrainExportProblem first = TerrainExportProblem::None;
    // 형식이 먼저다. 겹침은 모두 본 뒤에 알린다.
    const auto check = [&](const auto& file) noexcept {
        const auto problem = ExportProblemOf(file, paths);
        if (problem && (first == TerrainExportProblem::None ||
                        problem.Value() == TerrainExportProblem::UnknownFormat)) {
            first = problem.Value();
        }

        return problem ? Result<void>::Success() : Result<void>::Failure(problem.Error());
    };
    for (const TerrainSampleExport<uint16>& file : files.heights) {
        if (auto checked = check(file); !checked) {
            return Problem::Failure(checked.Error());
        }
    }

    for (const TerrainSampleExport<uint8>& file : files.weights) {
        if (auto checked = check(file); !checked) {
            return Problem::Failure(checked.Error());
        }
    }

    return Problem::Success(first);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

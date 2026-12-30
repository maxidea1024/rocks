#include <EditorBackend/ProjectBuild/SparksProgramFile.h>
#include <EditorBackend/ProjectBuild/SparksSourceScan.h>
#include <EditorBackend/ProjectBuild/SparksTryoutPlan.h>

#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>

namespace rocks::editor {

Result<SparksTryoutState> PlanSparksTryout(platform::FileSystem& files, StringView projectDirectory,
                                           StringView projectName, StringView configuration,
                                           const SparksSourceScan* known,
                                           StringBuilderBase& programFile,
                                           SparksTryoutStep& failedStep) noexcept {
    programFile.Clear();
    SparksSourceScan scan;
    if (known != nullptr) {
        scan = *known;
    } else if (auto scanned = ScanSparksSources(files, projectDirectory, scan); !scanned) {
        failedStep = SparksTryoutStep::Scan;
        return Result<SparksTryoutState>::Failure(scanned.Error());
    }

    if (scan.packages == 0) {
        return Result<SparksTryoutState>::Success(SparksTryoutState::NoPackages);
    }

    if (auto made = SparksProgramFile(projectDirectory, projectName, configuration, programFile);
        !made) {
        failedStep = SparksTryoutStep::ProgramPath;
        return Result<SparksTryoutState>::Failure(made.Error());
    }

    platform::FileInfo info;
    const platform::FileStatus found =
        files.Stat(programFile.View().Data(), programFile.View().ByteCount(), info);
    if (found.code == platform::FileCode::NotFound) {
        return Result<SparksTryoutState>::Success(SparksTryoutState::NoProgram);
    }

    if (found && scan.newestModifiedTicks > info.modifiedTicks) {
        return Result<SparksTryoutState>::Success(SparksTryoutState::Stale);
    }

    return Result<SparksTryoutState>::Success(SparksTryoutState::Ready);
}

} // namespace rocks::editor

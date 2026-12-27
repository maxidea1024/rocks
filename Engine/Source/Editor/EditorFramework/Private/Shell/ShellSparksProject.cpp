#include "ShellSparksProject.h"

#include "ShellSparksCommands.h"
#include "ShellSparksEditScripts.h"
#include "ShellSparksSave.h"

#include <Core/Move.h>
#include <EditorBackend/ProjectBuild/SparksPackageFolders.h>
#include <EditorBackend/ProjectBuild/SparksSchemaFolders.h>
#include <EditorFramework/Shell/SparksProjectFolders.h>

namespace rocks::editor {

ShellSparksProject::ShellSparksProject(Allocator& allocator, const ShellTryoutScripts& scripts,
                                       ShellSparksEditScripts& editScripts) noexcept
    : scripts_(scripts), editScripts_(editScripts), changed_(allocator) {
    editScripts_.SetChangeListener(&ShellSparksProject::ProgramChanged, this);
}

ShellSparksProject::~ShellSparksProject() noexcept {
    editScripts_.SetChangeListener(nullptr, nullptr);
}

void ShellSparksProject::Connect(const ShellSparksSave* save, StringView sdkRoot) noexcept {
    save_ = save;
    sdkRoot_ = sdkRoot;
}

bool ShellSparksProject::IsCompileEnabled() const noexcept {
    return save_ != nullptr && save_->IsEnabled();
}

Text ShellSparksProject::CompileOffReason() const noexcept {
    return SparksCompileToolTip(save_ != nullptr ? save_->OffReason() : SparksSaveOffReason::Off,
                                Text());
}

Result<bool> ShellSparksProject::FindFolders(platform::FileSystem& files, SparksProjectFolders& out,
                                             String& problem) const noexcept {
    out.packages.Clear();
    out.schemas.Clear();
    problem.Clear();
    if (!IsCompileEnabled()) {
        return Result<bool>::Failure(ErrorCode::NotReady);
    }

    auto found = FindSparksSchemaFolders(files,
                                         {.projectDirectory = scripts_.projectDirectory,
                                          .projectName = scripts_.projectName,
                                          .configuration = scripts_.configuration,
                                          .sdkRoot = sdkRoot_},
                                         out.schemas, problem);
    if (found && found.Value()) {
        found = FindSparksPackageFolders(files, scripts_.projectDirectory, sdkRoot_, out.packages,
                                         problem);
    }

    if (!found || !found.Value()) {
        out.schemas.Clear();
    }

    return found;
}

void ShellSparksProject::ProgramChanged(void* context, SparksProgramChange change) noexcept {
    static_cast<ShellSparksProject*>(context)->changed_.Broadcast(change);
}

} // namespace rocks::editor

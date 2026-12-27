#include "ShellSparksProject.h"

#include "ShellSparksCommands.h"
#include "ShellSparksEditScripts.h"
#include "ShellSparksSave.h"

#include <EditorBackend/ProjectBuild/SparksPackageFolders.h>
#include <EditorBackend/ProjectBuild/SparksSchemaFolders.h>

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

SparksCompileState ShellSparksProject::CompileState() const noexcept {
    if (!IsCompileEnabled()) {
        return SparksCompileState::Off;
    }

    if (save_->IsAutoCompileSuspended()) {
        return SparksCompileState::Cancelled;
    }

    return !save_->IsDirty() && save_->LastResult() == ProjectRebuildState::Failed
               ? SparksCompileState::Failed
               : SparksCompileState::Ready;
}

Result<bool> ShellSparksProject::FindPackageFolders(platform::FileSystem& files, Array<String>& out,
                                                    String& problem) const noexcept {
    out.Clear();
    problem.Clear();
    if (scripts_.projectDirectory.IsEmpty()) {
        return Result<bool>::Failure(ErrorCode::NotReady);
    }

    return FindSparksPackageFolders(files, scripts_.projectDirectory, sdkRoot_, out, problem);
}

Result<bool> ShellSparksProject::FindSchemaFolders(platform::FileSystem& files, Array<String>& out,
                                                   String& problem) const noexcept {
    out.Clear();
    problem.Clear();
    if (!IsCompileEnabled()) {
        return Result<bool>::Failure(ErrorCode::NotReady);
    }

    return FindSparksSchemaFolders(files,
                                   {.projectDirectory = scripts_.projectDirectory,
                                    .projectName = scripts_.projectName,
                                    .configuration = scripts_.configuration,
                                    .sdkRoot = sdkRoot_},
                                   out, problem);
}

void ShellSparksProject::ProgramChanged(void* context, SparksProgramChange change) noexcept {
    static_cast<ShellSparksProject*>(context)->changed_.Broadcast(change);
}

} // namespace rocks::editor

#include "ShellPlugins.h"

#include <AssetDatabase/ToolPlugins.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <ModuleLoader/HostServices.h>

namespace rocks::editor {

ShellPlugins::~ShellPlugins() noexcept {
    if (services_ != nullptr) {
        (void)services_->Unregister(plugins_);
    }
}

Result<void> ShellPlugins::Open(const ProjectLayout& layout, HostServices& services) noexcept {
    if (auto resolved = ResolveToolPlugins(layout, plugins_); !resolved) {
        Log::Error(LogEditorFramework, "The plugins of the project could not be resolved: {Reason}",
                   plugins_.ErrorText());
        return resolved;
    }

    if (auto registered = services.Register(plugins_); !registered) {
        Log::Error(LogEditorFramework, "The plugin list could not be offered to modules ({Error})",
                   ErrorCodeName(registered.Error()));
        return Result<void>::Failure(registered.Error());
    }

    services_ = &services;
    return Result<void>::Success();
}

} // namespace rocks::editor

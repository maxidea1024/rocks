#include "CommandletCookScripts.h"

#include <AssetDatabase/ProjectLayout.h>
#include <AssetDatabase/ToolPlugins.h>
#include <Core/Move.h>
#include <Projects/ProjectPluginSet.h>

namespace rocks {

Result<void> BeginCommandletCookScripts(void* state, commandlet_host::EditSession& session,
                                        StringView programFile,
                                        config::ConfigContext* settings) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto& cookScripts = *static_cast<CommandletCookScripts*>(state);
    if (cookScripts.scripts) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    auto made = UniquePtr<ScriptCookScripts>::TryMake(cookScripts.allocator, cookScripts.allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    // 세션을 열 때 같은 플러그인을 이미 해석했다. 깨진 기술자는 거기서 이유와 함께 거절된다.
    ProjectPluginSet plugins;
    if (auto resolved = ResolveToolPlugins(session.layout, plugins); !resolved) {
        return resolved;
    }

    if (auto started = made.Value()->Start(
            programFile, session.layout.EngineDirectory(), session.layout.ConfigDirectory(),
            plugins, session.service->Index(), session.types.Types(), settings, session.hooks);
        !started) {
        return started;
    }

    cookScripts.scripts = Move(made.Value());
    cookScripts.cook.processors.level.SetScriptClassKeySource(cookScripts.scripts->KeySource());
    return Result<void>::Success();
}

void EndCommandletCookScripts(void* state) noexcept {
    auto& cookScripts = *static_cast<CommandletCookScripts*>(state);
    cookScripts.cook.processors.level.SetScriptClassKeySource(nullptr);
    cookScripts.scripts.Reset();
}

} // namespace rocks

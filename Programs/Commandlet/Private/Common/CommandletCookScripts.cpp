#include "CommandletCookScripts.h"

#include <AssetDatabase/ProjectLayout.h>
#include <Core/Move.h>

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

    if (auto started = made.Value()->Start(programFile, session.layout.EngineDirectory(),
                                           session.layout.ConfigDirectory(),
                                           session.service->Index(), session.types.Types(),
                                           settings, session.hooks);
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

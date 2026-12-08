#include "ShellAssets.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <ProductAssetHooks/ProductAssetHooks.h>

namespace rocks::editor {

ShellAssets::ShellAssets(Allocator& allocator, ModuleLoader& modules) noexcept
    : types_(allocator, modules), hooks_(allocator, types_.Types()), hookTokens_(allocator),
      session_(allocator), events_(allocator) {
}

Result<void> ShellAssets::Open(StringView projectDirectory) noexcept {
    if (auto started = types_.Start(); !started) {
        Log::Error(LogEditorFramework, "The asset type module {Module} could not start ({Error})",
                   types_.Module(), ErrorCodeName(started.Error()));
        return started;
    }

    if (auto registered = RegisterProductTypeHooks(nullptr, hooks_, hookTokens_); !registered) {
        Log::Error(LogEditorFramework,
                   "The product asset type hooks could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
        return registered;
    }

    EditorAssetSessionConfig config;
    config.projectRoot = projectDirectory;
    config.types = &types_.Types();
    config.names = &types_.Names();
    config.hooks = &hooks_;
    // 원인(배치·색인·휴지통)은 세션이 Error로 남긴다.
    if (auto opened = session_.Open(config); !opened) {
        Log::Error(LogEditorFramework, "The asset session could not be opened ({Error})",
                   ErrorCodeName(opened.Error()));
        return opened;
    }

    if (session_.IsEngineOnly()) {
        Log::Info(LogEditorFramework, "No project is open; only /Engine content is shown");
    } else {
        Log::Info(LogEditorFramework, "Opened the project at '{Path}'", session_.Layout().Root());
    }

    events_.Publish(session_.Revision());
    return Result<void>::Success();
}

void ShellAssets::Tick() noexcept {
    if (!session_.IsOpen()) {
        return;
    }

    session_.Tick();
    events_.Publish(session_.Revision());
}

} // namespace rocks::editor

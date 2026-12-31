#include <AssetDatabase/AssetTypeHookSetRegistry.h>

#include "AssetTypeHookLog.h"

#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>

ROCKS_DEFINE_HOST_SERVICE(rocks::AssetTypeHookSetRegistry)

namespace rocks {

AssetTypeHookSetRegistry::AssetTypeHookSetRegistry(Allocator& allocator) noexcept
    : sets_(allocator) {
}

Result<void> AssetTypeHookSetRegistry::Add(StringView name, AssetTypeHookSetFunction registerSet,
                                           void* state) noexcept {
    return sets_.Add(name, registerSet, state);
}

bool AssetTypeHookSetRegistry::Remove(StringView name) noexcept {
    return sets_.Remove(name);
}

Result<void>
AssetTypeHookSetRegistry::RegisterAll(AssetTypeHookTable& table,
                                      Array<AssetTypeHookRegistration>& tokens) const noexcept {
    for (const auto& entry : sets_.Entries()) {
        const usize before = tokens.Size();
        auto registered = entry.function(entry.state, table, tokens);
        if (registered) {
            continue;
        }

        // 반쯤 등록된 묶음을 남기지 않는다(토큰을 놓으면 표에서 빠진다).
        while (tokens.Size() > before) {
            (void)tokens.TryPopBack();
        }

        Log::Error(LogAssetTypeHook,
                   "The asset type hooks of the plugin set {Set} could not be registered ({Error})",
                   entry.name, StringView(ErrorCodeName(registered.Error())));
        return registered;
    }

    return Result<void>::Success();
}

Result<void> RegisterPluginTypeHooks(ModuleLoader& modules, AssetTypeHookTable& table,
                                     Array<AssetTypeHookRegistration>& tokens) noexcept {
    const auto* sets = modules.Services().Find<AssetTypeHookSetRegistry>();
    return sets != nullptr ? sets->RegisterAll(table, tokens) : Result<void>::Success();
}

} // namespace rocks

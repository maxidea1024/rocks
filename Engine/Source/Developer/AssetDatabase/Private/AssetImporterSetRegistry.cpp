#include <AssetDatabase/AssetImporterSetRegistry.h>

#include "AssetImportLog.h"

#include <AssetDatabase/AssetImporter.h>
#include <AssetDatabase/DisabledPluginImporters.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Projects/ProjectPluginSet.h>

ROCKS_DEFINE_HOST_SERVICE(rocks::AssetImporterSetRegistry)

namespace rocks {

namespace {

using ImporterSetEntry = PluginSetList<AssetImporterSetFunction>::Entry;

// 묶음 하나를 table에 등록한다. 실패하면 그 묶음의 임포터를 하나도 남기지 않고 Error로 남긴다.
Result<void> RegisterSet(const ImporterSetEntry& entry, AssetImporterTable& table,
                         Array<AssetImporterRegistration>& tokens) noexcept {
    const usize before = tokens.Size();
    auto registered = entry.function(entry.state, table, tokens);
    if (registered) {
        return registered;
    }

    // 반쯤 등록된 묶음을 남기지 않는다(토큰을 놓으면 표에서 빠진다).
    while (tokens.Size() > before) {
        (void)tokens.TryPopBack();
    }

    Log::Error(LogAssetImport,
               "The {Importers} importers could not be registered ({Error}); those files "
               "cannot be imported",
               entry.name, ErrorCodeName(registered.Error()));
    return registered;
}

// module을 가진 플러그인의 카탈로그 자리다. 없으면 IndexNone이다.
usize FindPluginOf(const PluginCatalog& catalog, StringView module) noexcept {
    for (usize index = 0; index < catalog.Count(); ++index) {
        const PluginDescriptor& plugin = catalog.At(index);
        for (usize at = 0; at < plugin.ModuleCount(); ++at) {
            if (plugin.Module(at).name == module) {
                return index;
            }
        }
    }

    return IndexNone;
}

bool IsEnabled(const ProjectPluginSet& plugins, usize catalogIndex) noexcept {
    for (usize index = 0; index < plugins.Count(); ++index) {
        if (plugins.Enabled().CatalogIndex(index) == catalogIndex) {
            return true;
        }
    }

    return false;
}

} // namespace

AssetImporterSetRegistry::AssetImporterSetRegistry(Allocator& allocator) noexcept
    : sets_(allocator) {
}

Result<void> AssetImporterSetRegistry::Add(StringView name, AssetImporterSetFunction registerSet,
                                           void* state) noexcept {
    return sets_.Add(name, registerSet, state);
}

bool AssetImporterSetRegistry::Remove(StringView name) noexcept {
    return sets_.Remove(name);
}

Result<void>
AssetImporterSetRegistry::RegisterAll(AssetImporterTable& table,
                                      Array<AssetImporterRegistration>& tokens) const noexcept {
    ErrorCode first = ErrorCode::None;
    for (const auto& entry : sets_.Entries()) {
        if (auto registered = RegisterSet(entry, table, tokens); !registered) {
            first = first == ErrorCode::None ? registered.Error() : first;
        }
    }

    return first == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(first);
}

Result<void> AssetImporterSetRegistry::RegisterEnabled(
    const ProjectPluginSet& plugins, AssetImporterTable& table,
    Array<AssetImporterRegistration>& tokens, DisabledPluginImporters& disabled) const noexcept {
    ErrorCode first = ErrorCode::None;
    for (const auto& entry : sets_.Entries()) {
        const usize owner = FindPluginOf(plugins.Catalog(), entry.name);
        if (owner == IndexNone || IsEnabled(plugins, owner)) {
            if (auto registered = RegisterSet(entry, table, tokens); !registered) {
                first = first == ErrorCode::None ? registered.Error() : first;
            }

            continue;
        }

        const PluginDescriptor& plugin = plugins.Catalog().At(owner);
        auto added =
            disabled.Add(plugin.Name(), plugin.FriendlyName(), entry.function, entry.state);
        if (!added && added.Error() == ErrorCode::OutOfMemory) {
            return added;
        }

        if (!added) {
            Log::Warning(LogAssetImport,
                         "The importers of the disabled plugin {Plugin} could not be listed "
                         "({Error})",
                         plugin.Name(), ErrorCodeName(added.Error()));
        }
    }

    return first == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(first);
}

} // namespace rocks

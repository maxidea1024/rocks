#include <AssetDatabase/AssetImporterSetRegistry.h>

#include "AssetImportLog.h"

#include <AssetDatabase/AssetImporter.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>

ROCKS_DEFINE_HOST_SERVICE(rocks::AssetImporterSetRegistry)

namespace rocks {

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
        const usize before = tokens.Size();
        auto registered = entry.function(entry.state, table, tokens);
        if (registered) {
            continue;
        }

        // 반쯤 등록된 묶음을 남기지 않는다(토큰을 놓으면 표에서 빠진다).
        while (tokens.Size() > before) {
            (void)tokens.TryPopBack();
        }

        Log::Error(LogAssetImport,
                   "The {Importers} importers could not be registered ({Error}); those files "
                   "cannot be imported",
                   entry.name, ErrorCodeName(registered.Error()));
        first = first == ErrorCode::None ? registered.Error() : first;
    }

    return first == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(first);
}

} // namespace rocks

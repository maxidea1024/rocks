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
    if (name.IsEmpty() || registerSet == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const Entry& entry : sets_) {
        if (entry.name == name) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return sets_.TryPushBack(Entry{name, registerSet, state});
}

bool AssetImporterSetRegistry::Remove(StringView name) noexcept {
    usize at = 0;
    while (at < sets_.Size() && sets_[at].name != name) {
        ++at;
    }

    if (at == sets_.Size()) {
        return false;
    }

    // 더한 순서를 지킨다(등록 순서가 파일 필터의 순서다).
    for (; at + 1 < sets_.Size(); ++at) {
        sets_[at] = sets_[at + 1];
    }

    (void)sets_.TryPopBack();
    return true;
}

Result<void>
AssetImporterSetRegistry::RegisterAll(AssetImporterTable& table,
                                      Array<AssetImporterRegistration>& tokens) const noexcept {
    ErrorCode first = ErrorCode::None;
    for (const Entry& entry : sets_) {
        const usize before = tokens.Size();
        auto registered = entry.registerSet(entry.state, table, tokens);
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

#include <GltfImporter/GltfImporterSet.h>

#include <Core/Move.h>

namespace rocks {

Result<void> RegisterGltfImporters(void* state, AssetImporterTable& table,
                                   Array<AssetImporterRegistration>& tokens) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto& set = *static_cast<GltfImporterSet*>(state);
    AssetImporter* importers[] = {&set.staticMesh, &set.skeletalMesh};
    for (AssetImporter* importer : importers) {
        auto token = table.Register(*importer);
        if (!token) {
            return Result<void>::Failure(token.Error());
        }

        if (auto kept = tokens.TryPushBack(rocks::Move(token.Value())); !kept) {
            return kept;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

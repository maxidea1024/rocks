#include <AssetDatabase/DerivedAssetGeneratorTable.h>
#include <AssetRuntime/DerivedAsset.h>

namespace rocks {

Result<void> DerivedAssetGeneratorTable::Add(const DerivedAssetGenerator& generator) noexcept {
    if (!IsDerivedAssetGeneratorName(generator.Name())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Find(generator.Name()) != nullptr ? Result<void>::Failure(ErrorCode::AlreadyExists)
                                             : generators_.TryPushBack(&generator);
}

const DerivedAssetGenerator* DerivedAssetGeneratorTable::Find(StringView name) const noexcept {
    for (const DerivedAssetGenerator* generator : generators_) {
        if (generator->Name() == name) {
            return generator;
        }
    }

    return nullptr;
}

} // namespace rocks

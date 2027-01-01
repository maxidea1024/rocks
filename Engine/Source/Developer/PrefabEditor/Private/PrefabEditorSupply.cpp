#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Object/ClassDefaults.h>
#include <Prefab/PrefabAsset.generated.h>
#include <PrefabEditor/PrefabEditorSupply.h>

namespace rocks {

PrefabEditorSupply::PrefabEditorSupply(Allocator& allocator, EditorPackageSet& packages) noexcept {
    source_.set = &packages;
    source_.allocator = &allocator;
}

PrefabEditorSupply::~PrefabEditorSupply() = default;

ClassDefaultsConfiguration PrefabEditorSupply::Configuration() const noexcept {
    return ClassDefaultsConfiguration::Editor;
}

Result<void> PrefabEditorSupply::Bind(PrefabArchetypeCache& cache, TypeRegistry& types,
                                      NamePool*) noexcept {
    source_.cache = &cache;
    source_.types = &types;
    return Result<void>::Success();
}

Result<void> PrefabEditorSupply::Check(AssetId asset) const noexcept {
    const AssetIndex* index = source_.set->Index();
    if (index == nullptr) {
        return Result<void>::Success();
    }

    auto entry = index->FindById(asset);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    return entry.Value()->type == GeneratedType<PrefabAsset>::Id()
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::TypeMismatch);
}

Result<PrefabPlacementSource> PrefabEditorSupply::Resolve(AssetId asset,
                                                          AssetDiagnostic* failure) noexcept {
    const PrefabPlacementArchetypes archetypes = MakePrefabPlacementArchetypes(source_);
    return archetypes.resolve(asset, failure, archetypes.user);
}

} // namespace rocks

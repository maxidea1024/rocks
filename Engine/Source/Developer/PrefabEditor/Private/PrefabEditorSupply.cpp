#include <Object/ClassDefaults.h>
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

Result<PrefabPlacementSource> PrefabEditorSupply::Resolve(AssetId asset,
                                                          AssetDiagnostic* failure) noexcept {
    const PrefabPlacementArchetypes archetypes = MakePrefabPlacementArchetypes(source_);
    return archetypes.resolve(asset, failure, archetypes.user);
}

} // namespace rocks

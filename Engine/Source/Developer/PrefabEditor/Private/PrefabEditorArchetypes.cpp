#include <AssetRuntime/Package.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Prefab/PrefabAsset.generated.h>
#include <PrefabEditor/PrefabEditorArchetypes.h>

// 편집기 배치 원형 공급이다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절 PF5e2).
namespace rocks {

namespace prefab_editor_archetypes {

constexpr LogCategory LogPrefabEditorArchetypes{"Prefab"};

Result<SharedPtr<const PrefabArchetype>> ResolveArchetype(AssetId asset, AssetDiagnostic* failure,
                                                          void* user) noexcept {
    using Out = Result<SharedPtr<const PrefabArchetype>>;
    const PrefabEditorArchetypes* source = static_cast<const PrefabEditorArchetypes*>(user);
    if (source == nullptr || source->set == nullptr || source->cache == nullptr ||
        source->types == nullptr || source->allocator == nullptr) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    EditorPackageSet& set = *source->set;
    ObjectHandle package;
    if (const EditorPackageInfo* info = set.Find(asset)) {
        package = info->package;
    } else {
        auto opened = set.Open(asset, nullptr, failure);
        if (!opened) {
            return Out::Failure(opened.Error());
        }

        package = opened.Value();
    }

    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = set.Access();
    auto representative = registry.FindChild(access, package, StringView());
    if (!representative) {
        return Out::Failure(representative.Error());
    }

    auto owner = registry.Resolve<Package>(access, package);
    if (!owner) {
        return Out::Failure(owner.Error());
    }

    auto borrowed = registry.Resolve<PrefabAsset>(access, representative.Value());
    if (!borrowed) {
        if (borrowed.Error() == ErrorCode::TypeMismatch) {
            Log::Error(LogPrefabEditorArchetypes,
                       "Asset {Asset} placed as a prefab is not a prefab; the placement cannot be "
                       "expanded",
                       asset.value);
            return FailAsset<SharedPtr<const PrefabArchetype>>(
                failure, AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch, asset);
        }

        return Out::Failure(borrowed.Error());
    }

    auto ownerPointer = owner.Value().Get();
    if (!ownerPointer) {
        return Out::Failure(ownerPointer.Error());
    }

    auto assetPointer = borrowed.Value().Get();
    if (!assetPointer) {
        return Out::Failure(assetPointer.Error());
    }

    return GetPrefabArchetype(*source->cache, *source->allocator, *source->types,
                              ClassDefaultsConfiguration::Editor, *ownerPointer.Value(),
                              *assetPointer.Value(), asset, failure);
}

// 편집기 형태는 lease가 없다(연 패키지 수명은 EditorPackageSet이 갖는다).
Result<PrefabPlacementSource> Resolve(AssetId asset, AssetDiagnostic* failure,
                                      void* user) noexcept {
    auto archetype = ResolveArchetype(asset, failure, user);
    if (!archetype) {
        return Result<PrefabPlacementSource>::Failure(archetype.Error());
    }

    PrefabPlacementSource source;
    source.archetype = Move(archetype.Value());
    return Result<PrefabPlacementSource>::Success(Move(source));
}

} // namespace prefab_editor_archetypes

PrefabPlacementArchetypes MakePrefabPlacementArchetypes(PrefabEditorArchetypes& source) noexcept {
    PrefabPlacementArchetypes archetypes;
    archetypes.resolve = &prefab_editor_archetypes::Resolve;
    archetypes.user = &source;
    return archetypes;
}

} // namespace rocks

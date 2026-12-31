#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/Package.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Prefab/PrefabAsset.generated.h>
#include <PrefabEditor/PrefabEditorArchetypes.h>

// 편집기 원형 공급이다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절 PF5e2,
// 12-Pf6NestingVariant.ko.md 15.13절 PF6b).
namespace rocks {

namespace prefab_editor_archetypes {

constexpr LogCategory LogPrefabEditorArchetypes{"Prefab"};

bool Complete(const PrefabEditorArchetypes* source) noexcept {
    return source != nullptr && source->set != nullptr && source->cache != nullptr &&
           source->types != nullptr && source->allocator != nullptr;
}

// asset의 패키지를 열고(이미 열렸으면 그대로) 대표 PrefabAsset과 Package를 빌린 동안 visit를
// 부른다(포인터는 visit 밖으로 나가지 않는다).
Result<void> WithEditor(AssetId asset, PrefabResolveSources::Visit visit, void* context,
                        AssetDiagnostic* failure, void* user) noexcept {
    const PrefabEditorArchetypes* source = static_cast<const PrefabEditorArchetypes*>(user);
    if (!Complete(source)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    EditorPackageSet& set = *source->set;
    ObjectHandle package;
    if (const EditorPackageInfo* info = set.Find(asset)) {
        package = info->package;
    } else {
        auto opened = set.Open(asset, nullptr, failure);
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        package = opened.Value();
    }

    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = set.Access();
    auto representative = registry.FindChild(access, package, StringView());
    if (!representative) {
        return Result<void>::Failure(representative.Error());
    }

    auto owner = registry.Resolve<Package>(access, package);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    auto borrowed = registry.Resolve<PrefabAsset>(access, representative.Value());
    if (!borrowed) {
        if (borrowed.Error() == ErrorCode::TypeMismatch) {
            Log::Error(LogPrefabEditorArchetypes,
                       "Asset {Asset} referenced as a prefab is not a prefab; it cannot be "
                       "expanded",
                       asset.value);
            return FailAsset<void>(failure, AssetDiagnosticCode::TypeMismatch,
                                   ErrorCode::TypeMismatch, asset);
        }

        return Result<void>::Failure(borrowed.Error());
    }

    auto ownerPointer = owner.Value().Get();
    if (!ownerPointer) {
        return Result<void>::Failure(ownerPointer.Error());
    }

    auto assetPointer = borrowed.Value().Get();
    if (!assetPointer) {
        return Result<void>::Failure(assetPointer.Error());
    }

    return visit(*ownerPointer.Value(), *assetPointer.Value(), context);
}

// 편집기 형태는 lease가 없다(연 패키지 수명은 EditorPackageSet이 갖는다). 원형은 조회 길
// GetPrefabArchetypeById로 구한다(구성 칸 있는 prefab은 걷고 펼친다 — 15.26절).
Result<PrefabPlacementSource> Resolve(AssetId asset, AssetDiagnostic* failure,
                                      void* user) noexcept {
    auto* source = static_cast<PrefabEditorArchetypes*>(user);
    if (!Complete(source)) {
        return Result<PrefabPlacementSource>::Failure(ErrorCode::InvalidArgument);
    }

    auto archetype = GetPrefabArchetypeById(*source->cache, MakeEditorPrefabResolveSources(*source),
                                            *source->allocator, *source->types,
                                            ClassDefaultsConfiguration::Editor, asset, failure);
    if (!archetype) {
        return Result<PrefabPlacementSource>::Failure(archetype.Error());
    }

    PrefabPlacementSource placement;
    placement.archetype = Move(archetype.Value());
    return Result<PrefabPlacementSource>::Success(Move(placement));
}

} // namespace prefab_editor_archetypes

PrefabPlacementArchetypes MakePrefabPlacementArchetypes(PrefabEditorArchetypes& source) noexcept {
    PrefabPlacementArchetypes archetypes;
    archetypes.resolve = &prefab_editor_archetypes::Resolve;
    archetypes.user = &source;
    return archetypes;
}

PrefabResolveSources MakeEditorPrefabResolveSources(PrefabEditorArchetypes& source) noexcept {
    PrefabResolveSources sources;
    sources.with = &prefab_editor_archetypes::WithEditor;
    sources.user = &source;
    // 편집 패키지 Registry의 pool이다(set이 없으면 with가 InvalidArgument라 pool도 없다).
    sources.names = source.set != nullptr ? source.set->Registry().Names() : nullptr;
    return sources;
}

} // namespace rocks

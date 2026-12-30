// 스플라인 메시의 레벨·prefab 태그 hook이다(Docs/Design/Renderer 56.8절).
#include <Core/Move.h>
#include <LevelAssetsEditor/LevelNodeTags.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <MeshComponentCook/SplineMeshAssetTags.h>
#include <Object/ObjectRegistry.h>
#include <PrefabEditor/PrefabNodeTag.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>

namespace rocks {

namespace {

Result<void> SplineMeshLevelTags(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle node, LevelNodeTagSink& sink) noexcept {
    auto borrow = registry.Resolve<SplineMeshComponent>(access, node);
    auto component =
        borrow ? borrow.Value().Get() : Result<SplineMeshComponent*>::Failure(borrow.Error());
    if (!component) {
        return Result<void>::Failure(component.Error());
    }

    // 메시가 없으면 그려지지 않는다.
    const AssetId mesh = component.Value()->GetStaticMesh().asset;
    if (mesh.IsNull()) {
        return Result<void>::Success();
    }

    if (auto added = sink.AddAsset(material::SplineMeshAssetTagKey, mesh); !added) {
        return added;
    }

    const usize count = component.Value()->NumOverrideMaterials();
    for (usize slot = 0; slot < count; ++slot) {
        const auto* replaced = component.Value()->OverrideMaterial(static_cast<int32>(slot));
        if (replaced == nullptr || replaced->asset.IsNull()) {
            continue;
        }

        if (auto added = sink.AddAsset(material::SplineMeshAssetTagKey, replaced->asset); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

constexpr LevelNodeTagsHook SplineMeshLevelTagsHook{&SplineMeshLevelTags};
constexpr PrefabNodeTag SplineMeshPrefabTag{material::MeshVertexInputTypeTagKey,
                                            material::SplineMeshVertexInputName};

Result<void> KeepSplineMeshHook(Result<AssetTypeHookRegistration> registered,
                                Array<AssetTypeHookRegistration>& tokens) noexcept {
    return registered ? tokens.TryPushBack(Move(registered.Value()))
                      : Result<void>::Failure(registered.Error());
}

} // namespace

Result<void> RegisterSplineMeshAssetTags(AssetTypeHookTable& table,
                                         Array<AssetTypeHookRegistration>& tokens) noexcept {
    const TypeId type = GeneratedType<SplineMeshComponent>::Id();
    if (auto kept =
            KeepSplineMeshHook(RegisterLevelNodeTags(table, type, SplineMeshLevelTagsHook), tokens);
        !kept) {
        return kept;
    }

    return KeepSplineMeshHook(RegisterPrefabNodeTag(table, type, SplineMeshPrefabTag), tokens);
}

} // namespace rocks

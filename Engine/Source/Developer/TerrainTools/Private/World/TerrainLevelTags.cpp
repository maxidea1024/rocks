// 지형 머티리얼의 레벨 태그 hook이다(Docs/Design/Terrain 3.10.4절 TN4d).
#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <LevelAssetsEditor/LevelNodeTags.h>
#include <Material/MaterialBase.generated.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <Object/ObjectRegistry.h>
#include <Object/SoftObjectRef.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Render/TerrainPerLodMaterial.generated.h>
#include <TerrainTools/World/TerrainLevelTags.h>

namespace rocks {

namespace {

// material의 태그 하나를 낸다(비면 내지 않는다 — null 태그 값은 쿠킹 유도를 멈춘다).
Result<void> LevelTagsAdd(const SoftObjectRef<MaterialBase>& material,
                          LevelNodeTagSink& sink) noexcept {
    return material.asset.IsNull() ? Result<void>::Success()
                                   : sink.AddAsset(material::TerrainMaterialTagKey, material.asset);
}

// 한 객체의 머티리얼과 LOD별 머티리얼의 태그를 낸다.
Result<void> LevelTagsAddAll(const SoftObjectRef<MaterialBase>& material,
                             Span<const TerrainPerLodMaterial> perLod,
                             LevelNodeTagSink& sink) noexcept {
    if (auto added = LevelTagsAdd(material, sink); !added) {
        return added;
    }

    for (const TerrainPerLodMaterial& entry : perLod) {
        if (auto added = LevelTagsAdd(entry.material, sink); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> LevelTagsOfProxy(ObjectRegistry& registry, const ObjectAccessContext& access,
                              ObjectHandle node, LevelNodeTagSink& sink) noexcept {
    auto borrowed = registry.Resolve<TerrainProxy>(access, node);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto proxy = borrowed.Value().Get();
    if (!proxy) {
        return Result<void>::Failure(proxy.Error());
    }

    return LevelTagsAddAll(proxy.Value()->terrainMaterial,
                           proxy.Value()->perLodOverrideMaterials.View(), sink);
}

Result<void> LevelTagsOfComponent(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ObjectHandle node, LevelNodeTagSink& sink) noexcept {
    auto borrowed = registry.Resolve<TerrainComponent>(access, node);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto component = borrowed.Value().Get();
    if (!component) {
        return Result<void>::Failure(component.Error());
    }

    return LevelTagsAddAll(component.Value()->overrideMaterial,
                           component.Value()->perLodOverrideMaterials.View(), sink);
}

constexpr LevelNodeTagsHook LevelTagsProxyHook{&LevelTagsOfProxy};
constexpr LevelNodeTagsHook LevelTagsComponentHook{&LevelTagsOfComponent};

} // namespace

Result<void> RegisterTerrainLevelTags(AssetTypeHookTable& table,
                                      Array<AssetTypeHookRegistration>& tokens) noexcept {
    struct Entry {
        TypeId type;
        const LevelNodeTagsHook* hook;
    };

    const Entry entries[] = {
        {GeneratedType<TerrainProxy>::Id(), &LevelTagsProxyHook},
        {GeneratedType<TerrainComponent>::Id(), &LevelTagsComponentHook},
    };
    for (const Entry& entry : entries) {
        auto registered = RegisterLevelNodeTags(table, entry.type, *entry.hook);
        if (!registered) {
            return Result<void>::Failure(registered.Error());
        }

        if (auto pushed = tokens.TryPushBack(Move(registered.Value())); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

// layer info 에셋의 이름 태그 hook이다(Docs/Design/Terrain 8.10.4절).
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Layers/TerrainLayerInfo.generated.h>
#include <TerrainTools/World/TerrainLayerInfoTags.h>

namespace rocks {

namespace {

Result<void> TagsOfLayerInfo(const AssetTypeHookContext& context, AssetTagSink& sink) noexcept {
    if (auto base = context.CallBaseTags(sink); !base) {
        return base;
    }

    Name layerName;
    {
        auto borrowed = context.registry.Resolve<TerrainLayerInfo>(context.access, context.object);
        auto value = borrowed ? borrowed.Value().Get()
                              : Result<TerrainLayerInfo*>::Failure(borrowed.Error());
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        layerName = value.Value()->layerName;
    }

    NamePool* names = context.registry.Names();
    if (layerName.IsNone() || names == nullptr) {
        return Result<void>::Success();
    }

    auto lease = names->Acquire(layerName);
    return lease ? sink.Add(TerrainLayerInfoNameTag, lease.Value().View())
                 : Result<void>::Failure(lease.Error());
}

} // namespace

Result<void> RegisterTerrainLayerInfoTags(AssetTypeHookTable& table,
                                          Array<AssetTypeHookRegistration>& tokens) noexcept {
    AssetTypeHooks hooks;
    hooks.tags = &TagsOfLayerInfo;
    auto registered = table.Register(GeneratedType<TerrainLayerInfo>::Id(), hooks);
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    return tokens.TryPushBack(Move(registered.Value()));
}

} // namespace rocks

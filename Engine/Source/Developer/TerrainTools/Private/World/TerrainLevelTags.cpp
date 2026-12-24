// 지형 조합 머티리얼의 레벨 태그 hook이다(Docs/Design/Terrain 14.7.1절).
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <LevelAssetsEditor/LevelNodeTags.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Render/TerrainCombinations.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/World/TerrainLevelTags.h>

namespace rocks {

namespace {

Result<void> LevelTagsOfComponent(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ObjectHandle node, LevelNodeTagSink& sink) noexcept {
    NamePool* names = registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto componentBorrow = registry.Resolve<TerrainComponent>(access, node);
    auto component = componentBorrow ? componentBorrow.Value().Get()
                                     : Result<TerrainComponent*>::Failure(componentBorrow.Error());
    if (!component) {
        return Result<void>::Failure(component.Error());
    }

    // 쿠킹의 임시 Registry에는 World가 없어 GetOwner()가 비므로 Outer로 주인을 찾는다.
    auto owner = registry.GetOuter(access, node);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    // 지형 actor가 아닌 곳에 붙은 component는 그려지지 않으므로 쓰는 머티리얼도 없다.
    if (owner.Value().IsNull()) {
        return Result<void>::Success();
    }

    auto proxyBorrow = registry.Resolve<TerrainProxy>(access, owner.Value());
    if (!proxyBorrow && proxyBorrow.Error() == ErrorCode::TypeMismatch) {
        return Result<void>::Success();
    }

    auto proxy = proxyBorrow ? proxyBorrow.Value().Get()
                             : Result<TerrainProxy*>::Failure(proxyBorrow.Error());
    if (!proxy) {
        return Result<void>::Failure(proxy.Error());
    }

    TerrainCombinations combinations(TerrainAllocator());
    const TerrainCombinationSource source =
        TerrainCombinationSource::Of(*component.Value(), *proxy.Value());
    if (auto built = combinations.Build(source, component.Value()->subsectionSizeQuads, *names);
        !built) {
        return built;
    }

    for (usize index = 0; index < combinations.Count(); ++index) {
        if (!combinations.HasRecipe(index)) {
            continue;
        }

        if (auto added = sink.AddDerivedAsset(combinations.Recipe(index)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

constexpr LevelNodeTagsHook LevelTagsComponentHook{&LevelTagsOfComponent};

} // namespace

Result<void> RegisterTerrainLevelTags(AssetTypeHookTable& table,
                                      Array<AssetTypeHookRegistration>& tokens) noexcept {
    auto registered =
        RegisterLevelNodeTags(table, GeneratedType<TerrainComponent>::Id(), LevelTagsComponentHook);
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    return tokens.TryPushBack(Move(registered.Value()));
}

} // namespace rocks

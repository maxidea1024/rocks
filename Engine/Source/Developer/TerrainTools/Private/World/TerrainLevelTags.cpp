// 지형 조합 머티리얼과 Polyte 메시의 레벨 태그 hook이다(Docs/Design/Terrain 14.7.1·16.2절).
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <LevelAssetsEditor/LevelNodeTags.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Polyte/TerrainPolyteCombination.h>
#include <Terrain/Polyte/TerrainPolyteRecipe.h>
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

    // heightmap의 조합도 늘 필요하다: 메시를 쓸 수 없는 동안과 view는 heightmap으로 그린다.
    if (!proxy.Value()->enablePolyte) {
        return Result<void>::Success();
    }

    TerrainPolyteCombination polyte(TerrainAllocator());
    if (auto built = polyte.Build(source, *names); !built) {
        return built;
    }

    return polyte.HasRecipe() ? sink.AddDerivedAsset(polyte.Recipe()) : Result<void>::Success();
}

// 묶음은 저장 전 처리가 채운다. 속성을 끄면 목록이 남아 있어도 쓰지 않는다.
Result<void> LevelTagsOfProxy(ObjectRegistry& registry, const ObjectAccessContext& access,
                              ObjectHandle node, LevelNodeTagSink& sink) noexcept {
    auto borrow = registry.Resolve<TerrainProxy>(access, node);
    auto proxy = borrow ? borrow.Value().Get() : Result<TerrainProxy*>::Failure(borrow.Error());
    if (!proxy) {
        return Result<void>::Failure(proxy.Error());
    }

    if (!proxy.Value()->enablePolyte) {
        return Result<void>::Success();
    }

    String value(TerrainAllocator());
    for (const TerrainPolyteGroup& group : proxy.Value()->polyteGroups) {
        if (group.isEmpty) {
            continue;
        }

        const auto recipe = TerrainPolyteRecipe::Of(proxy.Value()->terrainGuid, group);
        if (auto written = recipe.Encode(TerrainAllocator(), value); !written) {
            return written;
        }

        if (auto added =
                sink.AddDerivedAsset({TerrainPolyteGeneratorName, group.level.asset, value.View()});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

constexpr LevelNodeTagsHook LevelTagsComponentHook{&LevelTagsOfComponent};
constexpr LevelNodeTagsHook LevelTagsProxyHook{&LevelTagsOfProxy};

} // namespace

Result<void> RegisterTerrainLevelTags(AssetTypeHookTable& table,
                                      Array<AssetTypeHookRegistration>& tokens) noexcept {
    const auto add = [&](TypeId type, const LevelNodeTagsHook& hook) noexcept {
        auto registered = RegisterLevelNodeTags(table, type, hook);
        return registered ? tokens.TryPushBack(Move(registered.Value()))
                          : Result<void>::Failure(registered.Error());
    };
    if (auto added = add(GeneratedType<TerrainComponent>::Id(), LevelTagsComponentHook); !added) {
        return added;
    }

    return add(GeneratedType<TerrainProxy>::Id(), LevelTagsProxyHook);
}

} // namespace rocks

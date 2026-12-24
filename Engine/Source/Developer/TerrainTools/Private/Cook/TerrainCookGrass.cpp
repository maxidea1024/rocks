#include "TerrainCookGrass.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetNugget/NuggetKey.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainGrassMapKey.h>
#include <Terrain/Grass/TerrainGrassMapFormat.h>
#include <Terrain/Render/TerrainCombinationSource.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainMaterial/TerrainGrassMaterial.h>
#include <TerrainTools/Cook/TerrainGrassMaterialAssets.h>

namespace rocks::terrain_tools {

namespace {

// 기억하는 머티리얼 수다. 지형은 대개 몇 개를 쓴다.
constexpr usize MaxKnownGrassMaterials = 16;

// 레벨의 타입 태그가 쓰는 Guid 표기의 글자 수다.
constexpr usize CookedTypeTextBytes = 36;

// component가 LOD 0에 그리는 머티리얼이다. 행의 component는 World 밖이라 Outer로 주인을 찾는다.
Result<AssetId> CookedGrassMaterialId(const LevelComponentCookInput& input,
                                      const TerrainComponent& component) noexcept {
    auto outer = input.registry->GetOuter(input.access, input.node);
    if (!outer) {
        return Result<AssetId>::Failure(outer.Error());
    }

    auto borrowed = input.registry->Resolve<TerrainProxy>(input.access, outer.Value());
    auto proxy =
        borrowed ? borrowed.Value().Get() : Result<TerrainProxy*>::Failure(borrowed.Error());
    return proxy ? Result<AssetId>::Success(
                       TerrainCombinationSource::Of(component, *proxy.Value()).GrassMaterial())
                 : Result<AssetId>::Failure(proxy.Error());
}

// material에서 의존을 따라간 머티리얼 그래프 에셋의 id와 지문을 id 순서로 쓴다. 색인에 없는 에셋은
// 그 사실을 쓴다(나중에 생기면 키가 바뀐다).
Result<void> WriteCookedMaterialClosure(NuggetKeyWriter& writer, const AssetIndex& index,
                                        const AssetId& material) noexcept {
    Array<AssetId> assets(TerrainAllocator());
    if (auto collected = CollectTerrainGrassMaterialAssets(index, material, assets); !collected) {
        return collected;
    }

    writer.WriteList(assets.Size());
    for (const AssetId& asset : assets) {
        auto entry = index.FindById(asset);
        writer.WriteGuid(asset.value);
        writer.WriteBool(entry.IsOk());
        writer.WriteDigest(entry ? entry.Value()->fingerprint.digest : ContentHash{});
    }

    return writer.Error();
}

// 쿠킹하는 에디터 패키지에서 머티리얼을 열어 읽는다. 연 패키지는 쿠킹 실행기가 닫는다.
Result<TerrainGrassMaterial> OpenCookedGrassMaterial(CookContext& context,
                                                     const AssetId& material) noexcept {
    using Read = Result<TerrainGrassMaterial>;
    auto nodes = material::MaterialNodeLibrary::Get().Current();
    if (!nodes) {
        return Read::Failure(nodes.Error());
    }

    ObjectAccessScope scope(context.access);
    auto package = context.dependencies->Open(material, nullptr);
    if (!package) {
        return Read::Failure(package.Error());
    }

    auto asset = context.registry->FindChild(context.access, package.Value(), StringView());
    return asset ? TerrainGrassMaterial::Read({context.registry, context.access,
                                               context.dependencies, nodes.Value().Get()},
                                              asset.Value())
                 : Read::Failure(asset.Error());
}

// 색인에 있는 머티리얼 material의 grass 정보다. 읽은 적이 있으면 그것이다.
Result<TerrainCookedGrassMaterial>
FindCookedGrassMaterial(CookContext& context, const LevelComponentCookInput& input,
                        const TerrainComponent& component, const AssetId& material,
                        Array<TerrainCookedGrassMaterial>& known) noexcept {
    using Found = Result<TerrainCookedGrassMaterial>;
    NuggetKeyWriter writer;
    if (auto written = WriteCookedMaterialClosure(writer, *input.index, material); !written) {
        return Found::Failure(written.Error());
    }

    auto closure = writer.Finish();
    if (!closure) {
        return Found::Failure(closure.Error());
    }

    for (const TerrainCookedGrassMaterial& entry : known) {
        if (entry.material == material && entry.closure == closure.Value()) {
            return Found::Success(entry);
        }
    }

    if (context.dependencies == nullptr) {
        Log::Error(LogTerrainTools,
                   "Terrain component at section ({X}, {Y}) cannot be cooked: this cook cannot "
                   "open the terrain material {Asset} to check the grass map",
                   component.sectionBase.x, component.sectionBase.y, material);
        return Found::Failure(ErrorCode::NotReady);
    }

    auto read = OpenCookedGrassMaterial(context, material);
    if (!read) {
        Log::Error(LogTerrainTools,
                   "Terrain component at section ({X}, {Y}) cannot be cooked: the grass of terrain "
                   "material {Asset} could not be read: {Error}",
                   component.sectionBase.x, component.sectionBase.y, material,
                   ErrorCodeName(read.Error()));
        return Found::Failure(read.Error());
    }

    const TerrainCookedGrassMaterial made{material, closure.Value(), read.Value().hash,
                                          !read.Value().outputs.IsEmpty()};
    if (known.Size() == MaxKnownGrassMaterials) {
        known.Clear();
    }

    auto added = known.TryPushBack(made);
    return added ? Found::Success(made) : Found::Failure(added.Error());
}

// 레벨의 본문이나 배치 원소에 TerrainComponent가 있는지다.
Result<bool> HasCookedTerrain(const AssetIndexEntry& level) noexcept {
    char storage[CookedTypeTextBytes];
    FixedStringBuilder text{Span<char>(storage)};
    if (auto formatted = text.TryAppendFormat("{}", GeneratedType<TerrainComponent>::Id());
        !formatted) {
        return Result<bool>::Failure(formatted.Error());
    }

    for (const PackageTag& tag : level.tags) {
        if (tag.key.View() == LevelBodyTypeTagKey && tag.value.View() == text.View()) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

} // namespace

Result<void> WriteEmbeddedGrassKey(NuggetKeyWriter& writer, const AssetIndexEntry& embedded,
                                   const AssetIndex& index) noexcept {
    auto hasTerrain = HasCookedTerrain(embedded);
    if (!hasTerrain || !hasTerrain.Value()) {
        return hasTerrain ? Result<void>::Success() : Result<void>::Failure(hasTerrain.Error());
    }

    for (const PackageDependencyEntry& dependency : embedded.dependencies) {
        auto target = index.FindById(dependency.asset);
        if (!target || !IsTerrainGrassMaterial(*target.Value())) {
            continue;
        }

        if (auto written = WriteCookedMaterialClosure(writer, index, dependency.asset); !written) {
            return written;
        }
    }

    return writer.Error();
}

Result<void> WriteCookedGrassKey(NuggetKeyWriter& writer, const LevelComponentCookInput& input,
                                 const TerrainComponent& component) noexcept {
    auto material = CookedGrassMaterialId(input, component);
    if (!material) {
        return Result<void>::Failure(material.Error());
    }

    writer.WriteGuid(material.Value().value);
    return WriteCookedMaterialClosure(writer, *input.index, material.Value());
}

Result<void> CookGrassMap(CookContext& context, const LevelComponentCookInput& input,
                          const TerrainComponent& component, const TerrainComponentEditData& edit,
                          Array<TerrainCookedGrassMaterial>& known, Array<uint8>& out) noexcept {
    auto id = CookedGrassMaterialId(input, component);
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    if (id.Value().IsNull()) {
        return Result<void>::Success();
    }

    // 없거나 머티리얼이 아닌 에셋이면 엔진 기본 머티리얼로 그린다. 그것은 grass를 내지 않는다.
    auto entry = input.index->FindById(id.Value());
    if (entry ? !IsTerrainGrassMaterial(*entry.Value()) : entry.Error() == ErrorCode::NotFound) {
        return Result<void>::Success();
    }

    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    auto material = FindCookedGrassMaterial(context, input, component, id.Value(), known);
    if (!material) {
        return Result<void>::Failure(material.Error());
    }

    if (!material.Value().hasGrass) {
        return Result<void>::Success();
    }

    auto key = TerrainGrassMapKey({edit, material.Value().hash});
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    if (!edit.grass.map || edit.grass.key != key.Value()) {
        Log::Error(LogTerrainTools,
                   "Grass map of the terrain component at section ({X}, {Y}) is out of date; open "
                   "the level and save it again, or run --run=terrain-grass",
                   component.sectionBase.x, component.sectionBase.y);
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return edit.grass.map->IsEmpty() ? Result<void>::Success()
                                     : TerrainGrassMapFormat::TryPack(*edit.grass.map, out);
}

} // namespace rocks::terrain_tools

#endif // ROCKS_WITH_EDITOR_DATA

#include "TerrainCookGrass.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainCookLevelTypes.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetNugget/NuggetKey.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Text/StringView.h>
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

// 주인 proxy까지 보고 정한 값이다.
struct CookedGrassOwner {
    // component가 LOD 0에 그리는 머티리얼이다.
    AssetId material;
    // 지형이 머티리얼의 높이를 충돌에 굽는다.
    bool bakesHeight = false;
    // 서버 쿠킹에서 물리를 뺀다.
    bool stripsOnServer = false;
};

// 행의 component는 World 밖이라 Outer로 주인을 찾는다.
Result<CookedGrassOwner> ReadCookedGrassOwner(const LevelComponentCookInput& input,
                                              const TerrainComponent& component) noexcept {
    using OwnerResult = Result<CookedGrassOwner>;
    auto outer = input.registry->GetOuter(input.access, input.node);
    if (!outer) {
        return OwnerResult::Failure(outer.Error());
    }

    auto borrowed = input.registry->Resolve<TerrainProxy>(input.access, outer.Value());
    auto proxy =
        borrowed ? borrowed.Value().Get() : Result<TerrainProxy*>::Failure(borrowed.Error());
    if (!proxy) {
        return OwnerResult::Failure(proxy.Error());
    }

    const TerrainProxy& owner = *proxy.Value();
    return OwnerResult::Success(CookedGrassOwner{
        TerrainCombinationSource::Of(component, owner).SurfaceMaterial(),
        owner.bakeMaterialPositionOffsetIntoCollision, owner.stripPhysicsWhenCookedServer});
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
                                          !read.Value().outputs.IsEmpty(),
                                          !read.Value().physicalMaterials.IsEmpty()};
    if (known.Size() == MaxKnownGrassMaterials) {
        known.Clear();
    }

    auto added = known.TryPushBack(made);
    return added ? Found::Success(made) : Found::Failure(added.Error());
}

// 충돌을 바꾸지 않는 머티리얼로 그리는 component다. 머티리얼이 출력을 잃거나 없어지기 전의 충돌이
// 남아 있으면 거부한다. 충돌 행은 자기 머티리얼을 모르므로 여기서만 알 수 있다.
Result<void> CheckNoStoredCollision(const TerrainComponent& component,
                                    const TerrainComponentEditData& edit) noexcept {
    if (!edit.grass.collision) {
        return Result<void>::Success();
    }

    Log::Error(LogTerrainTools,
               "Collision of the terrain component at section ({X}, {Y}) was built from a terrain "
               "material that no longer changes it; open the level and save it again, or run "
               "--run=terrain-grass",
               component.sectionBase.x, component.sectionBase.y);
    return Result<void>::Failure(ErrorCode::NotReady);
}

} // namespace

Result<void> WriteEmbeddedGrassKey(NuggetKeyWriter& writer, const AssetIndexEntry& embedded,
                                   const AssetIndex& index) noexcept {
    auto hasTerrain = CookedLevelHasType(embedded, GeneratedType<TerrainComponent>::Id());
    if (!hasTerrain || !hasTerrain.Value()) {
        return hasTerrain ? Result<void>::Success() : Result<void>::Failure(hasTerrain.Error());
    }

    for (const PackageDependencyEntry& dependency : embedded.dependencies) {
        auto target = index.FindById(dependency.asset);
        if (!target) {
            // 형을 모르므로 없다는 사실만 쓴다. 나중에 생기면 키가 바뀐다.
            writer.WriteGuid(dependency.asset.value);
            writer.WriteBool(false);
            continue;
        }

        if (!IsTerrainGrassMaterial(*target.Value())) {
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
    auto owner = ReadCookedGrassOwner(input, component);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    writer.WriteBool(owner.Value().bakesHeight);
    writer.WriteBool(owner.Value().stripsOnServer);
    writer.WriteGuid(owner.Value().material.value);
    return WriteCookedMaterialClosure(writer, *input.index, owner.Value().material);
}

Result<void> CookGrassMap(CookContext& context, const LevelComponentCookInput& input,
                          const TerrainComponent& component, const TerrainComponentEditData& edit,
                          Array<TerrainCookedGrassMaterial>& known, Array<uint8>& out) noexcept {
    auto owner = ReadCookedGrassOwner(input, component);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    const bool hasGraphics =
        context.profile == nullptr || !context.profile->graphicsBackends.IsEmpty();
    const bool hasCollision = hasGraphics || !owner.Value().stripsOnServer;
    const AssetId& id = owner.Value().material;
    if (!hasCollision) {
        return Result<void>::Success();
    }

    if (id.IsNull()) {
        return CheckNoStoredCollision(component, edit);
    }

    // 없거나 머티리얼이 아닌 에셋이면 엔진 기본 머티리얼로 그린다. 그것은 grass를 내지 않고 충돌도
    // 바꾸지 않는다.
    auto entry = input.index->FindById(id);
    if (entry ? !IsTerrainGrassMaterial(*entry.Value()) : entry.Error() == ErrorCode::NotFound) {
        return CheckNoStoredCollision(component, edit);
    }

    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    auto material = FindCookedGrassMaterial(context, input, component, id, known);
    if (!material) {
        return Result<void>::Failure(material.Error());
    }

    // 에디터가 그림을 만드는 조건과 같다(4.7.2절).
    const bool bakesHeight = owner.Value().bakesHeight;
    const bool readsGrass = hasGraphics && material.Value().hasGrass;
    if (!readsGrass && !material.Value().hasPhysicalMaterials && !bakesHeight) {
        return CheckNoStoredCollision(component, edit);
    }

    auto key = TerrainGrassMapKey({edit, material.Value().hash, bakesHeight});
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

    return !readsGrass || edit.grass.map->IsEmpty()
               ? Result<void>::Success()
               : TerrainGrassMapFormat::TryPack(*edit.grass.map, out);
}

} // namespace rocks::terrain_tools

#endif // ROCKS_WITH_EDITOR_DATA

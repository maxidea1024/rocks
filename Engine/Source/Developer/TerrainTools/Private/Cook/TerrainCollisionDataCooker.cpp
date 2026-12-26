// TerrainCollisionComponent 행 쿠커(Docs/Design/Terrain 9.7.4절).
#include <Base/Compiler.h>

#include <TerrainTools/Cook/TerrainCollisionDataCooker.h>

#include "../TerrainToolsLog.h"
#include "TerrainCookCollisionSource.h"
#include "TerrainCookLevelTypes.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetNugget/NuggetKey.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <Physics/PhysicsShapeCook.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainCollisionDataFormat.h>
#include <Terrain/Components/TerrainCollisionShapes.h>
#include <Terrain/Components/TerrainCookedCollisionData.h>
#include <Terrain/Layers/TerrainLayerInfo.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <TerrainTools/Collision/TerrainCollisionBuild.h>

namespace rocks {

namespace {

#if ROCKS_WITH_EDITOR_DATA

// 에셋 하나의 지문을 쓴다. 색인에 없으면 그 사실을 쓴다(나중에 생기면 키가 바뀐다).
const AssetIndexEntry* WriteCookedAssetKey(NuggetKeyWriter& writer, const AssetIndex& index,
                                           const AssetId& asset) noexcept {
    writer.WriteGuid(asset.value);
    auto entry = index.FindById(asset);
    writer.WriteBool(entry.IsOk());
    if (!entry) {
        return nullptr;
    }

    writer.WriteDigest(entry.Value()->fingerprint.digest);
    return entry.Value();
}

// layer info와 그것이 의존하는 에셋의 지문을 쓴다. 물리 재질의 값도 결과에 든다. layer info의
// 의존은 몇 개뿐이라 가려내지 않는다.
void WriteCookedLayerKey(NuggetKeyWriter& writer, const AssetIndex& index,
                         const AssetId& layerInfo) noexcept {
    const AssetIndexEntry* entry = WriteCookedAssetKey(writer, index, layerInfo);
    writer.WriteList(entry != nullptr ? entry->dependencies.Size() : 0);
    if (entry == nullptr) {
        return;
    }

    for (const PackageDependencyEntry& dependency : entry->dependencies) {
        (void)WriteCookedAssetKey(writer, index, dependency.asset);
    }
}

// 쿠킹이 주인 proxy에서 읽는 값이다.
struct CookedCollisionOwner {
    AssetId defaultMaterial;
    bool stripsOnServer = false;
};

// 행의 주인 proxy에 적힌 값이다. 읽는 행의 component는 World 밖이라 Outer로 주인을 찾는다.
Result<CookedCollisionOwner> ReadCookedOwner(const LevelComponentCookInput& input) noexcept {
    using OwnerResult = Result<CookedCollisionOwner>;
    auto outer = input.registry->GetOuter(input.access, input.node);
    if (!outer) {
        return OwnerResult::Failure(outer.Error());
    }

    auto borrowed = input.registry->Resolve<TerrainProxy>(input.access, outer.Value());
    auto proxy =
        borrowed ? borrowed.Value().Get() : Result<TerrainProxy*>::Failure(borrowed.Error());
    return proxy ? OwnerResult::Success(
                       CookedCollisionOwner{proxy.Value()->defaultPhysicalMaterial.asset,
                                            proxy.Value()->stripPhysicsWhenCookedServer})
                 : OwnerResult::Failure(proxy.Error());
}

Result<IntVec2> CookedCollisionSection(const LevelComponentCookInput& input) noexcept {
    auto borrowed = input.registry->Resolve<TerrainCollisionComponent>(input.access, input.node);
    auto component = borrowed ? borrowed.Value().Get()
                              : Result<TerrainCollisionComponent*>::Failure(borrowed.Error());
    return component ? Result<IntVec2>::Success(component.Value()->sectionBase)
                     : Result<IntVec2>::Failure(component.Error());
}

bool CookedReadsAssets(const TerrainCollisionData& data, const AssetId& defaultMaterial) noexcept {
    for (const AssetId& layerInfo : data.componentLayerInfos) {
        if (layerInfo != EngineTerrainHoleLayerId) {
            return true;
        }
    }

    return !defaultMaterial.IsNull() || !data.outputMaterials.IsEmpty();
}

Result<SharedPtr<CookedShape>> CookedCollisionShape(const HeightfieldData& heightfield,
                                                    const PhysicsSettings& physics) noexcept {
    using ShapeResult = Result<SharedPtr<CookedShape>>;
    auto shape = SharedPtr<CookedShape>::TryMake(TerrainAllocator(), TerrainAllocator());
    if (!shape) {
        return ShapeResult::Failure(shape.Error());
    }

    auto cooked = CookHeightfieldShape(heightfield, physics, *shape.Value());
    return cooked ? ShapeResult::Success(Move(shape.Value()))
                  : ShapeResult::Failure(cooked.Error());
}

Result<void> CookedCollisionRow(CookContext& context, const LevelComponentCookInput& input,
                                const PhysicsSettings& physics, const AssetId& defaultMaterial,
                                IntVec2 section, Array<uint8>& out) noexcept {
    // 저장 hook은 충돌 데이터가 없는 component에 0 byte를 쓴다.
    if (input.row->bytes.IsEmpty()) {
        Log::Error(LogTerrainTools,
                   "Terrain collision component at section ({X}, {Y}) was saved without collision "
                   "data and cannot be cooked; open the level, wait for the terrain update and "
                   "save it again",
                   section.x, section.y);
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto read = TerrainCollisionDataFormat::TryRead(input.row->bytes, TerrainAllocator());
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    TerrainCookedCollisionData cooked;
    cooked.values = Move(read.Value());
    if (context.dependencies == nullptr && CookedReadsAssets(cooked.values, defaultMaterial)) {
        Log::Error(LogTerrainTools,
                   "Terrain collision component at section ({X}, {Y}) cannot be cooked: this cook "
                   "cannot open the paint layer and physical material assets",
                   section.x, section.y);
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    terrain_tools::TerrainCookCollisionSource source(context);
    if (auto rebuilt =
            TerrainCollisionBuild::RebuildMaterials(cooked.values, defaultMaterial, source);
        !rebuilt) {
        Log::Error(LogTerrainTools,
                   "Terrain collision component at section ({X}, {Y}) could not read its paint "
                   "layers: {Error}",
                   section.x, section.y, ErrorCodeName(rebuilt.Error()));
        return rebuilt;
    }

    if (auto status = source.Status(); !status) {
        return status;
    }

    auto shapes = TerrainCollisionShapes::Make(cooked.values);
    if (!shapes) {
        return Result<void>::Failure(shapes.Error());
    }

    auto complex = CookedCollisionShape(*shapes.Value().complex, physics);
    if (!complex) {
        return Result<void>::Failure(complex.Error());
    }

    cooked.complexShape = Move(complex.Value());
    if (shapes.Value().simple) {
        auto simple = CookedCollisionShape(*shapes.Value().simple, physics);
        if (!simple) {
            return Result<void>::Failure(simple.Error());
        }

        cooked.simpleShape = Move(simple.Value());
    }

    // 칸 재질을 정한 뒤에는 쓰지 않는다.
    cooked.values.componentLayerInfos.Clear();
    cooked.values.dominantLayers.Clear();
    cooked.values.simpleDominantLayers.Clear();
    cooked.values.outputMaterials.Clear();
    cooked.values.outputNumbers.Clear();
    cooked.values.simpleOutputNumbers.Clear();
    cooked.values.mapHash = ContentHash{};
    return cooked.TryWrite(out);
}

#endif

} // namespace

Result<void>
TerrainCollisionDataCooker::SetPhysicsSettings(const PhysicsSettings& settings) noexcept {
    if (auto valid = PhysicsSettings::Validate(settings); !valid) {
        return valid;
    }

    physics_ = settings;
    return Result<void>::Success();
}

Result<void> TerrainCollisionDataCooker::WriteLevelKey(NuggetKeyWriter& writer,
                                                       const AssetIndexEntry&,
                                                       const AssetIndex&) const noexcept {
    writer.WriteU32(TerrainCookedCollisionData::Version);
    const CookedShapeFormat format =
        CurrentCookedShapeFormat(physics_.collisionMarginFraction, physics_.collisionMarginMax);
    writer.WriteU64(format.libraryVersion);
    writer.WriteU64(format.libraryCommit);
    writer.WriteU32(format.libraryPatch);
    writer.WriteU32(format.schema);
    writer.WriteU32(format.axisMapping);
    writer.WriteU32(format.unitConversion);
    writer.WriteF32(format.collisionMarginFraction);
    writer.WriteF32(format.collisionMarginMax);
    return Result<void>::Success();
}

Result<void>
TerrainCollisionDataCooker::WriteEmbeddedLevelKey(NuggetKeyWriter& writer,
                                                  const AssetIndexEntry& embedded,
                                                  const AssetIndex& index) const noexcept {
#if ROCKS_WITH_EDITOR_DATA
    auto hasTerrain =
        terrain_tools::CookedLevelHasType(embedded, GeneratedType<TerrainCollisionComponent>::Id());
    if (!hasTerrain || !hasTerrain.Value()) {
        return hasTerrain ? Result<void>::Success() : Result<void>::Failure(hasTerrain.Error());
    }

    // 색인만으로는 어느 것을 지형이 읽는지 모르므로 레벨이 쓰는 것을 모두 쓴다.
    for (const PackageDependencyEntry& dependency : embedded.dependencies) {
        auto target = index.FindById(dependency.asset);
        if (!target) {
            // 형을 모르므로 없다는 사실만 쓴다. 나중에 생기면 키가 바뀐다.
            (void)WriteCookedAssetKey(writer, index, dependency.asset);
            continue;
        }

        if (target.Value()->type == GeneratedType<TerrainLayerInfo>::Id()) {
            WriteCookedLayerKey(writer, index, dependency.asset);
        } else if (target.Value()->type == GeneratedType<PhysicalMaterial>::Id()) {
            (void)WriteCookedAssetKey(writer, index, dependency.asset);
        }
    }

    return writer.Error();
#else
    (void)writer;
    (void)embedded;
    (void)index;
    return Result<void>::Success();
#endif
}

Result<void>
TerrainCollisionDataCooker::WriteComponentKey(NuggetKeyWriter& writer,
                                              const LevelComponentCookInput& input) const noexcept {
#if ROCKS_WITH_EDITOR_DATA
    auto owner = ReadCookedOwner(input);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    // profile은 레벨 쿠킹이 키에 넣는다. 둘로 이 행을 뺄지가 정해진다.
    writer.WriteBool(owner.Value().stripsOnServer);
    (void)WriteCookedAssetKey(writer, *input.index, owner.Value().defaultMaterial);
    // 비었거나 손상된 행은 쿠킹이 알리고 실패한다. 행의 해시가 이미 키에 있다.
    auto data = TerrainCollisionDataFormat::TryRead(input.row->bytes, TerrainAllocator());
    if (!data) {
        writer.WriteNone();
        return data.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(data.Error())
                                                      : Result<void>::Success();
    }

    writer.WriteList(data.Value().componentLayerInfos.Size());
    for (const AssetId& layerInfo : data.Value().componentLayerInfos) {
        WriteCookedLayerKey(writer, *input.index, layerInfo);
    }

    writer.WriteList(data.Value().outputMaterials.Size());
    for (const AssetId& material : data.Value().outputMaterials) {
        (void)WriteCookedAssetKey(writer, *input.index, material);
    }

    return Result<void>::Success();
#else
    (void)writer;
    (void)input;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

Result<void> TerrainCollisionDataCooker::CookComponent(CookContext& context,
                                                       const LevelComponentCookInput& input,
                                                       Array<uint8>& out) const noexcept {
#if ROCKS_WITH_EDITOR_DATA
    auto owner = ReadCookedOwner(input);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    if (owner.Value().stripsOnServer && context.profile != nullptr &&
        context.profile->graphicsBackends.IsEmpty()) {
        return Result<void>::Success();
    }

    auto section = CookedCollisionSection(input);
    return section ? CookedCollisionRow(context, input, physics_, owner.Value().defaultMaterial,
                                        section.Value(), out)
                   : Result<void>::Failure(section.Error());
#else
    // 쿠킹은 편집 데이터를 읽는 도구 빌드에서만 돈다.
    (void)context;
    (void)input;
    (void)out;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

} // namespace rocks

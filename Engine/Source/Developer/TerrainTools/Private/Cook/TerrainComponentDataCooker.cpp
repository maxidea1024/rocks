// TerrainComponent 행 쿠커(Docs/Design/Terrain 9.7.3절).
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>

#include <TerrainTools/Cook/TerrainComponentDataCooker.h>

#include "../TerrainToolsLog.h"
#include "TerrainCookGrass.h"
#include "TerrainCookWarnings.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetNugget/NuggetKey.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Components/TerrainCookedComponentData.h>
#include <Terrain/Edit/TerrainEditDataFormat.h>
#include <Terrain/Edit/TerrainGrassMapKey.h>
#include <Terrain/Grass/TerrainGrassMapFormat.h>
#include <Terrain/Render/TerrainTextureCodec.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <TerrainMaterial/TerrainGrassMaterial.h>
#include <TerrainTools/Cook/TerrainComponentCook.h>
#include <TerrainTools/RenderData/TerrainComponentTexels.h>
#include <TerrainTools/World/TerrainLayerInfoTags.h>

namespace rocks {

namespace {

// 색인에서 layer info의 이름을 찾은 결과다. 값은 쿠킹 키에 들어가므로 바꾸지 않는다.
enum class CookedLayerNameState : uint32 {
    // 색인에 없는 에셋이다.
    Missing = 0,
    // 색인에 있지만 이름 태그가 없다(이름이 없거나, 태그가 생기기 전에 저장했다).
    Untagged = 1,
    Known = 2,
};

struct CookedLayerName {
    CookedLayerNameState state = CookedLayerNameState::Missing;
    StringView name;
};

CookedLayerName FindCookedLayerName(const AssetIndex& index, const AssetId& layerInfo) noexcept {
    // 구멍 layer의 이름은 코드가 정한다.
    if (layerInfo == EngineTerrainHoleLayerId) {
        return CookedLayerName{CookedLayerNameState::Known, EngineTerrainHoleLayerName};
    }

    auto entry = index.FindById(layerInfo);
    if (!entry) {
        return CookedLayerName{};
    }

    for (const PackageTag& tag : entry.Value()->tags) {
        if (tag.key.View() == TerrainLayerInfoNameTag) {
            return CookedLayerName{CookedLayerNameState::Known, tag.value.View()};
        }
    }

    return CookedLayerName{CookedLayerNameState::Untagged, StringView()};
}

// 배치에 적힌 이름을 text에 읽는다. 이름이 없으면 빈 글이다.
Result<void> CookedAllocationName(NamePool* names, Name name, String& text) noexcept {
    if (name.IsNone()) {
        return text.TryAssign(StringView());
    }

    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto lease = names->Acquire(name);
    return lease ? text.TryAssign(lease.Value().View()) : Result<void>::Failure(lease.Error());
}

#if ROCKS_WITH_EDITOR_DATA

// 배치 하나의 layer 이름이 지금도 맞는지 보고 아니면 알린다. saved는 저장된 이름이다.
Result<void> CookedCheckLayerName(CookContext& context, const LevelComponentCookInput& input,
                                  IntVec2 section, const AssetId& layerInfo,
                                  StringView saved) noexcept {
    const CookedLayerName now = FindCookedLayerName(*input.index, layerInfo);
    if (now.state == CookedLayerNameState::Missing) {
        Log::Warning(LogTerrainTools,
                     "Terrain component at section ({X}, {Y}) paints layer '{Name}' with layer "
                     "info {Asset}, which is not in the project; its saved weights are drawn, but "
                     "its collision cannot be cooked",
                     section.x, section.y, saved, layerInfo);
        return terrain_tools::PushCookWarning(context, AssetDiagnosticCode::MissingDependency,
                                              layerInfo);
    }

    if (EqualsIgnoringAsciiCase(now.name, saved)) {
        return Result<void>::Success();
    }

    if (now.state == CookedLayerNameState::Untagged) {
        Log::Warning(LogTerrainTools,
                     "Layer info {Asset}, painted as '{Saved}' by the terrain component at section "
                     "({X}, {Y}), has no name in the project index, so a renamed layer cannot be "
                     "detected; save the layer info again",
                     layerInfo, saved, section.x, section.y);
    } else {
        Log::Warning(LogTerrainTools,
                     "Terrain component at section ({X}, {Y}) was merged when layer info {Asset} "
                     "was named '{Saved}', but it is now named '{Now}'; open the level and save it "
                     "again so that the terrain material finds the layer",
                     section.x, section.y, layerInfo, saved, now.name);
    }

    return terrain_tools::PushCookWarning(context, AssetDiagnosticCode::InvalidSetting, layerInfo);
}

// 저장한 뒤 이름이 바뀌거나 없어진 칠 layer를 알린다.
Result<void> CookedCheckLayerNames(CookContext& context, const LevelComponentCookInput& input,
                                   const TerrainComponent& component) noexcept {
    String saved(TerrainAllocator());
    for (const TerrainWeightmapAllocation& allocation : component.weightmapLayerAllocations) {
        if (auto read = CookedAllocationName(input.registry->Names(), allocation.layerName, saved);
            !read) {
            return read;
        }

        if (auto checked = CookedCheckLayerName(context, input, component.sectionBase,
                                                allocation.layerInfo.asset, saved.View());
            !checked) {
            return checked;
        }
    }

    return Result<void>::Success();
}

// component 행을 만든다. 화면 없는 대상은 저장된 값만 확인하고 행을 내지 않는다(그 대상의 충돌도
// 같은 병합과 같은 그림에서 나왔다).
Result<void> CookedComponentRow(CookContext& context, const LevelComponentCookInput& input,
                                const TerrainComponent& component,
                                Array<TerrainCookedGrassMaterial>& grassMaterials,
                                Array<uint8>& out) noexcept {
    // 저장 hook은 편집 데이터가 없는 component에 0 byte를 쓴다.
    const bool empty = input.row->bytes.IsEmpty();
    auto edit = empty ? Result<TerrainComponentEditData>::Failure(ErrorCode::NotFound)
                      : TerrainEditDataFormat::TryRead(input.row->bytes);
    if (!edit && !empty) {
        return Result<void>::Failure(edit.Error());
    }

    // 병합이 남은 채 저장된 값은 편집 소스보다 낡았다(5.4절).
    if (!edit || edit.Value().merged.pending != TerrainMergeKind::None) {
        Log::Error(LogTerrainTools,
                   "Terrain component at section ({X}, {Y}) was saved before its terrain update "
                   "finished and cannot be cooked; open the level, wait for the terrain update and "
                   "save it "
                   "again",
                   component.sectionBase.x, component.sectionBase.y);
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 로드하지 않은 레벨의 패치가 빠진 땅은 내보내지 않는다(15.7절).
    for (const TerrainAppliedPatch& patch : edit.Value().merged.patches) {
        if (patch.missing) {
            auto level = input.index->FindById(patch.level);
            Log::Error(LogTerrainTools,
                       "Terrain component at section ({X}, {Y}) was updated while level {Level} "
                       "'{Path}' was not loaded, so the terrain patches of that level are missing "
                       "and the component cannot be cooked; load that level together with the "
                       "terrain, wait for the terrain update and save the terrain again",
                       component.sectionBase.x, component.sectionBase.y, patch.level,
                       level ? level.Value()->path.View() : StringView());
            return Result<void>::Failure(ErrorCode::NotReady);
        }
    }

    // 낡은 brush의 결과나 임시 값으로 만든 땅은 내보내지 않는다(18.6절). 쿠킹은 brush를 돌리지
    // 않는다.
    for (const TerrainBrushStageData& stage : edit.Value().merged.brushStages) {
        if (stage.StaleKinds() != TerrainMergeKind::None) {
            Log::Error(
                LogTerrainTools,
                "Terrain component at section ({X}, {Y}) was saved before the script brushes "
                "of edit layer {Layer} finished and cannot be cooked; open the level, wait "
                "for the brushes and save it again",
                component.sectionBase.x, component.sectionBase.y, stage.layer);
            return Result<void>::Failure(ErrorCode::NotReady);
        }
    }

    Array<uint8> grassMap(TerrainAllocator());
    if (auto grass = terrain_tools::CookGrassMap(context, input, component, edit.Value(),
                                                 grassMaterials, grassMap);
        !grass) {
        return grass;
    }

    if (context.profile != nullptr && context.profile->graphicsBackends.IsEmpty()) {
        return Result<void>::Success();
    }

    auto texels =
        TerrainComponentTexels::Create(component.subsectionSizeQuads, component.numSubsections);
    if (!texels ||
        component.componentSizeQuads != component.subsectionSizeQuads * component.numSubsections) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto checked = CookedCheckLayerNames(context, input, component); !checked) {
        return checked;
    }

    auto cooked = TerrainComponentCook::Build(texels.Value(), edit.Value().merged,
                                              component.weightmapLayerAllocations.View());
    if (!cooked) {
        return Result<void>::Failure(cooked.Error());
    }

    cooked.Value().grassMap = Move(grassMap);
    return cooked.Value().TryWrite(out);
}

#endif

// 노드를 빌려 use(const TerrainComponent&)를 부른다.
template <class Use>
Result<void> CookedWithComponent(const LevelComponentCookInput& input, Use&& use) noexcept {
    auto borrowed = input.registry->Resolve<TerrainComponent>(input.access, input.node);
    auto component =
        borrowed ? borrowed.Value().Get() : Result<TerrainComponent*>::Failure(borrowed.Error());
    return component ? use(static_cast<const TerrainComponent&>(*component.Value()))
                     : Result<void>::Failure(component.Error());
}

} // namespace

Result<void> TerrainComponentDataCooker::WriteLevelKey(NuggetKeyWriter& writer,
                                                       const AssetIndexEntry&,
                                                       const AssetIndex&) const noexcept {
    writer.WriteU32(TerrainCookedComponentData::Version);
    writer.WriteU32(TerrainTextureCodec::Version);
    writer.WriteU32(TerrainGrassMapFormat::PackedVersion);
#if ROCKS_WITH_EDITOR_DATA
    writer.WriteU32(TerrainGrassMapKeyVersion);
    writer.WriteU32(TerrainGrassMaterial::HashVersion);
#endif
    return Result<void>::Success();
}

Result<void>
TerrainComponentDataCooker::WriteEmbeddedLevelKey(NuggetKeyWriter& writer,
                                                  const AssetIndexEntry& embedded,
                                                  const AssetIndex& index) const noexcept {
#if ROCKS_WITH_EDITOR_DATA
    return terrain_tools::WriteEmbeddedGrassKey(writer, embedded, index);
#else
    (void)writer;
    (void)embedded;
    (void)index;
    return Result<void>::Success();
#endif
}

Result<void>
TerrainComponentDataCooker::WriteComponentKey(NuggetKeyWriter& writer,
                                              const LevelComponentCookInput& input) const noexcept {
    return CookedWithComponent(input, [&](const TerrainComponent& component) noexcept {
        writer.WriteI64(component.componentSizeQuads);
        writer.WriteI64(component.subsectionSizeQuads);
        writer.WriteI64(component.numSubsections);
        writer.WriteList(component.weightmapLayerAllocations.Size());
        String saved(TerrainAllocator());
        for (const TerrainWeightmapAllocation& allocation : component.weightmapLayerAllocations) {
            if (auto read =
                    CookedAllocationName(input.registry->Names(), allocation.layerName, saved);
                !read) {
                return read;
            }

            const CookedLayerName now =
                FindCookedLayerName(*input.index, allocation.layerInfo.asset);
            writer.WriteGuid(allocation.layerInfo.asset.value);
            writer.WriteString(saved.View());
            writer.WriteI64(allocation.textureIndex);
            writer.WriteI64(allocation.channel);
            // 이름은 결과 byte에 들지 않지만, 다시 쿠킹해야 낡은 이름을 알릴 수 있다.
            writer.WriteU32(static_cast<uint32>(now.state));
            writer.WriteString(now.name);
        }

#if ROCKS_WITH_EDITOR_DATA
        return terrain_tools::WriteCookedGrassKey(writer, input, component);
#else
        return Result<void>::Success();
#endif
    });
}

Result<void> TerrainComponentDataCooker::CookComponent(CookContext& context,
                                                       const LevelComponentCookInput& input,
                                                       Array<uint8>& out) const noexcept {
#if ROCKS_WITH_EDITOR_DATA
    return CookedWithComponent(input, [&](const TerrainComponent& component) noexcept {
        return CookedComponentRow(context, input, component, grassMaterials_, out);
    });
#else
    // 쿠킹은 편집 데이터를 읽는 도구 빌드에서만 돈다.
    (void)context;
    (void)input;
    (void)out;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

} // namespace rocks

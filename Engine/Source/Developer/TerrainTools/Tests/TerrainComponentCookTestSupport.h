#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetCooker/CookProcessor.h>
#include <AssetNugget/NuggetKey.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Object/NativeEditData.h>
#include <PhysicsAssets/PhysicsAssetsTypes.h>
#include <TargetProfiles/TargetProfile.h>
#include <Terrain/Layers/TerrainLayerInfo.generated.h>
#include <Terrain/TerrainModule.h>
#include <TerrainTools/Cook/TerrainComponentDataCooker.h>
#include <TerrainTools/World/TerrainLayerInfoTags.h>
#include <TestSupport/Test.h>

#include "TerrainWorldRenderTestSupport.h"

// 지형 component 행을 쿠커에 바로 넘기는 시험 장면이다(Docs/Design/Terrain 9.7.3절).
// TerrainComponentCookTests와 TerrainGrassCookTests가 함께 쓴다.
namespace rocks::test::terrain_component_cook {

using namespace rocks::editor_set_test;
using namespace rocks::test::terrain_world_render;

inline constexpr uint64 CookGrassId = 5491;
inline constexpr uint64 CookRockId = 5492;
inline constexpr StringView CookGrassPath = "/Game/Terrain/CookGrass";

struct CookPlace {
    uint64 layer;
    int32 channel;
};

// component 0과 1은 에디터에서 한 텍스처의 channel을 나눈다.
inline constexpr CookPlace CookFirst[] = {{CookGrassId, 0}, {CookRockId, 1}};
inline constexpr CookPlace CookSecond[] = {{CookGrassId, 2}, {CookRockId, 3}};

// layer info Grass 하나가 있는 색인과 네 component 지형이다. Rock은 색인에 없다.
struct CookScene {
    CookScene(AssetEnv& env, Sources& sources) noexcept
        : assets(env, sources), tokens(env.allocator), bytes(TerrainAllocator()),
          warnings(env.allocator), profile(env.allocator) {
        auto path = ParseLogicalPath(env.allocator, CookGrassPath);
        auto grass = env.names.TryIntern("Grass");
        ready = assets.ready && data.ready && path && grass &&
                RegisterTerrainLayerInfoTags(assets.hooks, tokens).IsOk() &&
                assets.set.Create(path.Value(), GeneratedType<TerrainLayerInfo>::Id(),
                                  FixedId(CookGrassId)) &&
                SaveGrassName(grass.Value()) && Place(0, CookFirst) && Place(1, CookSecond) &&
                Paint(0) && Paint(1);
        ready = ready && profile.graphicsBackends.TryEmplaceBack(env.allocator).IsOk() &&
                profile.graphicsBackends[0].TryAssign("D3D12").IsOk();
        context.allocator = &env.allocator;
        context.warnings = &warnings;
        context.profile = &profile;
    }

    // Grass의 이름을 바꿔 저장한다. 색인의 태그가 따른다.
    bool SaveGrassName(Name name) noexcept {
        const ObjectHandle asset = RepresentativeOf(assets.set, CookGrassId);
        return !asset.IsNull() &&
               asset_test::WithBorrow<TerrainLayerInfo>(assets.set.Registry(), asset,
                                                        [name](TerrainLayerInfo& value) noexcept {
                                                            value.layerName = name;
                                                            return true;
                                                        }) &&
               assets.set.Save(FixedId(CookGrassId), assets.lock, EditorSaveOptions{});
    }

    bool Place(usize index, Span<const CookPlace> places) noexcept {
        auto set = data.GetWorld().With<TerrainComponent>(
            data.components[index], [&](TerrainComponent& value) noexcept -> Result<void> {
                for (const CookPlace& place : places) {
                    auto name = data.GetWorld().Objects().Names()->TryIntern(
                        place.layer == CookGrassId ? StringView("Grass") : StringView("Rock"));
                    if (!name) {
                        return Result<void>::Failure(name.Error());
                    }

                    TerrainWeightmapAllocation allocation(TerrainAllocator());
                    allocation.layerInfo.asset = FixedId(place.layer);
                    allocation.layerName = name.Value();
                    allocation.channel = place.channel;
                    if (auto added = value.weightmapLayerAllocations.TryPushBack(Move(allocation));
                        !added) {
                        return added;
                    }
                }

                return Result<void>::Success();
            });
        return set.IsOk();
    }

    // Grass의 병합 weight를 정점마다 다른 값으로 채운다. Rock은 배치만 있고 weight가 없다.
    bool Paint(usize index) noexcept {
        auto set = data.GetWorld().With<TerrainComponent>(
            data.components[index], [&](TerrainComponent& value) noexcept -> Result<void> {
                Array<TerrainMergedWeights>& weights = value.EditData()->merged.weights;
                if (auto added = weights.TryEmplaceBack(); !added) {
                    return Result<void>::Failure(added.Error());
                }

                TerrainMergedWeights& layer = weights.Last();
                layer.layerInfo = FixedId(CookGrassId);
                if (auto sized = layer.weights.TryResize(static_cast<usize>(DataSide) * DataSide);
                    !sized) {
                    return sized;
                }

                for (usize vertex = 0; vertex < layer.weights.Size(); ++vertex) {
                    layer.weights[vertex] = static_cast<uint8>(30 + index * 20 + vertex);
                }

                return Result<void>::Success();
            });
        return set.IsOk();
    }

    // component가 레벨에 저장하는 편집 byte를 행으로 만든다.
    LevelComponentCookInput Input(usize index) noexcept {
        bytes.Clear();
        CHECK(data.GetWorld().With<TerrainComponent>(
            data.components[index], [&](TerrainComponent& value) noexcept {
                NativeEditDataWriter writer(bytes, NativeEditDataPurpose::LevelSave);
                return value.WriteNativeEditData(writer);
            }));
        row.type = GeneratedType<TerrainComponent>::Id();
        row.bytes = bytes.View();
        LevelComponentCookInput input;
        input.row = &row;
        input.cookerType = row.type;
        input.registry = &data.GetWorld().Objects();
        input.access = data.GetWorld().Access();
        input.node = data.components[index];
        input.rows = Span<const LevelComponentCookRow>(&row, 1);
        input.index = &assets.project.index;
        return input;
    }

    Result<void> Cook(const LevelComponentCookInput& input, Array<uint8>& out) noexcept {
        out.Clear();
        warnings.Clear();
        ObjectAccessScope scope(input.access);
        return cooker.CookComponent(context, input, out);
    }

    Result<ContentHash> Key(const LevelComponentCookInput& input) noexcept {
        Array<uint8> buffer(TerrainAllocator());
        NuggetKeyWriter writer(buffer);
        ObjectAccessScope scope(input.access);
        if (auto written = cooker.WriteComponentKey(writer, input); !written) {
            return Result<ContentHash>::Failure(written.Error());
        }

        return writer.Finish();
    }

    SaveScene assets;
    Array<AssetTypeHookRegistration> tokens;
    DataScene data;
    Array<uint8> bytes;
    LevelComponentCookRow row;
    Array<CookDiagnostic> warnings;
    TargetProfile profile;
    CookContext context;
    TerrainComponentDataCooker cooker;
    bool ready = false;
};

inline bool CookEnvironment(AssetEnv& env, Sources& sources) noexcept {
    return env.Ready() && RegisterPhysicsAssetsTypes(env.modules).IsOk() &&
           RegisterTerrainTypes(env.modules).IsOk() && MakeSources(env, sources);
}

} // namespace rocks::test::terrain_component_cook

#endif // ROCKS_WITH_EDITOR_DATA

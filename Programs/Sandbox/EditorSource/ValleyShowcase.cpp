#include "ValleyShowcase.h"

#include "PngFile.h"
#include "SandboxSpawn.h"
#include "ScreenHost.h"
#include "ShowcasePicture.h"
#include "SkyCarrierGlide.h"
#include "SkyCarrierGlideLook.h"
#include "SkyCarrierGlidePath.h"
#include "SkyCarrierSky.h"
#include "TerrainShowcaseSupport.h"
#include "ValleyFiles.h"
#include "ValleyGroundDecals.h"
#include "ValleyRoadSplines.h"
#include "ValleyRoadStrips.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/TerrainHeightCodec.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/World/TerrainCreate.h>
#include <TerrainTools/World/TerrainCreateParams.h>
#include <TerrainTools/World/TerrainHeightExport.h>
#include <TerrainTools/World/TerrainWeightExport.h>
#include <World/Actor.generated.h>
#include <World/Camera/CameraComponent.generated.h>
#include <World/Environment/HeightFog.generated.h>
#include <World/Environment/HeightFog.h>
#include <World/Environment/HeightFogComponent.generated.h>
#include <World/Environment/HeightFogComponent.h>
#include <World/Environment/SphereReflectionCapture.generated.h>
#include <World/Environment/SphereReflectionCapture.h>
#include <World/Environment/SphereReflectionCaptureComponent.generated.h>
#include <World/Environment/SphereReflectionCaptureComponent.h>
#include <World/World.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>

namespace sandbox {

using namespace rocks;

namespace {

constexpr LogCategory LogValley{"Sandbox.Valley"};

constexpr double CentimetersPerMeter = 100.0;
constexpr int32 SubsectionQuads = 63;
constexpr int32 Subsections = 2;
// 가장 거친 지형 LOD다. 심은 것의 높이를 이 단계까지 재서 정했다(valley_ground.py).
constexpr int32 CoarsestLod = 2;
// 물의 높이(m)다(valley_land.py WATER).
constexpr double WaterHeight = 14.0;

constexpr StringView FilesFolder = "/Sources/Export/Valley";
constexpr const char* LayerNames[ValleyLayerCount] = {"Grass", "Scree", "Rock", "Track"};

// 길을 따라 놓는 메시(ValleyStripMesh의 차례)와, 놓인 자리를 적어 두는 파일이다.
constexpr const char* StripMeshes[ValleyStripMeshCount] = {"SM_ValleyTrack", "SM_ValleyFenceA",
                                                           "SM_ValleyFenceB"};
constexpr StringView StripsFile = "valley.strips";

constexpr StringView LensBokehPath = "/Game/SkyCarrier/Textures/T_LensBokeh";

// 심은 종류 하나를 그리는 규칙이다. 거리마다의 모양은 메시의 LOD이고, 렌더러가 인스턴스마다 화면
// 크기로 고른다(make_valley_content.py PLANTS).
struct PlantRule {
    const char* prefix;
    // 여기부터 옅어지고 여기서 사라지는 거리(cm)다.
    int32 fade;
    int32 end;
};

// 이름이 prefix로 시작하는 첫 줄을 쓴다.
constexpr PlantRule PlantRules[] = {{"Fir", 1800000, 1800000}, {"Broad", 1800000, 1800000},
                                    {"Small", 700000, 800000}, {"Sapling", 700000, 800000},
                                    {"Bush", 35000, 42000},    {"Stone", 90000, 110000},
                                    {"Log", 90000, 110000},    {"Reed", 9000, 12000},
                                    {"Bloom", 22000, 28000},   {"Fern", 22000, 28000}};

// 땅의 한 변을 나누는 구역 수다. 구역마다 컴포넌트 하나라 보이지 않는 구역을 통째로 건너뛴다.
constexpr int32 PlantZones = 8;

// 심은 것과 물의 머티리얼이다. 셰이더 공급이 가라앉기를 기다리는 데 쓴다.
constexpr const char* PlantMaterials[] = {
    "MI_Fir_Leaf_0",     "MI_Fir_Leaf_1",     "MI_Fir_Bark_0",
    "MI_Fir_Bark_1",     "MI_Fir_Far",        "MI_Broad_Leaf_0",
    "MI_Broad_Leaf_1",   "MI_Broad_Bark_0",   "MI_Broad_Bark_1",
    "MI_Broad_Far",      "MI_Small_Leaf_0",   "MI_Small_Leaf_1",
    "MI_Small_Bark_0",   "MI_Small_Bark_1",   "MI_Small_Far",
    "MI_Sapling_Leaf_0", "MI_Sapling_Leaf_1", "MI_Sapling_Bark_0",
    "MI_Sapling_Bark_1", "MI_Sapling_Far",    "MI_Bush_Leaf_0",
    "MI_Bush_Leaf_1",    "MI_Plants_0",       "MI_Plants_1",
    "MI_Stone1",         "MI_Stone2",         "MI_Log",
    "M_ValleyWater",     "M_ValleyFar",       "M_ValleyTrack",
    "M_ValleyFence"};

// 인스턴스 컴포넌트 하나가 담는 가장 많은 수다(렌더러의 한도는 65,536개).
constexpr usize MaxInstances = 60000;

// 반사 캡처의 자리(골짜기 m)와 미치는 반지름(cm)이다.
constexpr Vec3d LakeCapture(4596.0, 4032.0, 44.0);
constexpr float LakeCaptureRadius = 420000.0f;

// 골짜기 바닥에 깔리는 안개다. 첫 겹은 산허리까지 옅게 퍼져 먼 능선을 겹겹이 떼어 놓고, 둘째 겹은
// 물과 풀밭 위에 얇게 눕는다. 하늘의 빛을 받으므로 색은 따로 주지 않는다.
constexpr float FogDensity = 0.011f;
constexpr float FogFalloff = 0.045f;
constexpr float MistDensity = 0.03f;
constexpr float MistFalloff = 0.9f;
constexpr float FogDistance = 60000.0f;
constexpr float FogScattering = 0.55f;

// 컷마다 찍는 자리(컷 길이에 대한 비율)다.
constexpr double CutShares[] = {0.5};

// 땅에 가까이 서서 보는 자리다. 자리와 보는 점은 골짜기 m이고 높이는 그 자리의 땅(물 위면 물)에서
// 잰다.
struct CloseView {
    double eyeX;
    double eyeY;
    double eyeHeight;
    double targetX;
    double targetY;
    double targetHeight;
    float fieldOfView;
};

constexpr CloseView CloseViews[] = {
    // 물가의 꽃과 풀, 물과 땅의 경계.
    {3577.0, 3472.0, 1.0, 3590.0, 3462.0, 0.2, 55.0f},
    {3577.0, 3472.0, 1.7, 3560.0, 3490.0, 0.3, 60.0f},
    // 숲의 가장자리와 나무 밑동.
    {3520.0, 3560.0, 1.7, 3490.0, 3590.0, 2.5, 65.0f},
    {3500.0, 3580.0, 1.7, 3492.0, 3588.0, 0.4, 60.0f},
    // 물 위에서 본 건너편이다. 산이 물에 비친다.
    {4300.0, 3900.0, 6.0, 5000.0, 3400.0, 60.0, 65.0f},
    // 길: 물가의 길을 선 높이와 낮게 나는 높이에서, 갈림길, 갈지자 비탈, 고개 앞의 굽이, 남쪽
    // 골짜기.
    {3534.4, 3422.9, 1.7, 3558.1, 3441.2, 0.0, 60.0f},
    {3502.5, 3398.7, 18.0, 3655.3, 3576.2, 0.0, 60.0f},
    {3562.8, 2856.4, 14.0, 3717.3, 2787.6, 8.0, 60.0f},
    {3800.0, 2350.0, 90.0, 3790.0, 1700.0, 20.0, 60.0f},
    {3882.9, 1469.6, 1.7, 3916.8, 1448.6, 0.0, 60.0f},
    {5011.7, 5401.4, 16.0, 4914.6, 5623.0, 0.0, 60.0f},
};

static_assert(sizeof(CloseViews) / sizeof(CloseViews[0]) == 11);

// 카메라를 바꾸고 셰이더 공급이 가라앉은 뒤 화면을 남길 때까지 더 그리는 프레임 수다.
constexpr uint64 SettleFrames = 150;
// 바꾼 카메라가 렌더 장면에 닿을 때까지의 프레임 수다. 그 뒤에 온전한 프레임을 기다린다.
constexpr uint64 ViewReachFrames = 30;
// 장면을 기다리는 동안의 게임 시간 배율이다. 1분을 기다려도 구름이 10 cm 안에서만 움직인다.
constexpr double HeldTimeDilation = 0.0001;
constexpr uint32 ScratchSlot = 200;

Result<void> SpawnFailed(ErrorCode error) noexcept {
    return Result<void>::Failure(error);
}

const PlantRule* RuleOf(StringView name) noexcept {
    for (const PlantRule& rule : PlantRules) {
        if (name.StartsWith(StringView(rule.prefix))) {
            return &rule;
        }
    }

    return nullptr;
}

// 땅의 가장 가까운 정점의 높이(m)다. 물에 잠긴 곳은 물의 높이다.
double GroundAt(const ValleyLand& land, double x, double y) noexcept {
    const auto index = [&land](double metres) noexcept {
        return static_cast<usize>(math::Clamp(metres / static_cast<double>(land.cell) + 0.5, 0.0,
                                              static_cast<double>(land.size - 1)));
    };
    const usize vertex = index(y) * static_cast<usize>(land.size) + index(x);
    const double height =
        static_cast<double>(TerrainHeightCodec::ToLocalHeight(land.heights[vertex])) *
        static_cast<double>(land.cell);
    return math::Max(height, WaterHeight);
}

// 다 정한 뒤 스폰을 끝내는 인스턴스 컴포넌트 하나를 둔다.
Result<void> SpawnInstances(World& world, AssetId mesh, const PlantRule& rule,
                            Span<const Transform> places) noexcept {
    auto actor = world.SpawnActorDeferred<Actor>(SpawnParams::At(Transform::Identity()));
    if (!actor) {
        return SpawnFailed(actor.Error());
    }

    auto component = world.AddComponent<InstancedStaticMeshComponent>(actor.Value());
    if (!component) {
        return SpawnFailed(component.Error());
    }

    SystemAllocator allocator;
    SoftObjectRef<StaticMesh> reference(allocator);
    reference.asset = mesh;
    auto set = world.With<InstancedStaticMeshComponent>(
        component.Value(), [&](InstancedStaticMeshComponent& value) noexcept -> Result<void> {
            value.SetMobility(ComponentMobility::Static);
            value.SetAffectDistanceFieldLighting(false);
            value.SetAffectDynamicIndirectLighting(false);
            value.SetVisibleInRayTracing(false);
            value.SetReceivesDecals(false);
            value.SetGenerateOverlapEvents(false);
            value.SetCanEverAffectNavigation(false);
            value.SetCullDistances(rule.fade, rule.end);
            if (auto off = value.SetDisableCollision(true); !off) {
                return off;
            }

            if (auto off = value.SetCollisionEnabled(CollisionEnabled::NoCollision); !off) {
                return off;
            }

            if (auto given = value.SetStaticMesh(reference); !given) {
                return given;
            }

            return value.AddInstances(places);
        });
    if (!set) {
        return set;
    }

    return world.FinishSpawning(actor.Value());
}

} // namespace

ValleyShowcase::ValleyShowcase(Allocator& allocator, EditorPackageSet& packages,
                               const char* capturePath, Optional<double> tourStart,
                               const char* shots, double clock) noexcept
    : allocator_(allocator), packages_(packages), capturePath_(capturePath), shots_(shots),
      supply_(allocator), materials_(allocator), cameras_(allocator), numbers_(allocator),
      clockSeconds_(clock), tourStart_(tourStart) {
}

Result<void> ValleyShowcase::Populate(World& world) noexcept {
    ValleyLand land(allocator_);
    ContentHash ground;
    Array<ValleyPlants> plants(allocator_);
    String path(allocator_);
    const auto use = [&](StringView name) noexcept -> Result<void> {
        path.Clear();
        for (const StringView part : {packages_.Layout().Root(), StringView(FilesFolder), name}) {
            if (auto named = path.TryAppend(part); !named) {
                return named;
            }
        }

        return Result<void>::Success();
    };
    // 스플라인은 편집 World에만 있다. 게임 World(화면으로 볼 때)에는 저장하는 실행이 길까지 만들어
    // 둔 땅을 그대로 놓는다.
    const bool edits = world.Kind() == WorldKind::Editor;
    if (auto named = use(edits ? "/valley.land" : "/valley.ground"); !named) {
        return named;
    }

    if (auto read = edits ? ReadValleyLand(allocator_, path.View(), land)
                          : ReadValleyGround(allocator_, path.View(), land, ground);
        !read) {
        return read;
    }

    const double extent = (land.size - 1) * static_cast<double>(land.cell);
    if (extent != SkyCarrierValleyExtent) {
        Log::Error(LogValley, "The land is {Extent} m wide, but the flight expects {Expected} m",
                   extent, SkyCarrierValleyExtent);
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto spawned = SpawnLand(world, land); !spawned) {
        return spawned;
    }

    if (edits) {
        if (auto named = use("/valley.roads"); !named) {
            return named;
        }

        Array<ValleyRoadStrip> strips(allocator_);
        if (auto made = MakeRoads(world, path.View(), extent, land, strips); !made) {
            return made;
        }

        // 심을 자리는 길까지 만든 땅에서 정한다. 땅이 달라졌으면 다시 정해야 한다.
        if (auto named = use(""); !named) {
            return named;
        }

        if (auto written =
                WriteValleyGround(allocator_, path.View(), "valley.ground", land, ground);
            !written) {
            return written;
        }

        if (auto written = WriteValleyStrips(allocator_, path.View(), StripsFile, ground, strips);
            !written) {
            return written;
        }
    } else {
        if (auto processed = ProcessShowcaseTerrain(world, terrainGuid_, packages_); !processed) {
            return processed;
        }

        if (auto named = use("/valley.strips"); !named) {
            return named;
        }

        Array<ValleyRoadStrip> strips(allocator_);
        if (auto read = ReadValleyStrips(allocator_, path.View(), ground, strips); !read) {
            return read;
        }

        AssetId meshes[ValleyStripMeshCount];
        if (auto found = FindStripMeshes(meshes); !found) {
            return found;
        }

        if (auto spawned = SpawnValleyRoadStrips(world, meshes, strips.View()); !spawned) {
            return spawned;
        }
    }

    if (auto named = use("/valley.plants"); !named) {
        return named;
    }

    if (auto read = ReadValleyPlants(allocator_, path.View(), extent, ground, plants); !read) {
        return read;
    }

    for (const ValleyPlants& kind : plants) {
        if (auto planted = Plant(world, kind); !planted) {
            return planted;
        }
    }

    if (auto named = use("/valley.decals"); !named) {
        return named;
    }

    if (auto laid = LayDecals(world, path.View(), extent, ground); !laid) {
        return laid;
    }

    if (auto spawned = SpawnHorizon(world); !spawned) {
        return spawned;
    }

    if (auto spawned = SpawnFog(world); !spawned) {
        return spawned;
    }

    if (auto spawned = SpawnReflections(world); !spawned) {
        return spawned;
    }

    if (auto collected = CollectTerrainMaterials(world, terrainGuid_, allocator_, materials_);
        !collected) {
        return collected;
    }

    for (const char* name : PlantMaterials) {
        auto material = FindAsset("Materials", StringView(name));
        if (!material) {
            return Result<void>::Failure(material.Error());
        }

        if (auto added = materials_.TryPushBack(material.Value()); !added) {
            return added;
        }
    }

    // 가까운 화면의 높이는 땅을 알아야 정하므로 카메라의 자리를 지금 적어 둔다.
    for (usize index = 0; index < CloseViewCount; ++index) {
        const CloseView& view = CloseViews[index];
        closeEyes_[index] = SkyCarrierValleyToWorld(
            Vec3d(view.eyeX, view.eyeY, GroundAt(land, view.eyeX, view.eyeY) + view.eyeHeight));
        closeTargets_[index] = SkyCarrierValleyToWorld(
            Vec3d(view.targetX, view.targetY,
                  GroundAt(land, view.targetX, view.targetY) + view.targetHeight));
    }

    return supply_.SetMaterials(materials_.View());
}

Result<AssetId> ValleyShowcase::FindAsset(const char* folder, StringView name) noexcept {
    char text[160];
    FixedStringBuilder path{Span<char>(text)};
    if (!path.TryAppendFormat("/Game/SkyCarrier/Valley/{}/{}", StringView(folder), name)) {
        return Result<AssetId>::Failure(ErrorCode::CapacityExceeded);
    }

    auto logical = ParseLogicalPath(allocator_, path.View());
    if (!logical) {
        return Result<AssetId>::Failure(logical.Error());
    }

    auto found = packages_.Index()->FindByPath(logical.Value());
    if (!found) {
        Log::Error(LogValley, "{Path} was not found ({Error}); run {Script}", path.View(),
                   ErrorCodeName(found.Error()),
                   StringView("SkyCarrierContent/Sources/Valley/make_valley_content.py"));
        return Result<AssetId>::Failure(found.Error());
    }

    return Result<AssetId>::Success(found.Value()->id);
}

Result<void> ValleyShowcase::SpawnLand(World& world, const ValleyLand& land) noexcept {
    constexpr int32 ComponentQuads = SubsectionQuads * Subsections;
    if ((land.size - 1) % ComponentQuads != 0) {
        Log::Error(LogValley, "A land of {Size} vertices does not fill whole terrain components",
                   land.size);
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    TerrainCreateTargetLayer layers[ValleyLayerCount];
    for (usize layer = 0; layer < ValleyLayerCount; ++layer) {
        auto name = world.Objects().Names()->TryIntern(StringView(LayerNames[layer]));
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        char text[32];
        FixedStringBuilder info{Span<char>(text)};
        if (!info.TryAppendFormat("LI_{}", StringView(LayerNames[layer]))) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        auto asset = FindAsset("Ground", info.View());
        if (!asset) {
            return Result<void>::Failure(asset.Error());
        }

        layers[layer].name = name.Value();
        layers[layer].layerInfo = asset.Value();
        layers[layer].weights = land.weights[layer].View();
    }

    auto material = FindAsset("Materials", "M_ValleyGround");
    if (!material) {
        return Result<void>::Failure(material.Error());
    }

    // 세 축의 scale이 같아야 옆에서 투영한 텍스처가 찌그러지지 않는다.
    const double scale = static_cast<double>(land.cell) * CentimetersPerMeter;
    TerrainCreateParams params;
    params.sizing.subsectionSizeQuads = SubsectionQuads;
    params.sizing.numSubsections = Subsections;
    params.sizing.componentCountX = (land.size - 1) / ComponentQuads;
    params.sizing.componentCountY = params.sizing.componentCountX;
    params.scale = Vec3d(scale, scale, scale);
    params.material = material.Value();
    params.targetLayers = Span<const TerrainCreateTargetLayer>(layers, ValleyLayerCount);
    TerrainDiscardChangeSink sink;
    auto terrain = CreateTerrain(world, params, land.heights.View(), sink);
    if (!terrain) {
        return Result<void>::Failure(terrain.Error());
    }

    auto guid = world.With<Terrain>(terrain.Value(), [](Terrain& value) noexcept {
        value.maxLodLevel = CoarsestLod;
        return value.terrainGuid;
    });
    if (!guid) {
        return Result<void>::Failure(guid.Error());
    }

    terrainGuid_ = guid.Value();
    terrain_ = terrain.Value();
    return Result<void>::Success();
}

Result<void> ValleyShowcase::FindStripMeshes(Span<AssetId> out) noexcept {
    for (usize kind = 0; kind < ValleyStripMeshCount; ++kind) {
        auto mesh = FindAsset("Meshes", StringView(StripMeshes[kind]));
        if (!mesh) {
            return Result<void>::Failure(mesh.Error());
        }

        out[kind] = mesh.Value();
    }

    return Result<void>::Success();
}

Result<void> ValleyShowcase::MakeRoads(World& world, StringView path, double extent,
                                       ValleyLand& land, Array<ValleyRoadStrip>& strips) noexcept {
    ValleyRoads roads(allocator_);
    if (auto read = ReadValleyRoads(allocator_, path, extent, roads); !read) {
        return read;
    }

    auto track = world.Objects().Names()->TryIntern(StringView(LayerNames[ValleyLayerCount - 1]));
    if (!track) {
        return Result<void>::Failure(track.Error());
    }

    AssetId meshes[ValleyStripMeshCount];
    if (auto found = FindStripMeshes(meshes); !found) {
        return found;
    }

    if (auto made = SpawnValleyRoads(world, terrain_, terrainGuid_, roads, track.Value(), meshes);
        !made) {
        return made;
    }

    if (auto processed = ProcessShowcaseTerrain(world, terrainGuid_, packages_); !processed) {
        return processed;
    }

    if (auto read = ReadGround(world, land); !read) {
        return read;
    }

    if (auto checked = CheckValleyRoads(land, roads); !checked) {
        return checked;
    }

    uint32 least = 0;
    for (const ValleyRoadSegment& segment : roads.segments) {
        least += segment.kind != ValleyRoadKind::Shape ? 1 : 0;
    }

    return PlaceValleyRoadStrips(world, terrainGuid_, packages_, meshes, least, strips);
}

Result<void> ValleyShowcase::ReadGround(World& world, ValleyLand& land) noexcept {
    const usize count = land.heights.Size();
    TerrainHeightImage heights;
    if (auto read = ReadTerrainMergedHeights(world, terrainGuid_, heights); !read) {
        return read;
    }

    if (heights.values.Size() != count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    land.heights.Clear();
    if (auto kept = land.heights.TryAppend(heights.values.View()); !kept) {
        return kept;
    }

    for (usize layer = 0; layer < ValleyLayerCount; ++layer) {
        char text[32];
        FixedStringBuilder name{Span<char>(text)};
        if (!name.TryAppendFormat("LI_{}", StringView(LayerNames[layer]))) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        auto info = FindAsset("Ground", name.View());
        if (!info) {
            return Result<void>::Failure(info.Error());
        }

        TerrainWeightImage weights;
        if (auto read = ReadTerrainMergedWeights(world, terrainGuid_, info.Value(), weights);
            !read) {
            return read;
        }

        if (weights.values.Size() != count) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        land.weights[layer].Clear();
        if (auto kept = land.weights[layer].TryAppend(weights.values.View()); !kept) {
            return kept;
        }
    }

    return Result<void>::Success();
}

Result<void> ValleyShowcase::Plant(World& world, const ValleyPlants& plants) noexcept {
    const PlantRule* rule = RuleOf(plants.Name());
    if (rule == nullptr) {
        Log::Error(LogValley, "There is no rule for drawing plants of kind {Kind}", plants.Name());
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    char text[48];
    FixedStringBuilder name{Span<char>(text)};
    if (!name.TryAppendFormat("SM_{}", plants.Name())) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    auto mesh = FindAsset("Meshes", name.View());
    if (!mesh) {
        return Result<void>::Failure(mesh.Error());
    }

    const auto zoneOf = [](double at) noexcept {
        const double side = SkyCarrierValleyExtent * CentimetersPerMeter;
        return math::Clamp(static_cast<int32>((at / side + 0.5) * PlantZones), 0, PlantZones - 1);
    };
    uint32 components = 0;
    Array<Transform> places(allocator_);
    for (int32 wanted = 0; wanted < PlantZones * PlantZones; ++wanted) {
        places.Clear();
        for (const Transform& place : plants.places) {
            if (zoneOf(place.translation.y) * PlantZones + zoneOf(place.translation.x) != wanted) {
                continue;
            }

            if (auto added = places.TryPushBack(place); !added) {
                return added;
            }
        }

        for (usize first = 0; first < places.Size(); first += MaxInstances) {
            const usize count = math::Min(MaxInstances, places.Size() - first);
            if (auto spawned = SpawnInstances(world, mesh.Value(), *rule,
                                              Span<const Transform>(places.Data() + first, count));
                !spawned) {
                return spawned;
            }

            ++components;
        }
    }

    Log::Info(LogValley, "{Kind}: {Count} planted, {Components} instance components", plants.Name(),
              plants.places.Size(), components);
    return Result<void>::Success();
}

Result<void> ValleyShowcase::LayDecals(World& world, StringView path, double extent,
                                       const ContentHash& ground) noexcept {
    Array<ValleyDecals> decals(allocator_);
    if (auto read = ReadValleyDecals(allocator_, path, extent, ground, decals); !read) {
        return read;
    }

    for (const ValleyDecals& kind : decals) {
        char text[48];
        FixedStringBuilder name{Span<char>(text)};
        if (!name.TryAppendFormat("MI_Decal{}", kind.Name())) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        auto material = FindAsset("Materials", name.View());
        if (!material) {
            return Result<void>::Failure(material.Error());
        }

        // 화면으로 볼 때 셰이더 공급이 데칼의 재질도 기다린다.
        if (auto waited = materials_.TryPushBack(material.Value()); !waited) {
            return waited;
        }

        if (auto spawned = SpawnValleyDecals(world, material.Value(), kind.places.View());
            !spawned) {
            return spawned;
        }

        Log::Info(LogValley, "{Kind}: {Count} decals", kind.Name(), kind.places.Size());
    }

    return Result<void>::Success();
}

Result<void> ValleyShowcase::SpawnHorizon(World& world) noexcept {
    auto water = FindAsset("Meshes", "SM_ValleyWater");
    auto far = FindAsset("Meshes", "SM_ValleyFar");
    if (!water || !far) {
        return Result<void>::Failure(!water ? water.Error() : far.Error());
    }

    Transform at = Transform::Identity();
    if (auto spawned = SpawnMesh(world, far.Value(), at); !spawned) {
        return spawned;
    }

    at.translation.z = WaterHeight * CentimetersPerMeter;
    return SpawnMesh(world, water.Value(), at);
}

Result<void> ValleyShowcase::SpawnReflections(World& world) noexcept {
    Transform at = Transform::Identity();
    at.translation = SkyCarrierValleyToWorld(LakeCapture);
    auto actor = world.SpawnActorDeferred<SphereReflectionCapture>(SpawnParams::At(at));
    if (!actor) {
        return SpawnFailed(actor.Error());
    }

    auto capture = world.With<Actor>(actor.Value(),
                                     [](Actor& value) noexcept { return value.RootComponent(); });
    if (!capture) {
        return SpawnFailed(capture.Error());
    }

    auto set = world.With<SphereReflectionCaptureComponent>(
        capture.Value(), [](SphereReflectionCaptureComponent& value) noexcept {
            return value.SetInfluenceRadius(LakeCaptureRadius);
        });
    if (!set) {
        return set;
    }

    return world.FinishSpawning(actor.Value());
}

Result<void> ValleyShowcase::SpawnFog(World& world) noexcept {
    Transform at = Transform::Identity();
    at.translation.z = WaterHeight * CentimetersPerMeter;
    auto actor = world.SpawnActorDeferred<HeightFog>(SpawnParams::At(at));
    if (!actor) {
        return SpawnFailed(actor.Error());
    }

    auto root = world.With<Actor>(actor.Value(),
                                  [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root) {
        return SpawnFailed(root.Error());
    }

    HeightFogSettings settings;
    settings.fogDensity = FogDensity;
    settings.fogHeightFalloff = FogFalloff;
    settings.secondFogData.fogDensity = MistDensity;
    settings.secondFogData.fogHeightFalloff = MistFalloff;
    settings.enableVolumetricFog = true;
    settings.volumetricFogDistance = FogDistance;
    settings.volumetricFogScatteringDistribution = FogScattering;
    auto set =
        world.With<HeightFogComponent>(root.Value(), [&settings](HeightFogComponent& fog) noexcept {
            return fog.SetSettings(settings);
        });
    if (!set) {
        return set;
    }

    fog_ = root.Value();
    return world.FinishSpawning(actor.Value());
}

Result<void> ValleyShowcase::SpawnSurroundings(World& world) noexcept {
    auto clouds = FindAsset("Materials", "M_ValleyClouds");
    if (!clouds) {
        return Result<void>::Failure(clouds.Error());
    }

    // 모양 에셋은 데모의 것이라 이 폴더 밖에 있다. 없으면 둥근 모양이다.
    SkyCarrierSkyAssets assets;
    assets.valleyClouds = clouds.Value();
    if (auto path = ParseLogicalPath(allocator_, LensBokehPath)) {
        if (auto bokeh = packages_.Index()->FindByPath(path.Value())) {
            assets.lensBokeh = bokeh.Value()->id;
        }
    }

    return SpawnSkyCarrierSky(world, SkyCarrierSkyKind::Valley, assets, sky_);
}

Result<void> ValleyShowcase::SpawnCameras(World& world) noexcept {
    uint32 number = 0;
    const auto place = [&](const Vec3d& eye, const Rotator<double>& rotation,
                           float fieldOfView) noexcept -> Result<void> {
        const uint32 shot = number++;
        if (!TakesShot(shot)) {
            return Result<void>::Success();
        }

        if (auto numbered = numbers_.TryPushBack(shot); !numbered) {
            return numbered;
        }

        Transform at = Transform::Identity();
        at.translation = eye;
        at.rotation = rotation.ToQuaternion();
        auto actor = world.SpawnActor<Actor>();
        if (!actor) {
            return SpawnFailed(actor.Error());
        }

        auto camera = world.AddComponent<CameraComponent>(actor.Value());
        if (!camera) {
            return SpawnFailed(camera.Error());
        }

        // 비행은 카메라를 액터의 루트에서 찾는다.
        auto rooted = world.With<Actor>(actor.Value(), [&](Actor& value) noexcept {
            return value.SetRootComponent(camera.Value());
        });
        if (!rooted) {
            return rooted;
        }

        auto set = world.With<CameraComponent>(
            camera.Value(), [&](CameraComponent& value) noexcept -> Result<void> {
                if (auto placed = value.SetRelativeTransform(at); !placed) {
                    return placed;
                }

                return value.SetFieldOfView(fieldOfView);
            });
        if (!set) {
            return set;
        }

        return cameras_.TryPushBack(actor.Value());
    };

    if (IsMoment()) {
        const ShowcaseTourPose pose = SkyCarrierGlideCameraAt(tourStart_.Value());
        return place(pose.location, pose.rotation, static_cast<float>(pose.fieldOfView));
    }

    for (uint32 cut = 0; cut < SkyCarrierGlideCutCount; ++cut) {
        const double start = SkyCarrierGlideCutStart(cut);
        for (const double share : CutShares) {
            const ShowcaseTourPose pose =
                SkyCarrierGlideCameraAt(start + share * (SkyCarrierGlideCutStart(cut + 1) - start));
            if (auto placed =
                    place(pose.location, pose.rotation, static_cast<float>(pose.fieldOfView));
                !placed) {
                return placed;
            }
        }
    }

    for (usize index = 0; index < CloseViewCount; ++index) {
        if (auto placed =
                place(closeEyes_[index],
                      Rotator<double>::FromDirection(closeTargets_[index] - closeEyes_[index]),
                      CloseViews[index].fieldOfView);
            !placed) {
            return placed;
        }
    }

    if (cameras_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

bool ValleyShowcase::TakesShot(uint32 number) const noexcept {
    if (shots_ == nullptr) {
        return true;
    }

    // 숫자가 아닌 글자에서 앞의 번호가 끝난다.
    uint32 read = 0;
    bool digits = false;
    for (const char* at = shots_;; ++at) {
        if (*at >= '0' && *at <= '9') {
            read = read * 10 + static_cast<uint32>(*at - '0');
            digits = true;
            continue;
        }

        if (digits && read == number) {
            return true;
        }

        if (*at == '\0') {
            return false;
        }

        read = 0;
        digits = false;
    }
}

bool ValleyShowcase::Fail(const char* what, ErrorCode error) noexcept {
    Log::Error(LogValley, "The valley showcase could not {What}: {Error}", StringView(what),
               ErrorCodeName(error));
    failed_ = true;
    return true;
}

bool ValleyShowcase::IsMoment() const noexcept {
    return capturePath_ != nullptr && tourStart_.HasValue();
}

Result<void> ValleyShowcase::SetLook(World& world, uint32 look) noexcept {
    const ObjectHandle fogs[] = {fog_};
    return SetSkyCarrierGlideLook(world, sky_, fogs, look);
}

Result<bool> ValleyShowcase::HoldClock(World& world, bool ready) noexcept {
    // 정한 시각까지는 그대로 흐른다.
    if (!held_ && world.Clock().GameTimeSeconds() < clockSeconds_) {
        return Result<bool>::Success(false);
    }

    if (held_ == ready) {
        auto applied = world.SetTimeDilation(ready ? 1.0 : HeldTimeDilation);
        if (!applied) {
            return Result<bool>::Failure(applied.Error());
        }

        held_ = !ready;
    }

    return Result<bool>::Success(ready);
}

bool ValleyShowcase::Fly(const SourceShowcaseFrame& frame) noexcept {
    const double now = frame.world.Clock().GameTimeSeconds();
    if (!flying_) {
        // 시작하는 자리에서 셰이더와 화면이 가라앉기를 기다린다.
        flown_ = math::Clamp(tourStart_.Value(), 0.0, SkyCarrierGlideSeconds);
    } else {
        flown_ += now - worldSeconds_;
    }

    worldSeconds_ = now;
    if (flown_ >= SkyCarrierGlideSeconds) {
        Log::Info(LogValley, "The flight ended at frame {Frame}", frame.number);
        return true;
    }

    const uint32 cut = SkyCarrierGlideCutAt(flown_);
    if (cut != cut_) {
        cut_ = cut;
        if (auto lit = SetLook(frame.world, cut); !lit) {
            return Fail("change its light", lit.Error());
        }

        auto director =
            frame.world.With<PlayerController>(frame.player, [](PlayerController& value) noexcept {
                return value.CameraDirectorHandle();
            });
        if (director) {
            (void)frame.world.With<CameraDirector>(
                director.Value(),
                [](CameraDirector& value) noexcept { value.SetCameraCutThisFrame(); });
        }
    }

    const ShowcaseTourPose pose = SkyCarrierGlideCameraAt(flown_);
    auto moved = frame.world.With<Actor>(
        cameras_[0], [](Actor& value) noexcept { return value.RootComponent(); });
    if (!moved) {
        return Fail("move its camera", moved.Error());
    }

    auto set = frame.world.With<CameraComponent>(
        moved.Value(), [&pose](CameraComponent& value) noexcept -> Result<void> {
            Transform at = Transform::Identity();
            at.translation = pose.location;
            at.rotation = pose.rotation.ToQuaternion();
            if (auto placed = value.SetRelativeTransform(at); !placed) {
                return placed;
            }

            return value.SetFieldOfView(static_cast<float>(pose.fieldOfView));
        });
    if (!set) {
        return Fail("move its camera", set.Error());
    }

    // 영상은 날기 시작할 때의 구름이 늘 같게 한다.
    if (!flying_ && frame.screen.HasVideo()) {
        if (auto held = HoldClock(frame.world, supply_.IsSettled()); !held) {
            return Fail("hold its clock", held.Error());
        }
    }

    if (!flying_ && supply_.IsSettled() &&
        frame.number >= math::Max(supply_.SettledFrame(), viewFrame_) + SettleFrames) {
        flying_ = true;
        // 소스 쇼케이스는 갈무리를 스스로 요청한다. 여기서 요청하면 영상에 비행만 담긴다.
        if (frame.screen.HasVideo()) {
            if (auto requested = frame.screen.RequestCapture(); !requested) {
                return Fail("record its flight", requested.Error());
            }
        }

        Log::Info(LogValley, "The flight starts at frame {Frame}, {Seconds} s into the glide",
                  frame.number, flown_);
    }

    return false;
}

bool ValleyShowcase::Update(const SourceShowcaseFrame& frame) noexcept {
    if (failed_ || (surrounded_ && shot_ == cameras_.Size())) {
        return true;
    }

    if (!surrounded_) {
        surrounded_ = true;
        if (auto spawned = SpawnSurroundings(frame.world); !spawned) {
            return Fail("light its land", spawned.Error());
        }

        if (auto spawned = SpawnCameras(frame.world); !spawned) {
            return Fail("place its cameras", spawned.Error());
        }

        return false;
    }

    (void)supply_.Update(frame.connection, frame.shaders, frame.sourceBusy, frame.number);
    if (supply_.IsSettled() && supply_.Counts().failed != 0) {
        return Fail("draw its materials", ErrorCode::NotFound);
    }

    if (capturePath_ != nullptr) {
        if (!captureRequested_) {
            if (auto requested = frame.screen.RequestCapture(); !requested) {
                return Fail("request screen captures", requested.Error());
            }

            captureRequested_ = true;
        }

        frame.screen.SetCaptureSlot(ScratchSlot);
    }

    if (captured_) {
        // 앞 프레임에 이 화면을 남겼다.
        captured_ = false;
        viewFrame_ = 0;
        if (++shot_ == cameras_.Size()) {
            return true;
        }
    }

    if (viewFrame_ == 0) {
        if (frame.player.IsNull()) {
            return false;
        }

        auto switched =
            frame.world.With<PlayerController>(frame.player, [&](PlayerController& value) noexcept {
                value.SetViewTargetWithBlend(cameras_[shot_]);
            });
        if (!switched) {
            return Fail("switch its camera", switched.Error());
        }

        // 활공의 카메라가 앞에, 컷마다 같은 수로 있다.
        const usize cut = IsMoment() ? SkyCarrierGlideCutAt(tourStart_.Value())
                                     : numbers_[shot_] / (sizeof(CutShares) / sizeof(CutShares[0]));
        if (auto lit =
                SetLook(frame.world, cut < SkyCarrierGlideCutCount ? static_cast<uint32>(cut)
                                                                   : SkyCarrierGlideRoamingLook);
            !lit) {
            return Fail("change its light", lit.Error());
        }

        viewFrame_ = frame.number;
        clockFrame_ = 0;
        wait_.Restart();
        return false;
    }

    if (capturePath_ == nullptr && tourStart_) {
        return Fly(frame);
    }

    // 화면을 찍지 않으면 첫 카메라에 머문다.
    if (capturePath_ == nullptr) {
        return false;
    }

    if (clockFrame_ == 0) {
        // 여기서부터 화면을 남길 때까지 늘 같은 시간이 흐른다.
        const bool ready = supply_.IsSettled() && frame.number >= viewFrame_ + ViewReachFrames &&
                           wait_.IsReady(frame.screen);
        auto runs = HoldClock(frame.world, ready);
        if (!runs) {
            return Fail("hold its clock", runs.Error());
        }

        if (!runs.Value()) {
            return false;
        }

        clockFrame_ = frame.number;
        Log::Info(LogValley, "The clock runs from frame {Frame}, {Seconds} s into the world",
                  clockFrame_, frame.world.Clock().GameTimeSeconds());
    }

    if (frame.number < clockFrame_ + SettleFrames) {
        return false;
    }

    frame.screen.SetCaptureSlot(static_cast<uint32>(shot_));
    captured_ = true;
    return false;
}

bool ValleyShowcase::Finish(const screen::ScreenRenderer& renderer) noexcept {
    if (capturePath_ == nullptr || failed_) {
        return !failed_;
    }

    if (!surrounded_ || shot_ != cameras_.Size()) {
        const ShowcaseSupplyCounts& counts = supply_.Counts();
        Log::Error(LogValley,
                   "The run ended before shot {Shot} of {Count} ({Compiling} material(s) "
                   "compiling, {Loading} loading)",
                   shot_ + 1, cameras_.Size(), counts.compiling, counts.loading);
        return false;
    }

    constexpr StringView Extension = ".png";
    StringView base(capturePath_);
    if (base.EndsWith(Extension, StringComparison::IgnoreAsciiCase)) {
        base = base.SliceBytes(0, base.ByteCount() - Extension.ByteCount());
    }

    // 첫 화면은 호스트가 쓴다.
    for (usize shot = 1; shot < cameras_.Size(); ++shot) {
        const ShowcasePicture picture = ShowcasePicture::Of(renderer, static_cast<uint32>(shot));
        char text[512];
        FixedStringBuilder path{Span<char>(text)};
        // PNG 쓰기는 0으로 끝나는 경로를 받는다.
        if (!picture.IsComplete() ||
            !path.TryAppendFormat("{}_{}{}", base, numbers_[shot], Extension) ||
            !path.TryAppend(StringView("\0", 1)) ||
            !WritePngFile(allocator_, text, picture.pixels, static_cast<uint32>(picture.width),
                          static_cast<uint32>(picture.height))) {
            Log::Error(LogValley, "Picture {Shot} could not be written", shot);
            return false;
        }
    }

    Log::Info(LogValley, "{Count} pictures written next to {Path}", cameras_.Size(),
              StringView(capturePath_));
    return true;
}

} // namespace sandbox

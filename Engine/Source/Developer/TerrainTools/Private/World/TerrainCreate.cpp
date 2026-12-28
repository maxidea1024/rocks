// 새 지형 만들기(Docs/Design/Terrain 8.5절 TN2d3).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainComponentPlacer.h"
#include "TerrainEditLayerOpsShared.h"
#include "TerrainNewComponent.h"
#include "TerrainOwnerSetup.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainTargetLayerSettings.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainEditLayerData.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/EditLayers/TerrainStandardLayer.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainSizing.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <TerrainTools/Edit/TerrainSpawnPrepare.h>
#include <TerrainTools/World/TerrainCreate.h>
#include <TerrainTools/World/TerrainCreateTargetLayer.h>
#include <TerrainTools/World/TerrainRegionGrid.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks {

namespace {

// 가운데 맞춤 나눗수다(UE Offset — 한 변 quad 수 / 2.0).
constexpr double TerrainCreateCenterDivisor = 2.0;

// 입력 거부다(Warning과 InvalidArgument — 아무것도 만들지 않는다).
Result<void> TerrainCreateRefuse(StringView reason) noexcept {
    Log::Warning(LogTerrainTools, "Cannot create a terrain: {Reason}", reason);
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// 칠 layer의 weight를 본다(8.10.6절). weight가 없는 layer는 보지 않는다.
Result<void> TerrainCreateCheckWeights(Span<const TerrainCreateTargetLayer> layers,
                                       usize vertexCount) noexcept {
    for (usize index = 0; index < layers.Size(); ++index) {
        const TerrainCreateTargetLayer& layer = layers[index];
        if (layer.weights.IsEmpty()) {
            continue;
        }

        if (layer.weights.Size() != vertexCount) {
            Log::Warning(LogTerrainTools,
                         "Cannot create a terrain: paint layer {Layer} has {Count} weights but the "
                         "terrain has {Vertices} vertices",
                         index, layer.weights.Size(), vertexCount);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (layer.layerInfo.IsNull()) {
            return TerrainCreateRefuse("a paint layer has weights but no layer info");
        }
    }

    return Result<void>::Success();
}

// 입력을 본다(8.5절 TN2d3 "입력 검사" 순서). 거부면 Warning과 InvalidArgument다.
Result<void> TerrainCreateCheckInput(const TerrainCreateParams& params,
                                     Span<const uint16> heights) noexcept {
    const TerrainSizing& sizing = params.sizing;
    if (!sizing.Validate()) {
        return TerrainCreateRefuse("the size is out of range (subsection quads 7, 15, 31, 63, 127 "
                                   "or 255, 1 or 2 subsections, 1 to 256 components per side)");
    }

    const int32 maxComponents = TerrainSizing::MaxComponentCount(sizing.ComponentSizeQuads());
    if (sizing.componentCountX > maxComponents || sizing.componentCountY > maxComponents) {
        Log::Warning(LogTerrainTools,
                     "Cannot create a terrain: {X} x {Y} components of {Quads} quads exceed the "
                     "limit of {Max} components per side",
                     sizing.componentCountX, sizing.componentCountY, sizing.ComponentSizeQuads(),
                     maxComponents);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!TerrainRegionGrid::IsValidSize(params.gridSizeInComponents)) {
        return TerrainCreateRefuse("the region grid size is out of range (0 to 256 components)");
    }

    const usize vertexCount =
        static_cast<usize>(sizing.VertexCountX()) * static_cast<usize>(sizing.VertexCountY());
    if (!heights.IsEmpty() && heights.Size() != vertexCount) {
        Log::Warning(LogTerrainTools,
                     "Cannot create a terrain: the height data has {Count} values but the terrain "
                     "has {Vertices} vertices",
                     heights.Size(), vertexCount);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto checked = TerrainCreateCheckWeights(params.targetLayers, vertexCount); !checked) {
        return checked;
    }

    const Transform placement(params.rotation, params.location, params.scale);
    if (!placement.IsValid()) {
        return TerrainCreateRefuse("the location, rotation or scale is not finite or the rotation "
                                   "is not a unit quaternion");
    }

    if (params.scale.x == 0.0 || params.scale.y == 0.0 || params.scale.z == 0.0) {
        return TerrainCreateRefuse("the scale has a zero axis");
    }

    if (params.label.ByteCount() > Actor::MaxLabelBytes) {
        return TerrainCreateRefuse("the label is too long");
    }

    for (usize index = 0; index < params.targetLayers.Size(); ++index) {
        const Name name = params.targetLayers[index].name;
        const AssetId& layerInfo = params.targetLayers[index].layerInfo;
        if (name.IsNone()) {
            return TerrainCreateRefuse("a paint layer has no name");
        }

        for (usize other = 0; other < index; ++other) {
            if (params.targetLayers[other].name == name) {
                Log::Warning(LogTerrainTools,
                             "Cannot create a terrain: paint layers {First} and {Second} have the "
                             "same name",
                             other, index);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            // 같은 weight를 두 layer가 나누게 된다. 지형의 목록도 받지 않는다.
            if (!layerInfo.IsNull() && params.targetLayers[other].layerInfo == layerInfo) {
                Log::Warning(LogTerrainTools,
                             "Cannot create a terrain: paint layers {First} and {Second} share a "
                             "layer info",
                             other, index);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    return Result<void>::Success();
}

// 지형 전체 정점 값에서 component (cx, cy)의 것을 옮긴다(경계 줄은 이웃과 같이 쓴다). 0이 아닌
// 값이 있었는지를 돌려준다.
template <typename TSample>
bool TerrainCreateCopySamples(const TerrainSizing& sizing, Span<const TSample> source, int32 cx,
                              int32 cy, Span<TSample> out) noexcept {
    const usize quads = static_cast<usize>(sizing.ComponentSizeQuads());
    const usize verts = quads + 1;
    const usize stride = static_cast<usize>(sizing.VertexCountX());
    const usize originX = static_cast<usize>(cx) * quads;
    const usize originY = static_cast<usize>(cy) * quads;
    bool hasValue = false;
    for (usize y = 0; y < verts; ++y) {
        for (usize x = 0; x < verts; ++x) {
            const TSample value = source[(originY + y) * stride + originX + x];
            out[y * verts + x] = value;
            hasValue = hasValue || value != 0;
        }
    }

    return hasValue;
}

// component (cx, cy)의 기본 layer 높이를 지형 전체 높이에서 옮긴다.
// heights가 비면 그대로 둔다(TryAddLayer가 32768로 채웠다).
void TerrainCreateCopyHeights(const TerrainSizing& sizing, Span<const uint16> heights, int32 cx,
                              int32 cy, TerrainEditLayerData& layer) noexcept {
    if (heights.IsEmpty()) {
        return;
    }

    (void)TerrainCreateCopySamples<uint16>(sizing, heights, cx, cy, layer.heights.View());
}

// component (cx, cy)의 기본 layer에 칠 layer마다의 weight 평면을 만든다. 모두 0이면 만들지 않는다.
// scratch는 component 정점 수의 임시 자리다(한 번만 할당하게 부르는 쪽이 준다).
Result<void> TerrainCreateCopyWeights(const TerrainSizing& sizing,
                                      Span<const TerrainCreateTargetLayer> targets, int32 cx,
                                      int32 cy, Span<uint8> scratch,
                                      TerrainEditLayerData& layer) noexcept {
    for (const TerrainCreateTargetLayer& target : targets) {
        if (target.weights.IsEmpty() ||
            !TerrainCreateCopySamples<uint8>(sizing, target.weights, cx, cy, scratch)) {
            continue;
        }

        auto plane = layer.TryAddWeights(target.layerInfo, scratch.Size());
        if (!plane) {
            return Result<void>::Failure(plane.Error());
        }

        for (usize vertex = 0; vertex < scratch.Size(); ++vertex) {
            plane.Value()->weights[vertex] = scratch[vertex];
        }
    }

    return Result<void>::Success();
}

// Spawn과 FinishSpawning 사이의 준비다(8.5절 TN2d3 "만드는 것" 2). 실패하면 step에 실패한 일을
// 적는다(CreateTerrain이 원인 Error를 남긴다).
class TerrainCreatePrepare final : public TerrainSpawnPrepare {
public:
    const TerrainCreateParams* params = nullptr;
    Guid terrainGuid;
    Guid layerGuid;
    Name layerName;
    // 만들 component다(행 우선). 격자가 없으면 Prepare가 주인에 더한다.
    Span<TerrainNewComponent> components;
    StringView step;

    Result<void> Prepare(World& world, ObjectHandle actor) noexcept override {
        step = StringView("set up the terrain owner");
        if (auto set = SetOwner(world, actor); !set) {
            return set;
        }

        if (params->gridSizeInComponents == 0) {
            step = StringView("add the terrain components");
            if (auto added = TerrainAddOwnerComponents(world, actor, params->sizing, components);
                !added) {
                return added;
            }
        }

        step = StringView("create the default edit layer");
        if (auto made = AddDefaultLayer(world, actor); !made) {
            return made;
        }

        // 다음은 sink의 FinishSpawning이다(기록 sink는 그 앞뒤로 제 일을 더 할 수 있다).
        step = StringView("finish spawning the terrain owner");
        return Result<void>::Success();
    }

private:
    Result<void> SetOwner(World& world, ObjectHandle actor) noexcept {
        const TerrainSizing& sizing = params->sizing;
        return world.With<Terrain>(actor, [&](Terrain& owner) noexcept -> Result<void> {
            owner.terrainGuid = terrainGuid;
            owner.componentSizeQuads = sizing.ComponentSizeQuads();
            owner.subsectionSizeQuads = sizing.subsectionSizeQuads;
            owner.numSubsections = sizing.numSubsections;
            owner.gridSizeInComponents = params->gridSizeInComponents;
            if (auto named = owner.SetLabel(params->label); !named) {
                return named;
            }

            if (auto assigned = owner.terrainMaterial.TryAssign(params->material, StringView());
                !assigned) {
                return assigned;
            }

            for (const TerrainCreateTargetLayer& layer : params->targetLayers) {
                TerrainTargetLayerSettings settings(TerrainAllocator());
                if (auto assigned = settings.layerInfo.TryAssign(layer.layerInfo, StringView());
                    !assigned) {
                    return assigned;
                }

                if (auto inserted = owner.targetLayers.Insert(layer.name, Move(settings));
                    !inserted) {
                    return Result<void>::Failure(inserted.Error());
                }
            }

            return Result<void>::Success();
        });
    }

    Result<void> AddDefaultLayer(World& world, ObjectHandle actor) noexcept {
        auto made = TerrainAddOwnerLayer(world, actor, ObjectTypeIdOf<TerrainStandardLayer>());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        return world.With<TerrainEditLayer>(made.Value(), [&](TerrainEditLayer& value) noexcept {
            value.guid = layerGuid;
            value.name = layerName;
        });
    }
};

// 원인 Error를 남기고 그 오류를 돌려준다.
Result<ObjectHandle> TerrainCreateFailed(StringView what, ErrorCode error) noexcept {
    Log::Error(LogTerrainTools, "Terrain creation could not {What}: {Error}", what,
               ErrorCodeName(error));
    return Result<ObjectHandle>::Failure(error);
}

} // namespace

Result<ObjectHandle> CreateTerrain(World& world, const TerrainCreateParams& params,
                                   Span<const uint16> heights, TerrainChangeSink& sink) noexcept {
    if (auto checked = TerrainCreateCheckInput(params, heights); !checked) {
        return Result<ObjectHandle>::Failure(checked.Error());
    }

    NamePool* names = world.Objects().Names();
    if (names == nullptr) {
        Log::Error(LogTerrainTools,
                   "Cannot create a terrain: the world object registry has no name pool");
        return Result<ObjectHandle>::Failure(ErrorCode::NotReady);
    }

    // 지형 색인이 없으면 등록되지 않으므로 아무것도 만들지 않는다.
    TerrainWorldSubsystem* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        Log::Error(LogTerrainTools, "Cannot create a terrain: the world has no terrain subsystem");
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    auto terrainGuid = TryNewGuid();
    if (!terrainGuid) {
        return TerrainCreateFailed("make the terrain GUID", terrainGuid.Error());
    }

    auto layerGuid = TryNewGuid();
    if (!layerGuid) {
        return TerrainCreateFailed("make the edit layer GUID", layerGuid.Error());
    }

    auto layerName = names->TryIntern(TerrainLayerOpsDefaultLayerName);
    if (!layerName) {
        return TerrainCreateFailed("name the default edit layer", layerName.Error());
    }

    // 편집 소스를 모두 먼저 만든다(할당 실패면 아무것도 만들지 않는다).
    const TerrainSizing& sizing = params.sizing;
    Array<TerrainNewComponent> components(TerrainAllocator());
    const usize componentCount =
        static_cast<usize>(sizing.componentCountX) * static_cast<usize>(sizing.componentCountY);
    if (auto reserved = components.TryReserve(componentCount); !reserved) {
        return TerrainCreateFailed("reserve the component data", reserved.Error());
    }

    const usize componentVerts = static_cast<usize>(sizing.ComponentSizeQuads()) + 1;
    Array<uint8> scratch(TerrainAllocator());
    if (auto sized = scratch.TryResize(componentVerts * componentVerts); !sized) {
        return TerrainCreateFailed("reserve the component weights", sized.Error());
    }

    for (int32 cy = 0; cy < sizing.componentCountY; ++cy) {
        for (int32 cx = 0; cx < sizing.componentCountX; ++cx) {
            auto created = TerrainComponentEditData::TryCreate(sizing.ComponentSizeQuads());
            if (!created) {
                return TerrainCreateFailed("make the component data", created.Error());
            }

            auto layer = created.Value().TryAddLayer(layerGuid.Value());
            if (!layer) {
                return TerrainCreateFailed("make the default edit layer data", layer.Error());
            }

            TerrainCreateCopyHeights(sizing, heights, cx, cy, *layer.Value());
            if (auto copied = TerrainCreateCopyWeights(sizing, params.targetLayers, cx, cy,
                                                       scratch.View(), *layer.Value());
                !copied) {
                return TerrainCreateFailed("make the default edit layer weights", copied.Error());
            }

            (void)components.TryPushBack(
                TerrainNewComponent{.key = IntVec2(cx, cy), .editData = Move(created.Value())});
        }
    }

    // 지형 가운데가 location이다(UE Offset — 회전·scale로 옮긴 반 크기).
    const Vec3d half(-static_cast<double>(sizing.QuadCountX()) / TerrainCreateCenterDivisor,
                     -static_cast<double>(sizing.QuadCountY()) / TerrainCreateCenterDivisor, 0.0);
    const Vec3d offset =
        Transform(params.rotation, Vec3d::Zero(), params.scale).TransformVector(half);
    SpawnParams spawn = SpawnParams::At(
        Transform(params.rotation, params.location + offset, params.scale), params.level);

    TerrainCreatePrepare prepare;
    prepare.params = &params;
    prepare.terrainGuid = terrainGuid.Value();
    prepare.layerGuid = layerGuid.Value();
    prepare.layerName = layerName.Value();
    prepare.components = components.View();
    prepare.step = StringView("spawn the terrain owner");
    auto spawned = sink.SpawnActor(world, ObjectTypeIdOf<Terrain>(), spawn, prepare);
    if (!spawned) {
        return TerrainCreateFailed(prepare.step, spawned.Error());
    }

    const usize ownedCount = params.gridSizeInComponents == 0 ? componentCount : 0;
    if (auto registered = TerrainCheckOwnerRegistered(world, *subsystem, terrainGuid.Value(),
                                                      spawned.Value(), ownedCount, sink);
        !registered) {
        return Result<ObjectHandle>::Failure(registered.Error());
    }

    if (params.gridSizeInComponents > 0) {
        TerrainComponentPlacer placer(world, *subsystem, terrainGuid.Value(), sink);
        if (auto placed = placer.Place(params.gridSizeInComponents, components.View()); !placed) {
            auto failed = TerrainCreateFailed(placer.Step(), placed.Error());
            const TerrainInfo* info = subsystem->FindInfo(terrainGuid.Value());
            auto destroyed = info != nullptr ? TerrainDestroyActors(world, *info, sink)
                                             : Result<void>::Success();
            if (!destroyed) {
                (void)TerrainCreateFailed("destroy the terrain that is not complete",
                                          destroyed.Error());
            }

            return failed;
        }
    }

    if (auto requested = subsystem->RequestFullMerge(
            terrainGuid.Value(), TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap);
        !requested) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} was created but could not request its "
                   "merge: {Error}",
                   terrainGuid.Value(), ErrorCodeName(requested.Error()));
        return Result<ObjectHandle>::Failure(requested.Error());
    }

    return spawned;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

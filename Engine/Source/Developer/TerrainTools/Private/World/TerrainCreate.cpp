// 새 지형 만들기(Docs/Design/Terrain 8.5절 TN2d3).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Edit/TerrainRegistrySubobject.h"
#include "../TerrainToolsLog.h"
#include "TerrainEditLayerOpsShared.h"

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
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainTargetLayerSettings.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainEditLayerData.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/EditLayers/TerrainStandardLayer.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <TerrainTools/Edit/TerrainSpawnPrepare.h>
#include <TerrainTools/World/TerrainCreate.h>
#include <World/World.h>

namespace rocks {

namespace {

// 한 변 정점 수 상한 아래 값이다(UE ClampLandscapeSize — "8192 정점 아래의 온전한 component":
// component 수 ≤ ⌊8191 / component quad 수⌋).
constexpr int32 TerrainCreateMaxQuadsPerSide = 8191;

// 가운데 맞춤 나눗수다(UE Offset — 한 변 quad 수 / 2.0).
constexpr double TerrainCreateCenterDivisor = 2.0;

// 입력 거부다(Warning과 InvalidArgument — 아무것도 만들지 않는다).
Result<void> TerrainCreateRefuse(StringView reason) noexcept {
    Log::Warning(LogTerrainTools, "Cannot create a terrain: {Reason}", reason);
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// 한 변 component 수 상한이다(UE ClampLandscapeSize — min(256, ⌊8191 / CSQ⌋)).
int32 TerrainCreateMaxComponents(int32 componentSizeQuads) noexcept {
    const int32 fit = TerrainCreateMaxQuadsPerSide / componentSizeQuads;
    return fit < TerrainSizing::MaxComponentsPerSide ? fit : TerrainSizing::MaxComponentsPerSide;
}

// 입력을 본다(8.5절 TN2d3 "입력 검사" 순서). 거부면 Warning과 InvalidArgument다.
Result<void> TerrainCreateCheckInput(const TerrainCreateParams& params,
                                     Span<const uint16> heights) noexcept {
    const TerrainSizing& sizing = params.sizing;
    if (!sizing.Validate()) {
        return TerrainCreateRefuse("the size is out of range (subsection quads 7, 15, 31, 63, 127 "
                                   "or 255, 1 or 2 subsections, 1 to 256 components per side)");
    }

    const int32 maxComponents = TerrainCreateMaxComponents(sizing.ComponentSizeQuads());
    if (sizing.componentCountX > maxComponents || sizing.componentCountY > maxComponents) {
        Log::Warning(LogTerrainTools,
                     "Cannot create a terrain: {X} x {Y} components of {Quads} quads exceed the "
                     "limit of {Max} components per side",
                     sizing.componentCountX, sizing.componentCountY, sizing.ComponentSizeQuads(),
                     maxComponents);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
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

    const Transform placement(params.rotation, params.location, params.scale);
    if (!placement.IsValid()) {
        return TerrainCreateRefuse("the location, rotation or scale is not finite or the rotation "
                                   "is not a unit quaternion");
    }

    if (params.scale.x == 0.0 || params.scale.y == 0.0 || params.scale.z == 0.0) {
        return TerrainCreateRefuse("the scale has a zero axis");
    }

    for (usize index = 0; index < params.targetLayers.Size(); ++index) {
        const Name name = params.targetLayers[index].name;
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
        }
    }

    return Result<void>::Success();
}

// component (cx, cy)의 기본 layer 높이를 지형 전체 높이에서 옮긴다(경계 줄은 이웃과 같이 쓴다).
// heights가 비면 그대로 둔다(TryAddLayer가 32768로 채웠다).
void TerrainCreateCopyHeights(const TerrainSizing& sizing, Span<const uint16> heights, int32 cx,
                              int32 cy, TerrainEditLayerData& layer) noexcept {
    if (heights.IsEmpty()) {
        return;
    }

    const usize quads = static_cast<usize>(sizing.ComponentSizeQuads());
    const usize verts = quads + 1;
    const usize stride = static_cast<usize>(sizing.VertexCountX());
    const usize originX = static_cast<usize>(cx) * quads;
    const usize originY = static_cast<usize>(cy) * quads;
    for (usize y = 0; y < verts; ++y) {
        for (usize x = 0; x < verts; ++x) {
            layer.heights[y * verts + x] = heights[(originY + y) * stride + originX + x];
        }
    }
}

// Spawn과 FinishSpawning 사이의 준비다(8.5절 TN2d3 "만드는 것" 2). 실패하면 step에 실패한 일을
// 적는다(CreateTerrain이 원인 Error를 남긴다).
class TerrainCreatePrepare final : public TerrainSpawnPrepare {
public:
    const TerrainCreateParams* params = nullptr;
    Guid terrainGuid;
    Guid layerGuid;
    Name layerName;
    // component 편집 소스다(행 우선 — cy 바깥, cx 안). Prepare가 component로 옮긴다.
    Array<TerrainComponentEditData>* editData = nullptr;
    StringView step;

    Result<void> Prepare(World& world, ObjectHandle actor) noexcept override {
        step = StringView("set up the terrain owner");
        if (auto set = SetOwner(world, actor); !set) {
            return set;
        }

        step = StringView("add the terrain components");
        if (auto added = AddComponents(world, actor); !added) {
            return added;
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

    Result<void> AddComponents(World& world, ObjectHandle actor) noexcept {
        const TerrainSizing& sizing = params->sizing;
        const int32 quads = sizing.ComponentSizeQuads();
        for (int32 cy = 0; cy < sizing.componentCountY; ++cy) {
            for (int32 cx = 0; cx < sizing.componentCountX; ++cx) {
                auto added = world.AddComponent<TerrainComponent>(actor);
                if (!added) {
                    return Result<void>::Failure(added.Error());
                }

                const usize index =
                    static_cast<usize>(cy) * static_cast<usize>(sizing.componentCountX) +
                    static_cast<usize>(cx);
                const IntVec2 base{cx * quads, cy * quads};
                auto set = world.With<TerrainComponent>(
                    added.Value(), [&](TerrainComponent& component) noexcept -> Result<void> {
                        // 크기는 주인과 같아야 등록된다(2.7절 TN2b1 크기 거부).
                        component.sectionBase = base;
                        component.componentSizeQuads = quads;
                        component.subsectionSizeQuads = sizing.subsectionSizeQuads;
                        component.numSubsections = sizing.numSubsections;
                        if (auto placed = component.SetRelativeLocation(
                                TerrainComponent::ExpectedRelativeLocation(base, IntVec2{0, 0}));
                            !placed) {
                            return placed;
                        }

                        return component.SetEditData(Move((*editData)[index]));
                    });
                if (!set) {
                    return set;
                }

                // 같은 칸의 충돌 짝이다(4.6절 5 — 데이터는 첫 병합이 채운다).
                auto collision = world.AddComponent<TerrainCollisionComponent>(actor);
                if (!collision) {
                    return Result<void>::Failure(collision.Error());
                }

                auto placed = world.With<TerrainCollisionComponent>(
                    collision.Value(), [&](TerrainCollisionComponent& component) noexcept {
                        component.sectionBase = base;
                        return component.SetRelativeLocation(
                            TerrainComponent::ExpectedRelativeLocation(base, IntVec2{0, 0}));
                    });
                if (!placed) {
                    return placed;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddDefaultLayer(World& world, ObjectHandle actor) noexcept {
        auto type = world.Objects().AcquireRegisteredType(world.Access(),
                                                          ObjectTypeIdOf<TerrainStandardLayer>());
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        String objectName(TerrainAllocator());
        if (auto named = TerrainLayerOpsUniqueObjectName(world, actor, type.Value(), objectName);
            !named) {
            return named;
        }

        auto made = TerrainCreateRegistrySubobject(
            world, actor, ObjectTypeIdOf<TerrainStandardLayer>(), objectName.View());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        const ObjectHandle layer = made.Value();
        if (auto set = world.With<TerrainEditLayer>(layer,
                                                    [&](TerrainEditLayer& value) noexcept {
                                                        value.guid = layerGuid;
                                                        value.name = layerName;
                                                    });
            !set) {
            return set;
        }

        return world.With<Terrain>(actor, [&](Terrain& owner) noexcept {
            return world.Objects().AddReference(world.Access(), actor, owner.editLayers, layer);
        });
    }
};

// 원인 Error를 남기고 그 오류를 돌려준다.
Result<ObjectHandle> TerrainCreateFailed(StringView what, ErrorCode error) noexcept {
    Log::Error(LogTerrainTools, "Terrain creation could not {What}: {Error}", what,
               ErrorCodeName(error));
    return Result<ObjectHandle>::Failure(error);
}

// 지형 색인이 주인과 모든 component·충돌 짝을 받았는지 본다(등록 hook은 실패를 Terrain Error로만
// 남기고 FinishSpawning은 성공한다 — 8.5절 TN2d3 "실패"). 아니면 sink 구조 함수로 Actor를
// 없애고(기록 sink는 기록 파괴 — 5.7절 TN2d4d) 원인 Error와 InvalidArgument다.
Result<void> TerrainCreateCheckRegistered(World& world, const TerrainWorldSubsystem& subsystem,
                                          const Guid& terrainGuid, ObjectHandle terrain,
                                          usize componentCount, TerrainChangeSink& sink) noexcept {
    const TerrainInfo* info = subsystem.FindInfo(terrainGuid);
    const usize registered = info != nullptr ? info->ComponentCount() : 0;
    const usize collisions = info != nullptr ? info->CollisionComponentCount() : 0;
    if (info != nullptr && info->Owner() == terrain && registered == componentCount &&
        collisions == componentCount) {
        return Result<void>::Success();
    }

    Log::Error(LogTerrainTools,
               "Terrain creation could not register the terrain: the terrain index has {Count} of "
               "{Expected} components and {Collisions} collision components{Owner}",
               registered, componentCount, collisions,
               info != nullptr && info->Owner() == terrain ? StringView()
                                                           : StringView(" and not the owner"));
    if (auto destroyed = sink.DestroyActor(world, terrain); !destroyed) {
        Log::Error(LogTerrainTools,
                   "Terrain creation could not destroy the terrain owner it failed to register: "
                   "{Error}",
                   ErrorCodeName(destroyed.Error()));
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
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
    Array<TerrainComponentEditData> editData(TerrainAllocator());
    const usize componentCount =
        static_cast<usize>(sizing.componentCountX) * static_cast<usize>(sizing.componentCountY);
    if (auto reserved = editData.TryReserve(componentCount); !reserved) {
        return TerrainCreateFailed("reserve the component data", reserved.Error());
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
            (void)editData.TryPushBack(Move(created.Value()));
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
    prepare.editData = &editData;
    prepare.step = StringView("spawn the terrain owner");
    auto spawned = sink.SpawnActor(world, ObjectTypeIdOf<Terrain>(), spawn, prepare);
    if (!spawned) {
        return TerrainCreateFailed(prepare.step, spawned.Error());
    }

    if (auto registered = TerrainCreateCheckRegistered(world, *subsystem, terrainGuid.Value(),
                                                       spawned.Value(), componentCount, sink);
        !registered) {
        return Result<ObjectHandle>::Failure(registered.Error());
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

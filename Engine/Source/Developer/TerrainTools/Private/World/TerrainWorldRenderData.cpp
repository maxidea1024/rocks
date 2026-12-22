// World 지형의 렌더 자료 만들기와 부분 갱신(Docs/Design/Terrain 3.10.3절 TN4c).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainWorldNames.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Shapes.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Layers/TerrainHoleWeight.h>
#include <Terrain/Render/TerrainHeightmap.h>
#include <Terrain/Render/TerrainHeightmapAssignment.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainRenderRequests.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/RenderData/TerrainComponentTexels.h>
#include <TerrainTools/RenderData/TerrainHeightmapSharing.h>
#include <TerrainTools/RenderData/TerrainRenderData.h>
#include <TerrainTools/World/TerrainWorldRenderData.h>
#include <World/World.h>

namespace rocks {

namespace {

// component 하나의 렌더 값이다(높이 사슬은 따로 둔다).
struct TerrainRenderComponentValue {
    // 편집 소스와 병합 결과가 있었는지다(아니면 나머지는 기본값이다).
    bool present = false;
    bool hasHoles = false;
    Box<double> box{};
    Array<float> deltas{TerrainAllocator()};
    Array<Vec2> heightBlocks{TerrainAllocator()};
};

// 새로 만드는 공유 텍스처 하나다.
struct TerrainRenderTextureBuild {
    int32 textureIndex = 0;
    IntVec2 size{};
    Array<uint8> chain{TerrainAllocator()};
};

// 처리 한 번이 나누어 쓰는 값이다.
struct TerrainRenderProcess {
    World& world;
    TerrainWorldSubsystem& subsystem;
    const Guid& guid;
    TerrainComponentTexels texels;
    // component 하나의 mip 사슬과 LOD 오차 계산 자리다(다시 쓴다).
    Array<uint8> chain;
    Array<double> deltas;
    TerrainRenderRequests failed;
    TerrainRenderDataOutcome outcome;
    ErrorCode first = ErrorCode::None;
};

bool TerrainRenderHasHoles(const TerrainMergedData& merged) noexcept {
    for (const TerrainMergedWeights& layer : merged.weights) {
        if (layer.layerInfo != EngineTerrainHoleLayerId) {
            continue;
        }

        for (const uint8 weight : layer.weights) {
            if (weight > TerrainHoleWeightThreshold) {
                return true;
            }
        }
    }

    return false;
}

// component의 병합 결과로 state.chain과 out을 채운다. 병합 결과가 없으면 성공이고 present가
// 거짓이다. 오류: 할당 실패, TerrainRenderData의 오류.
Result<void> TerrainRenderReadComponent(TerrainRenderProcess& state,
                                        const TerrainComponent& component,
                                        TerrainRenderComponentValue& out) noexcept {
    const TerrainComponentEditData* data = component.EditData();
    const usize vertices = state.texels.VertexCount();
    if (data == nullptr || data->merged.heights.Size() != vertices ||
        data->merged.normalX.Size() != vertices || data->merged.normalY.Size() != vertices) {
        return Result<void>::Success();
    }

    const TerrainMergedData& merged = data->merged;
    if (auto built = TerrainRenderData::BuildHeightmapMips(
            state.texels, merged.heights.View(), merged.normalX.View(), merged.normalY.View(),
            state.chain.View());
        !built) {
        return built;
    }

    auto box = TerrainRenderData::ComputeHeightBounds(state.texels, state.chain.View(),
                                                      state.deltas.View());
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    if (auto resized = out.deltas.TryResize(state.deltas.Size()); !resized) {
        return resized;
    }

    for (usize index = 0; index < state.deltas.Size(); ++index) {
        out.deltas[index] = static_cast<float>(state.deltas[index]);
    }

    if (auto resized = out.heightBlocks.TryResize(state.texels.HeightBlockCount()); !resized) {
        return resized;
    }

    if (auto blocks = TerrainRenderData::ComputeHeightBlocks(state.texels, state.chain.View(),
                                                             out.heightBlocks.View());
        !blocks) {
        return blocks;
    }

    out.box = box.Value();
    out.hasHoles = TerrainRenderHasHoles(merged);
    out.present = true;
    return Result<void>::Success();
}

// component를 건너뛴 Warning이다.
void TerrainRenderNoteSkipped(TerrainRenderProcess& state, ObjectHandle component) noexcept {
    ++state.outcome.skippedComponents;
    Log::Warning(LogTerrainTools,
                 "Terrain {Terrain} component '{Component}' is not drawn: it has no merged edit "
                 "data",
                 state.guid, TerrainWorldObjectName(state.world, component).View());
}

// 구멍이 있는 component를 구멍 없이 그린다는 Info다(World마다 한 번 — 구멍은 TN5가 그린다).
void TerrainRenderNoteHoles(TerrainRenderProcess& state) noexcept {
    if (!state.subsystem.TakeUndrawnHolesNotice()) {
        return;
    }

    Log::Info(LogTerrainTools,
              "Terrain {Terrain} has holes; terrain holes are not drawn yet, so the surface is "
              "shown without them",
              state.guid);
}

// 처리하지 못한 예약을 기억하고 첫 오류를 남긴다.
void TerrainRenderFail(TerrainRenderProcess& state, Array<ObjectHandle>& list, ObjectHandle object,
                       StringView what, ErrorCode error) noexcept {
    if (state.first == ErrorCode::None) {
        state.first = error;
    }

    const bool kept = list.TryPushBack(object).IsOk();
    Log::Error(LogTerrainTools,
               "Terrain {Terrain}: the render data of {What} '{Name}' could not be made{Kept}: "
               "{Error}",
               state.guid, what, TerrainWorldObjectName(state.world, object).View(),
               kept ? StringView(" and is tried again later")
                    : StringView("; the request was lost"),
               ErrorCodeName(error));
}

// component의 영역만 갱신한다.
void TerrainRenderUpdateComponent(TerrainRenderProcess& state, ObjectHandle component) noexcept {
    TerrainRenderComponentValue value;
    auto updated = state.world.With<TerrainComponent>(
        component, [&](TerrainComponent& target) noexcept -> Result<void> {
            if (auto read = TerrainRenderReadComponent(state, target, value);
                !read || !value.present) {
                return read;
            }

            return target.UpdateHeightmap(state.chain.View(), value.box, value.deltas.View(),
                                          value.heightBlocks.View());
        });
    if (!updated) {
        // World API 밖에서 파괴된 component는 할 일이 없다(색인 정리가 Warning을 남긴다).
        if (updated.Error() != ErrorCode::StaleHandle) {
            TerrainRenderFail(state, state.failed.components, component, "component",
                              updated.Error());
        }

        return;
    }

    if (!value.present) {
        TerrainRenderNoteSkipped(state, component);
        return;
    }

    ++state.outcome.updatedComponents;
    if (value.hasHoles) {
        TerrainRenderNoteHoles(state);
    }
}

// 배치할 component 하나다.
struct TerrainRenderPlaced {
    usize assignment = 0;
    IntVec2 key{};
    int32 textureIndex = 0;
};

// placement의 텍스처를 찾고 없으면 0으로 채운 사슬로 만든다.
Result<TerrainRenderTextureBuild*>
TerrainRenderFindTexture(TerrainRenderProcess& state, const TerrainHeightmapSharing& sharing,
                         Array<TerrainRenderTextureBuild>& textures, int32 textureIndex) noexcept {
    using FindResult = Result<TerrainRenderTextureBuild*>;
    for (TerrainRenderTextureBuild& texture : textures) {
        if (texture.textureIndex == textureIndex) {
            return FindResult::Success(&texture);
        }
    }

    TerrainRenderTextureBuild made;
    made.textureIndex = textureIndex;
    made.size = sharing.TextureSize(textureIndex);
    // TryResize는 0으로 채운다(component가 없는 자리는 0 — 렌더 데이터 규칙 4).
    if (auto resized = made.chain.TryResize(
            TerrainRenderData::TextureMipChainByteSize(made.size, state.texels.MipCount()));
        !resized) {
        return FindResult::Failure(resized.Error());
    }

    if (auto added = textures.TryPushBack(Move(made)); !added) {
        return FindResult::Failure(added.Error());
    }

    return FindResult::Success(&textures[textures.Size() - 1]);
}

// proxy component의 배치와 텍스처를 모두 만들어 넣는다. 오류면 아무것도 바뀌지 않는다.
Result<void> TerrainRenderBuildProxy(TerrainRenderProcess& state, ObjectHandle proxy) noexcept {
    World& world = state.world;
    const TerrainInfo* info = state.subsystem.FindInfo(state.guid);
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = world.With<TerrainProxy>(
            proxy,
            [&](TerrainProxy& value) noexcept { return value.TerrainComponents(components); });
        !listed) {
        return listed;
    }

    // 병합 결과가 있는 component의 칸을 감싸는 사각형이 묶음 격자다.
    Array<TerrainHeightmapAssignment> assignments(TerrainAllocator());
    Array<TerrainRenderPlaced> placed(TerrainAllocator());
    Array<ObjectHandle> skipped(TerrainAllocator());
    IntVec2 low{};
    IntVec2 high{};
    for (const ObjectHandle component : components) {
        // 색인이 거부한 component(같은 칸 두 번째 등)는 그리지 않는다.
        const Optional<IntVec2> key = info->ComponentKey(component);
        if (!key.HasValue()) {
            continue;
        }

        auto present =
            world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
                const TerrainComponentEditData* data = value.EditData();
                return data != nullptr && data->merged.heights.Size() == state.texels.VertexCount();
            });
        if (!present) {
            return Result<void>::Failure(present.Error());
        }

        TerrainHeightmapAssignment assignment;
        assignment.component = component;
        if (auto added = assignments.TryPushBack(Move(assignment)); !added) {
            return added;
        }

        if (!present.Value()) {
            if (auto added = skipped.TryPushBack(component); !added) {
                return added;
            }

            continue;
        }

        if (placed.IsEmpty()) {
            low = *key;
            high = *key;
        }

        low = IntVec2(math::Min(low.x, key->x), math::Min(low.y, key->y));
        high = IntVec2(math::Max(high.x, key->x), math::Max(high.y, key->y));
        if (auto added = placed.TryPushBack(TerrainRenderPlaced{assignments.Size() - 1, *key, 0});
            !added) {
            return added;
        }
    }

    Array<TerrainRenderTextureBuild> textures(TerrainAllocator());
    bool hasHoles = false;
    if (!placed.IsEmpty()) {
        auto sharing =
            TerrainHeightmapSharing::Create(state.texels, high.x - low.x + 1, high.y - low.y + 1);
        if (!sharing) {
            return Result<void>::Failure(sharing.Error());
        }

        for (TerrainRenderPlaced& entry : placed) {
            auto placement =
                sharing.Value().Place(IntVec2(entry.key.x - low.x, entry.key.y - low.y));
            if (!placement) {
                return Result<void>::Failure(placement.Error());
            }

            TerrainHeightmapAssignment& assignment = assignments[entry.assignment];
            TerrainRenderComponentValue value;
            if (auto read = world.With<TerrainComponent>(assignment.component,
                                                         [&](TerrainComponent& component) noexcept {
                                                             return TerrainRenderReadComponent(
                                                                 state, component, value);
                                                         });
                !read) {
                return read;
            }

            if (!value.present) {
                // 위에서 높이 평면을 확인했으므로 법선 평면 크기가 틀린 손상이다.
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            entry.textureIndex = placement.Value().textureIndex;
            auto texture =
                TerrainRenderFindTexture(state, sharing.Value(), textures, entry.textureIndex);
            if (!texture) {
                return Result<void>::Failure(texture.Error());
            }

            if (auto copied = TerrainRenderData::CopyComponentMips(
                    state.texels, state.chain.View(), placement.Value(), texture.Value()->size,
                    texture.Value()->chain.View());
                !copied) {
                return copied;
            }

            assignment.slot.texelOffset = placement.Value().texelOffset;
            assignment.slot.scaleBias = placement.Value().scaleBias;
            assignment.slot.localBox = value.box;
            assignment.slot.mipToMipMaxDeltas = Move(value.deltas);
            assignment.slot.heightBlocks = Move(value.heightBlocks);
            hasHoles = hasHoles || value.hasHoles;
        }

        for (TerrainRenderTextureBuild& texture : textures) {
            auto heightmap = TerrainHeightmap::Create(texture.size, state.texels.MipCount(),
                                                      Move(texture.chain));
            if (!heightmap) {
                return Result<void>::Failure(heightmap.Error());
            }

            for (const TerrainRenderPlaced& entry : placed) {
                if (entry.textureIndex == texture.textureIndex) {
                    assignments[entry.assignment].slot.heightmap = heightmap.Value();
                }
            }
        }
    }

    if (auto set = world.With<TerrainProxy>(
            proxy,
            [&](TerrainProxy& value) noexcept { return value.SetHeightmaps(assignments.View()); });
        !set) {
        return set;
    }

    for (const ObjectHandle component : skipped) {
        TerrainRenderNoteSkipped(state, component);
    }

    ++state.outcome.builtProxies;
    state.outcome.builtHeightmaps += static_cast<uint32>(textures.Size());
    state.outcome.builtComponents += static_cast<uint32>(placed.Size());
    if (hasHoles) {
        TerrainRenderNoteHoles(state);
    }

    return Result<void>::Success();
}

// 자리가 없는 component의 예약을 그 proxy의 전체 예약으로 바꾸고, 전체로 만들 proxy의 component를
// requests.components에서 뺀다.
Result<void> TerrainRenderPromote(World& world, TerrainRenderRequests& requests) noexcept {
    // 앞의 proxy 전체 예약이 뒤 component의 예약을 대신하므로 주인을 먼저 모두 모은다.
    Array<ObjectHandle> owners(TerrainAllocator());
    for (const ObjectHandle component : requests.components) {
        ObjectHandle owner{};
        bool needsStructure = false;
        // 읽지 못한 component(파괴됨 등)는 갱신이 같은 오류로 다룬다.
        (void)world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
            owner = value.GetOwner();
            needsStructure = !value.HeightmapSlot().heightmap;
        });
        if (auto added = owners.TryPushBack(owner); !added) {
            return added;
        }

        if (!needsStructure) {
            continue;
        }

        bool listed = false;
        for (const ObjectHandle proxy : requests.proxies) {
            listed = listed || proxy == owner;
        }

        if (!listed) {
            if (auto added = requests.proxies.TryPushBack(owner); !added) {
                return added;
            }
        }
    }

    usize kept = 0;
    for (usize index = 0; index < owners.Size(); ++index) {
        bool rebuilt = false;
        for (const ObjectHandle proxy : requests.proxies) {
            rebuilt = rebuilt || proxy == owners[index];
        }

        if (!rebuilt) {
            requests.components[kept++] = requests.components[index];
        }
    }

    return requests.components.TryResize(kept);
}

} // namespace

Result<TerrainRenderDataOutcome> TerrainWorldRenderData::Process(World& world,
                                                                 const Guid& terrainGuid) noexcept {
    using ProcessResult = Result<TerrainRenderDataOutcome>;
    TerrainWorldSubsystem* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return ProcessResult::Failure(ErrorCode::NotFound);
    }

    TerrainRenderRequests requests;
    if (auto taken = subsystem->TakeRenderRequests(terrainGuid, requests); !taken) {
        return ProcessResult::Failure(taken.Error());
    }

    if (requests.IsEmpty()) {
        return ProcessResult::Success(TerrainRenderDataOutcome{});
    }

    // 준비에 실패하면 꺼낸 예약을 모두 되돌린다.
    const auto putBack = [&](ErrorCode error) noexcept {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} render data requests could not be prepared: {Error}",
                   terrainGuid, ErrorCodeName(error));
        if (auto restored = subsystem->RestoreRenderRequests(terrainGuid, requests); !restored) {
            Log::Error(LogTerrainTools,
                       "Terrain {Terrain} lost render data requests; parts of the terrain show "
                       "old heights until they are edited again: {Error}",
                       terrainGuid, ErrorCodeName(restored.Error()));
        }

        return ProcessResult::Failure(error);
    };

    const TerrainInfo* info = subsystem->FindInfo(terrainGuid);
    auto texels =
        TerrainComponentTexels::Create(info->SubsectionSizeQuads(), info->NumSubsections());
    if (!texels) {
        return putBack(texels.Error());
    }

    TerrainRenderProcess state{
        .world = world,
        .subsystem = *subsystem,
        .guid = terrainGuid,
        .texels = texels.Value(),
        .chain = Array<uint8>(TerrainAllocator()),
        .deltas = Array<double>(TerrainAllocator()),
        .failed = TerrainRenderRequests{},
        .outcome = TerrainRenderDataOutcome{},
        .first = ErrorCode::None,
    };
    if (auto resized = state.chain.TryResize(state.texels.MipChainByteSize()); !resized) {
        return putBack(resized.Error());
    }

    if (auto resized = state.deltas.TryResize(state.texels.MipToMipMaxDeltaCount()); !resized) {
        return putBack(resized.Error());
    }

    if (auto promoted = TerrainRenderPromote(world, requests); !promoted) {
        return putBack(promoted.Error());
    }

    for (const ObjectHandle proxy : requests.proxies) {
        auto built = TerrainRenderBuildProxy(state, proxy);
        if (built) {
            continue;
        }

        // World API 밖에서 파괴된 proxy는 할 일이 없다. proxy가 살아 있으면 component 하나가 사라진
        // 것이어도 나머지를 다시 만들어야 한다.
        auto alive = world.With<TerrainProxy>(proxy, [](TerrainProxy&) noexcept {});
        if (alive || alive.Error() != ErrorCode::StaleHandle) {
            TerrainRenderFail(state, state.failed.proxies, proxy, "terrain actor", built.Error());
        }
    }

    for (const ObjectHandle component : requests.components) {
        TerrainRenderUpdateComponent(state, component);
    }

    if (!state.failed.IsEmpty()) {
        if (auto restored = subsystem->RestoreRenderRequests(terrainGuid, state.failed);
            !restored) {
            Log::Error(LogTerrainTools,
                       "Terrain {Terrain} lost render data requests; parts of the terrain show "
                       "old heights until they are edited again: {Error}",
                       terrainGuid, ErrorCodeName(restored.Error()));
        }
    }

    if (state.first != ErrorCode::None) {
        return ProcessResult::Failure(state.first);
    }

    return ProcessResult::Success(state.outcome);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

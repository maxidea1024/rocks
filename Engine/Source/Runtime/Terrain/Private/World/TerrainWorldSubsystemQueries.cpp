// 지형 World 질의(Docs/Design/Terrain 2.7절 TN2c2b·4.4절 — UE
// ALandscapeProxy::LandscapeActorToWorld L/Private/Landscape.cpp:1960–1966, GetHeightAtLocation
// L/Private/LandscapeCollision.cpp:2714–2733, ULandscapeComponent::GetLayerWeightAtLocation
// L/Private/LandscapeEdit.cpp:2844–2898).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Layers/TerrainHoleWeight.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainWorldSubsystem.h>

#include "../TerrainLog.h"
#include "TerrainObjectGone.h"

#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Object/Object.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks {

namespace {

// 칠 weight byte를 0–1로 바꾸는 분모다(UE GetLayerWeightAtLocation — byte / 255).
constexpr float TerrainWorldQueryWeightScale = 255.0f;
// frame을 찾는 시도 수다(World API 밖 파괴로 사라진 proxy를 정리하고 한 번 더).
constexpr int32 TerrainWorldQueryFrameAttempts = 2;

// 묶음에 넣을 component다(칸 키 행 우선 정렬 — y 다음 x).
struct TerrainWorldQueryEntry {
    IntVec2 key{};
    ObjectHandle component{};
};

// 병합 결과에서 구멍 layer weight 평면이다. 없으면 빈 span이고, 길이가 틀리면 거짓이다.
bool TerrainWorldQueryHoleWeights(const TerrainMergedData& merged, usize vertices,
                                  Span<const uint8>& out) noexcept {
    out = {};
    for (const TerrainMergedWeights& layer : merged.weights) {
        if (layer.layerInfo != EngineTerrainHoleLayerId) {
            continue;
        }

        if (layer.weights.Size() != vertices) {
            return false;
        }

        out = layer.weights.View();
        return true;
    }

    return true;
}

// 칸의 구멍 마커를 채운다: 칸 왼쪽 위 정점의 구멍 weight가 문턱보다 크면 1(4.2절).
void TerrainWorldQueryFillHoles(Span<const uint8> holeWeights, int32 componentSizeQuads,
                                uint8* holes) noexcept {
    const int32 side = componentSizeQuads + 1;
    for (int32 y = 0; y < componentSizeQuads; ++y) {
        for (int32 x = 0; x < componentSizeQuads; ++x) {
            const usize quad = static_cast<usize>(y * componentSizeQuads + x);
            holes[quad] =
                (holeWeights.Size() != 0 &&
                 holeWeights[static_cast<usize>(y * side + x)] > TerrainHoleWeightThreshold)
                    ? 1
                    : 0;
        }
    }
}

// component 편집 소스의 병합 높이·구멍을 묶음 자리에 복사한다. 소스가 없거나 길이가 틀리면 거짓이고
// 자리는 그대로다.
bool TerrainWorldQueryCopyComponent(const TerrainComponent& component, int32 componentSizeQuads,
                                    uint16* heights, uint8* holes) noexcept {
    const TerrainComponentEditData* data = component.EditData();
    if (data == nullptr) {
        return false;
    }

    const usize side = static_cast<usize>(componentSizeQuads) + 1;
    const usize vertices = side * side;
    if (data->merged.heights.Size() != vertices) {
        return false;
    }

    Span<const uint8> holeWeights;
    if (!TerrainWorldQueryHoleWeights(data->merged, vertices, holeWeights)) {
        return false;
    }

    for (usize vertex = 0; vertex < vertices; ++vertex) {
        heights[vertex] = data->merged.heights[vertex];
    }

    TerrainWorldQueryFillHoles(holeWeights, componentSizeQuads, holes);
    return true;
}

} // namespace

void TerrainWorldSubsystem::ComponentEditDataReplaced(TerrainComponent& component) noexcept {
    const ProxyEntry* entry = proxies_.Find(component.GetOwner());
    if (entry == nullptr) {
        return;
    }

    TerrainInfo* info = FindMutableInfo(entry->guid);
    if (info != nullptr && info->componentKeys_.Find(component.Handle()) != nullptr) {
        info->DiscardHeightQuery();
    }
}

const TerrainHeightQuery* TerrainWorldSubsystem::EnsureHeightQuery(TerrainInfo& info) noexcept {
    // 빌리지 못한 component를 뺀 묶음은 그 질의에만 썼다(다시 만든다).
    if (info.heightQuery_ && !info.queryPartial_) {
        return &*info.heightQuery_;
    }

    // 만들기 실패는 칸 테이블·편집 소스가 바뀔 때까지 다시 시도하지 않는다(질의마다 Error가 쌓이지
    // 않게 — DiscardHeightQuery가 기억을 지운다).
    if (info.queryFailed_) {
        return nullptr;
    }

    // World API 밖 파괴로 사라진 component를 만나면 정리하고 한 번 더 만든다(정리가 그 component를
    // 칸 테이블에서 빼므로 두 번째는 만나지 않는다).
    if (!BuildHeightQuery(info)) {
        (void)PurgeGone(info);
        if (!BuildHeightQuery(info)) {
            info.DiscardHeightQuery();
            info.queryFailed_ = true;
            Log::Error(terrain::LogTerrain,
                       "Terrain {Terrain}: the height query could not be built: a component that "
                       "was destroyed outside the World API is still in the terrain index",
                       info.TerrainGuid());
            return nullptr;
        }
    }

    return info.heightQuery_ ? &*info.heightQuery_ : nullptr;
}

bool TerrainWorldSubsystem::BuildHeightQuery(TerrainInfo& info) noexcept {
    info.DiscardHeightQuery();
    World& world = *world_;
    auto fail = [&](ErrorCode error) noexcept {
        info.DiscardHeightQuery();
        info.queryFailed_ = true;
        Log::Error(terrain::LogTerrain,
                   "Terrain {Terrain}: the height query could not be built: {Error}",
                   info.TerrainGuid(), ErrorCodeName(error));
        return true;
    };

    // component 자리는 칸 키 × CSQ다(색인과 같은 출처 — 등록 뒤 sectionBase가 바뀌어도).
    Array<TerrainWorldQueryEntry> ordered(TerrainAllocator());
    if (auto reserved = ordered.TryReserve(info.components_.Count()); !reserved) {
        return fail(reserved.Error());
    }

    info.components_.ForEach(
        [&](const uint64 packed, const TerrainInfo::ComponentEntry& value) noexcept {
            (void)ordered.TryPushBack(
                TerrainWorldQueryEntry{TerrainInfo::UnpackKey(packed), value.component});
        });
    algo::Sort(ordered.View(), [](const TerrainWorldQueryEntry& left,
                                  const TerrainWorldQueryEntry& right) noexcept {
        return left.key.y != right.key.y ? left.key.y < right.key.y : left.key.x < right.key.x;
    });
    const int32 size = info.componentSizeQuads_;
    const usize vertices = (static_cast<usize>(size) + 1) * (static_cast<usize>(size) + 1);
    const usize quads = static_cast<usize>(size) * static_cast<usize>(size);
    Array<IntVec2> bases(TerrainAllocator());
    if (!info.queryHeights_.TryResize(ordered.Size() * vertices) ||
        !info.queryHoles_.TryResize(ordered.Size() * quads) ||
        !info.queryComponents_.TryReserve(ordered.Size()) || !bases.TryReserve(ordered.Size())) {
        return fail(ErrorCode::OutOfMemory);
    }

    usize unreadable = 0;
    usize skipped = 0;
    for (const TerrainWorldQueryEntry& entry : ordered) {
        const ObjectHandle handle = entry.component;
        const usize slot = info.queryComponents_.Size();
        auto copied =
            world.With<TerrainComponent>(handle, [&](TerrainComponent& component) noexcept {
                return TerrainWorldQueryCopyComponent(component, size,
                                                      info.queryHeights_.Data() + slot * vertices,
                                                      info.queryHoles_.Data() + slot * quads);
            });
        if (!copied) {
            if (terrain::IsObjectGone(world, handle)) {
                info.DiscardHeightQuery();
                return false;
            }

            ++unreadable;
            continue;
        }

        if (!copied.Value()) {
            ++skipped;
            continue;
        }

        (void)info.queryComponents_.TryPushBack(handle);
        (void)bases.TryPushBack(IntVec2{entry.key.x * size, entry.key.y * size});
    }

    if (skipped != 0) {
        Log::Warning(
            terrain::LogTerrain,
            "Terrain {Terrain}: {Count} component(s) have no merged heights of the terrain "
            "size and are left out of height queries",
            info.TerrainGuid(), skipped);
    }

    if (unreadable != 0) {
        Log::Warning(
            terrain::LogTerrain,
            "Terrain {Terrain}: {Count} component(s) could not be borrowed and are left out "
            "of height queries (do not query while a terrain component is borrowed)",
            info.TerrainGuid(), unreadable);
    }

    // 쓴 자리만 남긴다(줄이기는 할당하지 않는다). 질의 객체는 그 뒤에 배열을 빌린다.
    const usize used = info.queryComponents_.Size();
    (void)info.queryHeights_.TryResize(used * vertices);
    (void)info.queryHoles_.TryResize(used * quads);
    Array<TerrainHeightQueryComponent> inputs(TerrainAllocator());
    if (!inputs.TryReserve(used) || !info.queryIndices_.Reserve(used)) {
        return fail(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < used; ++index) {
        (void)inputs.TryPushBack(TerrainHeightQueryComponent{
            bases[index],
            Span<const uint16>(info.queryHeights_.Data() + index * vertices, vertices),
            Span<const uint8>(info.queryHoles_.Data() + index * quads, quads)});
        if (auto inserted =
                info.queryIndices_.Insert(info.queryComponents_[index], static_cast<int32>(index));
            !inserted) {
            return fail(inserted.Error());
        }
    }

    auto created = TerrainHeightQuery::Create(size, inputs.View());
    if (!created) {
        return fail(created.Error());
    }

    info.heightQuery_ = Move(created.Value());
    info.queryPartial_ = unreadable != 0;
    return true;
}

Optional<Transform> TerrainWorldSubsystem::FrameOf(TerrainInfo& info) noexcept {
    World& world = *world_;
    for (int32 attempt = 0; attempt < TerrainWorldQueryFrameAttempts; ++attempt) {
        ObjectHandle proxy = info.owner_;
        if (proxy.IsNull() && info.regions_.Size() != 0) {
            proxy = info.regions_[0].proxy;
        }

        if (proxy.IsNull()) {
            return NullOpt;
        }

        struct Placement {
            IntVec2 sectionBase{};
            ObjectHandle root{};
        };

        auto placement = world.With<TerrainProxy>(proxy, [](TerrainProxy& value) noexcept {
            return Placement{value.sectionBase, value.SceneRootHandle()};
        });
        if (!placement && attempt + 1 < TerrainWorldQueryFrameAttempts &&
            terrain::IsObjectGone(world, proxy)) {
            (void)PurgeGone(info);
            continue;
        }

        if (!placement) {
            Log::Warning(terrain::LogTerrain,
                         "Terrain {Terrain}: the terrain actor (slot {Slot}) could not be borrowed "
                         "for the world frame: {Error}",
                         info.TerrainGuid(), proxy.slot, ErrorCodeName(placement.Error()));
            return NullOpt;
        }

        if (placement.Value().root.IsNull()) {
            Log::Warning(
                terrain::LogTerrain,
                "Terrain {Terrain}: the terrain actor (slot {Slot}) has no root component, "
                "so world queries have no frame",
                info.TerrainGuid(), proxy.slot);
            return NullOpt;
        }

        auto frame =
            world.With<SceneComponent>(placement.Value().root, [](SceneComponent& scene) noexcept {
                return Transform(scene.WorldQuaternion(), scene.WorldLocation(),
                                 scene.WorldScale3D());
            });
        if (!frame) {
            Log::Warning(terrain::LogTerrain,
                         "Terrain {Terrain}: the root of terrain actor (slot {Slot}) could not be "
                         "read: {Error}",
                         info.TerrainGuid(), proxy.slot, ErrorCodeName(frame.Error()));
            return NullOpt;
        }

        // UE LandscapeActorToWorld: 이동을 TransformVector(−SectionBase)만큼 옮긴다.
        Transform result = frame.Value();
        const IntVec2 base = placement.Value().sectionBase;
        result.translation =
            result.translation + result.TransformVector(Vec3d(-static_cast<double>(base.x),
                                                              -static_cast<double>(base.y), 0.0));
        return result;
    }

    return NullOpt;
}

Optional<Transform> TerrainWorldSubsystem::TerrainToWorld(const Guid& terrainGuid) noexcept {
    TerrainInfo* info = FindMutableInfo(terrainGuid);
    return info == nullptr ? Optional<Transform>() : FrameOf(*info);
}

Optional<float> TerrainWorldSubsystem::SampleHeight(const Guid& terrainGuid,
                                                    IntVec2 vertex) noexcept {
    TerrainInfo* info = FindMutableInfo(terrainGuid);
    const TerrainHeightQuery* query = info == nullptr ? nullptr : EnsureHeightQuery(*info);
    return query == nullptr ? Optional<float>() : query->SampleHeight(vertex.x, vertex.y);
}

Optional<double> TerrainWorldSubsystem::SampleHeightAt(const Guid& terrainGuid, double x,
                                                       double y) noexcept {
    TerrainInfo* info = FindMutableInfo(terrainGuid);
    const TerrainHeightQuery* query = info == nullptr ? nullptr : EnsureHeightQuery(*info);
    return query == nullptr ? Optional<double>() : query->SampleHeightAt(x, y);
}

Optional<Vec3d> TerrainWorldSubsystem::SampleNormalAt(const Guid& terrainGuid, double x,
                                                      double y) noexcept {
    TerrainInfo* info = FindMutableInfo(terrainGuid);
    if (info == nullptr) {
        return NullOpt;
    }

    const Optional<Transform> frame = FrameOf(*info);
    const TerrainHeightQuery* query = frame ? EnsureHeightQuery(*info) : nullptr;
    if (query == nullptr) {
        return NullOpt;
    }

    // 0 scale frame은 법선이 없다(질의 계약 위반을 부르지 않는다).
    if (frame->scale.x == 0.0 || frame->scale.y == 0.0 || frame->scale.z == 0.0) {
        Log::Warning(terrain::LogTerrain,
                     "Terrain {Terrain}: a terrain actor with a zero scale has no surface normal",
                     terrainGuid);
        return NullOpt;
    }

    const Optional<Vec3d> normal = query->SampleNormalAt(x, y, frame->scale);
    if (!normal) {
        return NullOpt;
    }

    return frame->TransformDirection(*normal);
}

Optional<double> TerrainWorldSubsystem::HeightAtLocation(const Guid& terrainGuid,
                                                         const Vec3d& worldLocation) noexcept {
    TerrainInfo* info = FindMutableInfo(terrainGuid);
    if (info == nullptr) {
        return NullOpt;
    }

    const Optional<Transform> frame = FrameOf(*info);
    const TerrainHeightQuery* query = frame ? EnsureHeightQuery(*info) : nullptr;
    if (query == nullptr) {
        return NullOpt;
    }

    auto local = frame->TryInverseTransformPoint(worldLocation);
    if (!local) {
        Log::Warning(terrain::LogTerrain,
                     "Terrain {Terrain}: a world location cannot be mapped into a terrain actor "
                     "with a zero scale",
                     terrainGuid);
        return NullOpt;
    }

    const Optional<double> height = query->SampleHeightAt(local.Value().x, local.Value().y);
    if (!height) {
        return NullOpt;
    }

    return frame->TransformPoint(Vec3d(local.Value().x, local.Value().y, *height)).z;
}

Optional<TerrainWorldRayHit> TerrainWorldSubsystem::RayCast(const Guid& terrainGuid,
                                                            const Vec3d& worldOrigin,
                                                            const Vec3d& worldDirection,
                                                            double maxDistance) noexcept {
    TerrainInfo* info = FindMutableInfo(terrainGuid);
    if (info == nullptr) {
        return NullOpt;
    }

    const Optional<Transform> frame = FrameOf(*info);
    const TerrainHeightQuery* query = frame ? EnsureHeightQuery(*info) : nullptr;
    if (query == nullptr) {
        return NullOpt;
    }

    auto origin = frame->TryInverseTransformPoint(worldOrigin);
    auto direction = frame->TryInverseTransformVector(worldDirection);
    if (!origin || !direction) {
        Log::Warning(terrain::LogTerrain,
                     "Terrain {Terrain}: a world ray cannot be mapped into a terrain actor with a "
                     "zero scale",
                     terrainGuid);
        return NullOpt;
    }

    // 아핀 변환은 ray 매개변수 t를 바꾸지 않는다(world 점 = frame(로컬 원점 + t · 로컬 방향)).
    const Optional<TerrainRayHit> hit =
        query->RayCast(origin.Value(), direction.Value(), maxDistance, frame->scale);
    if (!hit) {
        return NullOpt;
    }

    TerrainWorldRayHit result;
    result.distance = hit->distance;
    result.position = frame->TransformPoint(hit->position);
    result.normal = frame->TransformDirection(hit->normal);
    result.component = info->queryComponents_[static_cast<usize>(hit->component)];
    result.quad = hit->quad;
    return result;
}

Optional<float> TerrainWorldSubsystem::GetLayerWeightAt(const Guid& terrainGuid,
                                                        const AssetId& layerInfo, double x,
                                                        double y) noexcept {
    ROCKS_ASSERT(!layerInfo.IsNull());
    TerrainInfo* info = FindMutableInfo(terrainGuid);
    const TerrainHeightQuery* query = info == nullptr ? nullptr : EnsureHeightQuery(*info);
    if (query == nullptr) {
        return NullOpt;
    }

    const Optional<TerrainQueryLocation> location = query->Locate(x, y);
    if (!location) {
        return NullOpt;
    }

    World& world = *world_;
    const ObjectHandle handle = info->queryComponents_[static_cast<usize>(location->component)];
    const int32 size = info->componentSizeQuads_;
    struct Sampled {
        float weight = 0.0f;
        bool readable = true;
    };

    auto sampled = world.With<TerrainComponent>(handle, [&](TerrainComponent& component) noexcept {
        Sampled result;
        const TerrainComponentEditData* data = component.EditData();
        if (data == nullptr) {
            result.readable = false;
            return result;
        }

        const usize side = static_cast<usize>(size) + 1;
        for (const TerrainMergedWeights& layer : data->merged.weights) {
            if (layer.layerInfo != layerInfo) {
                continue;
            }

            if (layer.weights.Size() != side * side) {
                result.readable = false;
                return result;
            }

            // UE GetLayerWeightAtLocation: 네 정점 weight / 255의 쌍선형 보간.
            const usize x0 = static_cast<usize>(location->quad.x);
            const usize y0 = static_cast<usize>(location->quad.y);
            auto at = [&](usize vx, usize vy) noexcept {
                return static_cast<float>(layer.weights[vy * side + vx]) /
                       TerrainWorldQueryWeightScale;
            };
            const float fx = static_cast<float>(location->fraction.x);
            const float fy = static_cast<float>(location->fraction.y);
            const float top = math::Lerp(at(x0, y0), at(x0 + 1, y0), fx);
            const float bottom = math::Lerp(at(x0, y0 + 1), at(x0 + 1, y0 + 1), fx);
            result.weight = math::Lerp(top, bottom, fy);
            return result;
        }

        return result;
    });
    if (!sampled) {
        if (terrain::IsObjectGone(world, handle)) {
            (void)PurgeGone(*info);
            return NullOpt;
        }

        Log::Warning(terrain::LogTerrain,
                     "Terrain {Terrain}: component (slot {Slot}) could not be borrowed for a layer "
                     "weight query: {Error}",
                     terrainGuid, handle.slot, ErrorCodeName(sampled.Error()));
        return NullOpt;
    }

    if (!sampled.Value().readable) {
        Log::Warning(terrain::LogTerrain,
                     "Terrain {Terrain}: component (slot {Slot}) has no merged weights of the "
                     "terrain size for a layer weight query",
                     terrainGuid, handle.slot);
        return NullOpt;
    }

    return sampled.Value().weight;
}

Result<void> TerrainWorldSubsystem::NotifyMergedDataChanged(const Guid& terrainGuid,
                                                            ObjectHandle component,
                                                            TerrainMergeKind kind) noexcept {
    // 충돌은 알림 대상이 아니다(질의 묶음은 merged를 읽는다 — 4.6절 5).
    if (!IsValidTerrainMergeKind(kind) || HasTerrainMergeKind(kind, TerrainMergeKind::Collision)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    TerrainInfo* info = FindMutableInfo(terrainGuid);
    if (info == nullptr || info->componentKeys_.Find(component) == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    World& world = *world_;
    if (terrain::IsObjectGone(world, component)) {
        (void)PurgeGone(*info);
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!info->heightQuery_) {
        return Result<void>::Success();
    }

    // 빌리지 못하거나 다시 복사하지 못하면 묶음을 버리고 오류를 돌려준다(묶음이 옛 값으로 남지
    // 않게).
    auto refreshed = world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
        return RefreshQueryCopy(*info, value, kind);
    });
    if (!refreshed) {
        info->DiscardHeightQuery();
        return Result<void>::Failure(refreshed.Error());
    }

    return Result<void>::Success();
}

Result<void> TerrainWorldSubsystem::RefreshQueryCopy(TerrainInfo& info,
                                                     const TerrainComponent& component,
                                                     TerrainMergeKind kind) noexcept {
    // 묶음에서 빠졌던 component는 다시 읽을 수 있게 됐을 수 있으므로 묶음을 버린다.
    const int32* found = info.queryIndices_.Find(component.Handle());
    if (found == nullptr) {
        info.DiscardHeightQuery();
        return Result<void>::Success();
    }

    // 높이·구멍 사본을 그 자리에 다시 복사한다(묶음 배열 크기는 그대로다). 읽을 수 없게 됐으면
    // 묶음을 버린다(다음 질의가 Warning과 함께 뺀다).
    const int32 index = *found;
    const int32 size = info.componentSizeQuads_;
    const usize vertices = (static_cast<usize>(size) + 1) * (static_cast<usize>(size) + 1);
    const usize quads = static_cast<usize>(size) * static_cast<usize>(size);
    const usize slot = static_cast<usize>(index);
    Array<uint16> heights(TerrainAllocator());
    Array<uint8> holes(TerrainAllocator());
    if (auto resized = heights.TryResize(vertices); !resized) {
        return resized;
    }

    if (auto resized = holes.TryResize(quads); !resized) {
        return resized;
    }

    if (!TerrainWorldQueryCopyComponent(component, size, heights.Data(), holes.Data())) {
        info.DiscardHeightQuery();
        return Result<void>::Success();
    }

    if (HasTerrainMergeKind(kind, TerrainMergeKind::Heightmap)) {
        for (usize vertex = 0; vertex < vertices; ++vertex) {
            info.queryHeights_[slot * vertices + vertex] = heights[vertex];
        }

        info.heightQuery_->RefreshBounds(index);
    }

    if (HasTerrainMergeKind(kind, TerrainMergeKind::Weightmap)) {
        for (usize quad = 0; quad < quads; ++quad) {
            info.queryHoles_[slot * quads + quad] = holes[quad];
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
#endif

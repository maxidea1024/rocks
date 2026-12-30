// 지형 렌더 자료 예약(Docs/Design/Terrain 3.10.3절 — 병합 예약과 따로 둔다).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/World/TerrainRenderRequests.h>
#include <Terrain/World/TerrainWorldSubsystem.h>

#include "../TerrainLog.h"
#include "TerrainObjectGone.h"

#include <Core/Algorithms.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <World/World.h>

namespace rocks {

namespace {

Result<void> TerrainRenderAddComponent(HashSet<ObjectHandle>& requests,
                                       ObjectHandle component) noexcept {
    auto inserted = requests.Add(component);
    return inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
}

} // namespace

Result<void> TerrainWorldSubsystem::AddRenderProxy(TerrainInfo& info, ObjectHandle proxy) noexcept {
    // proxy 전체 예약은 그 proxy의 component 예약을 대신한다(꺼낼 때 거른다).
    for (const ObjectHandle existing : info.renderProxies_) {
        if (existing == proxy) {
            return Result<void>::Success();
        }
    }

    return info.renderProxies_.TryPushBack(proxy);
}

void TerrainWorldSubsystem::FinishRenderReserve(const TerrainInfo& info,
                                                const Result<void>& added) noexcept {
    if (!added) {
        Log::Error(terrain::LogTerrain,
                   "Terrain {Terrain}: the render data is out of date: its rebuild could not be "
                   "requested: {Error}",
                   info.guid_, ErrorCodeName(added.Error()));
        return;
    }

    ++renderRequestSerial_;
}

void TerrainWorldSubsystem::NoteMerged(TerrainInfo& info, ObjectHandle component) noexcept {
    ++grassInputSerial_;
    ++renderInputSerial_;
    const uint64* key = info.componentKeys_.Find(component);
    if (TerrainInfo::ComponentEntry* entry =
            key == nullptr ? nullptr : info.components_.Find(*key)) {
        entry->mergedRevision = ++mergedRevision_;
    }
}

void TerrainWorldSubsystem::ReserveRenderData(TerrainInfo& info, ObjectHandle proxy) noexcept {
    FinishRenderReserve(info, AddRenderProxy(info, proxy));
}

void TerrainWorldSubsystem::ReserveRenderComponent(TerrainInfo& info,
                                                   HashSet<ObjectHandle>& requests,
                                                   ObjectHandle component) noexcept {
    FinishRenderReserve(info, TerrainRenderAddComponent(requests, component));
}

Result<void> TerrainWorldSubsystem::RequestRenderData(const Guid& terrainGuid,
                                                      ObjectHandle proxy) noexcept {
    TerrainInfo* info = FindMutableInfo(terrainGuid);
    if (info == nullptr || proxy.IsNull() || !info->IsRegistered(proxy)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto added = AddRenderProxy(*info, proxy); !added) {
        return added;
    }

    ++renderRequestSerial_;
    return Result<void>::Success();
}

Result<void> TerrainWorldSubsystem::RequestRenderComponent(
    const Guid& terrainGuid, ObjectHandle component,
    HashSet<ObjectHandle> TerrainInfo::* requests) noexcept {
    TerrainInfo* info = FindMutableInfo(terrainGuid);
    if (info == nullptr || component.IsNull() || info->componentKeys_.Find(component) == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto added = TerrainRenderAddComponent(info->*requests, component); !added) {
        return added;
    }

    ++renderRequestSerial_;
    return Result<void>::Success();
}

Result<void> TerrainWorldSubsystem::RequestRenderHeightmap(const Guid& terrainGuid,
                                                           ObjectHandle component) noexcept {
    return RequestRenderComponent(terrainGuid, component, &TerrainInfo::renderComponents_);
}

Result<void> TerrainWorldSubsystem::RequestRenderWeightmap(const Guid& terrainGuid,
                                                           ObjectHandle component) noexcept {
    return RequestRenderComponent(terrainGuid, component, &TerrainInfo::renderWeights_);
}

Result<void> TerrainWorldSubsystem::TakeRenderRequests(const Guid& terrainGuid,
                                                       TerrainRenderRequests& out) noexcept {
    out.proxies.Clear();
    out.components.Clear();
    out.weightComponents.Clear();
    TerrainInfo* info = FindMutableInfo(terrainGuid);
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    struct Keyed {
        IntVec2 key{};
        ObjectHandle component{};
        bool heights = false;
        bool weights = false;
    };

    const usize heightCount = info->renderComponents_.Count();
    const usize weightCount = info->renderWeights_.Count();
    Array<Keyed> keyed(TerrainAllocator());
    if (auto reserved = keyed.TryReserve(heightCount + weightCount); !reserved) {
        return reserved;
    }

    if (auto reserved = out.components.TryReserve(heightCount); !reserved) {
        return reserved;
    }

    if (auto reserved = out.weightComponents.TryReserve(weightCount); !reserved) {
        return reserved;
    }

    if (auto reserved = out.proxies.TryReserve(info->renderProxies_.Size()); !reserved) {
        return reserved;
    }

    for (const ObjectHandle proxy : info->proxies_) {
        for (const ObjectHandle requested : info->renderProxies_) {
            if (requested == proxy) {
                (void)out.proxies.TryPushBack(proxy);
            }
        }
    }

    info->components_.ForEach(
        [&](const uint64 packed, const TerrainInfo::ComponentEntry& value) noexcept {
            const bool heights = info->renderComponents_.Contains(value.component);
            const bool weights = info->renderWeights_.Contains(value.component);
            if (!(heights || weights) || out.proxies.Contains(value.proxy)) {
                return;
            }

            (void)keyed.TryPushBack(
                Keyed{TerrainInfo::UnpackKey(packed), value.component, heights, weights});
        });
    algo::Sort(keyed.View(), [](const Keyed& left, const Keyed& right) noexcept {
        return left.key.y != right.key.y ? left.key.y < right.key.y : left.key.x < right.key.x;
    });
    for (const Keyed& entry : keyed) {
        if (entry.heights) {
            (void)out.components.TryPushBack(entry.component);
        }

        if (entry.weights) {
            (void)out.weightComponents.TryPushBack(entry.component);
        }
    }

    info->renderProxies_.Clear();
    info->renderComponents_.Clear();
    info->renderWeights_.Clear();
    return Result<void>::Success();
}

Result<void>
TerrainWorldSubsystem::RestoreRenderRequests(const Guid& terrainGuid,
                                             const TerrainRenderRequests& requests) noexcept {
    TerrainInfo* info = FindMutableInfo(terrainGuid);
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 처리하는 동안 사라진 proxy·component는 되돌리지 않는다.
    Result<void> first = Result<void>::Success();
    const auto keepFirst = [&first](Result<void>&& added) noexcept {
        if (!added && first) {
            first = Move(added);
        }
    };
    for (const ObjectHandle proxy : requests.proxies) {
        if (info->IsRegistered(proxy)) {
            keepFirst(AddRenderProxy(*info, proxy));
        }
    }

    const auto restore = [&](Span<const ObjectHandle> components,
                             HashSet<ObjectHandle>& target) noexcept {
        for (const ObjectHandle component : components) {
            if (info->componentKeys_.Find(component) != nullptr) {
                keepFirst(TerrainRenderAddComponent(target, component));
            }
        }
    };
    restore(requests.components.View(), info->renderComponents_);
    restore(requests.weightComponents.View(), info->renderWeights_);
    return first;
}

bool TerrainWorldSubsystem::HasRenderRequests(const Guid& terrainGuid) const noexcept {
    const TerrainInfo* info = FindInfo(terrainGuid);
    return info != nullptr &&
           (!info->renderProxies_.IsEmpty() || info->renderComponents_.Count() != 0 ||
            info->renderWeights_.Count() != 0);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

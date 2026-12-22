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
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <World/World.h>

namespace rocks {

Result<void> TerrainWorldSubsystem::AddRenderRequest(TerrainInfo& info, ObjectHandle proxy,
                                                     ObjectHandle component) noexcept {
    // proxy 전체 예약은 그 proxy의 component 예약을 대신한다(꺼낼 때 거른다).
    if (component.IsNull()) {
        for (const ObjectHandle existing : info.renderProxies_) {
            if (existing == proxy) {
                return Result<void>::Success();
            }
        }

        return info.renderProxies_.TryPushBack(proxy);
    }

    auto inserted = info.renderComponents_.Add(component);
    return inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
}

void TerrainWorldSubsystem::ReserveRenderData(TerrainInfo& info, ObjectHandle proxy,
                                              ObjectHandle component) noexcept {
    if (auto added = AddRenderRequest(info, proxy, component); !added) {
        Log::Error(terrain::LogTerrain,
                   "Terrain {Terrain}: the render data is out of date: its rebuild could not be "
                   "requested: {Error}",
                   info.guid_, ErrorCodeName(added.Error()));
        return;
    }

    ++renderRequestSerial_;
}

Result<void> TerrainWorldSubsystem::RequestRenderData(const Guid& terrainGuid,
                                                      ObjectHandle proxy) noexcept {
    TerrainInfo* info = FindMutableInfo(terrainGuid);
    if (info == nullptr || proxy.IsNull() || !info->IsRegistered(proxy)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto added = AddRenderRequest(*info, proxy, ObjectHandle{}); !added) {
        return added;
    }

    ++renderRequestSerial_;
    return Result<void>::Success();
}

Result<void> TerrainWorldSubsystem::RequestRenderHeightmap(const Guid& terrainGuid,
                                                           ObjectHandle component) noexcept {
    TerrainInfo* info = FindMutableInfo(terrainGuid);
    if (info == nullptr || component.IsNull() || info->componentKeys_.Find(component) == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto added = AddRenderRequest(*info, ObjectHandle{}, component); !added) {
        return added;
    }

    ++renderRequestSerial_;
    return Result<void>::Success();
}

Result<void> TerrainWorldSubsystem::TakeRenderRequests(const Guid& terrainGuid,
                                                       TerrainRenderRequests& out) noexcept {
    out.proxies.Clear();
    out.components.Clear();
    TerrainInfo* info = FindMutableInfo(terrainGuid);
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    struct Keyed {
        IntVec2 key{};
        ObjectHandle component{};
    };

    Array<Keyed> keyed(TerrainAllocator());
    if (auto reserved = keyed.TryReserve(info->renderComponents_.Count()); !reserved) {
        return reserved;
    }

    if (auto reserved = out.components.TryReserve(info->renderComponents_.Count()); !reserved) {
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
            if (!info->renderComponents_.Contains(value.component)) {
                return;
            }

            for (const ObjectHandle proxy : out.proxies) {
                if (proxy == value.proxy) {
                    return;
                }
            }

            (void)keyed.TryPushBack(Keyed{TerrainInfo::UnpackKey(packed), value.component});
        });
    algo::Sort(keyed.View(), [](const Keyed& left, const Keyed& right) noexcept {
        return left.key.y != right.key.y ? left.key.y < right.key.y : left.key.x < right.key.x;
    });
    for (const Keyed& entry : keyed) {
        (void)out.components.TryPushBack(entry.component);
    }

    info->renderProxies_.Clear();
    info->renderComponents_.Clear();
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
    for (const ObjectHandle proxy : requests.proxies) {
        if (!info->IsRegistered(proxy)) {
            continue;
        }

        if (auto added = AddRenderRequest(*info, proxy, ObjectHandle{}); !added && first) {
            first = Move(added);
        }
    }

    for (const ObjectHandle component : requests.components) {
        if (info->componentKeys_.Find(component) == nullptr) {
            continue;
        }

        if (auto added = AddRenderRequest(*info, ObjectHandle{}, component); !added && first) {
            first = Move(added);
        }
    }

    return first;
}

bool TerrainWorldSubsystem::HasRenderRequests(const Guid& terrainGuid) const noexcept {
    const TerrainInfo* info = FindInfo(terrainGuid);
    return info != nullptr &&
           (!info->renderProxies_.IsEmpty() || info->renderComponents_.Count() != 0);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

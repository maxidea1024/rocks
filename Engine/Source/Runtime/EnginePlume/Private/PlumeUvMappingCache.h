#pragma once

#include "PlumeMeshUvMapping.h"

#include <AssetRuntime/AssetManager.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Mesh/SkeletalMesh/SkinnedMeshLodVertices.h>
#include <Mesh/StaticMesh/StaticMeshLodVertices.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// World 하나의 UV 매핑 캐시다(UE FNDI_StaticMesh_GeneratedData·FNDI_SkeletalMesh_GeneratedData —
// Docs/Design/Plume/09-DataPorts/09.20.9-Pu8g3UvMapping.ko.md "World 캐시", 09.21.8절). key는
// (메시 객체, LOD, UV 셋)이고 같은 key의 포트 인스턴스는 한 매핑을 같이 쥔다. 정적·스킨 메시는
// 객체가 달라 key가 겹치지 않는다. PlumeWorldSubsystem이 갖는다(UvMappings).
//
// 사용 예(포트 tick):
//   auto mapping = cache.Acquire(manager, state.lease, mesh, state.lodIndex, uvSet, *state.lod);
//   if (mapping) { state.uvMapping = Move(mapping.Value()); }
//
// 스레드: 게임 스레드만(포트 tick·subsystem tick). 쥔 매핑은 어느 스레드에서도 읽는다.
class ROCKS_ENGINEPLUME_API PlumeUvMappingCache final {
public:
    explicit PlumeUvMappingCache(Allocator& allocator) noexcept;

    PlumeUvMappingCache(const PlumeUvMappingCache&) = delete;
    PlumeUvMappingCache& operator=(const PlumeUvMappingCache&) = delete;

    // key의 매핑이다. 없으면 lease를 복제해 바로 만든다(UE bNeedsDataImmediately — 동기). uvSet은
    // vertices의 UV 채널 수보다 작아야 한다(부르는 쪽이 검사). 오류: lease 복제 실패는 그
    // 오류(DuplicateLease), 할당 실패 OutOfMemory — 둘 다 캐시는 그대로다.
    Result<SharedPtr<const PlumeMeshUvMapping>>
    Acquire(AssetManager& manager, const AssetLease& lease, ObjectHandle mesh, int32 lod,
            uint32 uvSet, const StaticMeshLodVertices& vertices) noexcept;

    // 스킨 메시 LOD 창 판이다(규칙은 위와 같다).
    Result<SharedPtr<const PlumeMeshUvMapping>>
    Acquire(AssetManager& manager, const AssetLease& lease, ObjectHandle mesh, int32 lod,
            uint32 uvSet, const SkinnedMeshLodVertices& vertices) noexcept;

    // 캐시만 쥔(다른 쥔 곳 없음) 매핑을 지운다(UE CanBeDestroyed). 그 lease도 놓는다.
    void Trim() noexcept;

    // 모든 항목을 놓는다(World 정리 — 인스턴스가 쥔 매핑은 인스턴스가 놓을 때까지 산다).
    void Clear() noexcept;

    usize Size() const noexcept {
        return entries_.Size();
    }

private:
    struct Entry {
        ObjectHandle mesh;
        int32 lod = -1;
        uint32 uvSet = 0;
        SharedPtr<const PlumeMeshUvMapping> mapping;
    };

    // 두 Acquire의 공용 몸이다(정의는 .cpp — 거기서만 부른다).
    template <typename Window>
    Result<SharedPtr<const PlumeMeshUvMapping>>
    AcquireWindow(AssetManager& manager, const AssetLease& lease, ObjectHandle mesh, int32 lod,
                  uint32 uvSet, const Window& vertices) noexcept;

    Allocator& allocator_;
    Array<Entry> entries_;
};

} // namespace rocks

#include "PlumeUvMappingCache.h"

#include <Core/Move.h>

// UV 매핑 World 캐시다(Docs/Design/Plume/09-DataPorts/09.20.9-Pu8g3UvMapping.ko.md "World 캐시").
namespace rocks {

PlumeUvMappingCache::PlumeUvMappingCache(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator) {
}

template <typename Window>
Result<SharedPtr<const PlumeMeshUvMapping>>
PlumeUvMappingCache::AcquireWindow(AssetManager& manager, const AssetLease& lease,
                                   ObjectHandle mesh, int32 lod, uint32 uvSet,
                                   const Window& vertices) noexcept {
    using Mapping = SharedPtr<const PlumeMeshUvMapping>;
    for (const Entry& entry : entries_) {
        if (entry.mesh == mesh && entry.lod == lod && entry.uvSet == uvSet) {
            return Result<Mapping>::Success(entry.mapping);
        }
    }

    auto duplicate = manager.DuplicateLease(lease);
    if (!duplicate) {
        return Result<Mapping>::Failure(duplicate.Error());
    }

    if (auto reserved = entries_.TryReserve(entries_.Size() + 1); !reserved) {
        return Result<Mapping>::Failure(reserved.Error());
    }

    auto made = SharedPtr<PlumeMeshUvMapping>::TryMake(allocator_, allocator_,
                                                       Move(duplicate.Value()), vertices, uvSet);
    if (!made) {
        return Result<Mapping>::Failure(made.Error());
    }

    if (auto built = made.Value()->Build(); !built) {
        return Result<Mapping>::Failure(built.Error());
    }

    Entry entry;
    entry.mesh = mesh;
    entry.lod = lod;
    entry.uvSet = uvSet;
    entry.mapping = Mapping(Move(made.Value()));
    // 용량을 잡았으므로 실패하지 않는다.
    (void)entries_.TryPushBack(Move(entry));
    return Result<Mapping>::Success(entries_[entries_.Size() - 1].mapping);
}

Result<SharedPtr<const PlumeMeshUvMapping>>
PlumeUvMappingCache::Acquire(AssetManager& manager, const AssetLease& lease, ObjectHandle mesh,
                             int32 lod, uint32 uvSet,
                             const StaticMeshLodVertices& vertices) noexcept {
    return AcquireWindow(manager, lease, mesh, lod, uvSet, vertices);
}

Result<SharedPtr<const PlumeMeshUvMapping>>
PlumeUvMappingCache::Acquire(AssetManager& manager, const AssetLease& lease, ObjectHandle mesh,
                             int32 lod, uint32 uvSet,
                             const SkinnedMeshLodVertices& vertices) noexcept {
    return AcquireWindow(manager, lease, mesh, lod, uvSet, vertices);
}

void PlumeUvMappingCache::Trim() noexcept {
    // 매핑을 쥐고 놓는 곳(캐시·포트 인스턴스 만들기·없애기)은 모두 World 게임 스레드다(9.17.2절).
    // VM worker는 인스턴스가 쥔 포인터로 읽기만 하고 복사하지 않는다. 그래서 여기서 본 수는
    // 정확하다.
    usize kept = 0;
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].mapping.UseCount() <= 1) {
            continue;
        }

        if (kept != index) {
            entries_[kept] = Move(entries_[index]);
        }

        ++kept;
    }

    // 줄이기는 실패하지 않는다.
    (void)entries_.TryResize(kept);
}

void PlumeUvMappingCache::Clear() noexcept {
    entries_.Clear();
}

} // namespace rocks

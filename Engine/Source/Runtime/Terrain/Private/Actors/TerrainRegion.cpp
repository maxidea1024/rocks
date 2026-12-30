// 지형 격자 한 칸 Actor(Docs/Design/Terrain 2.2절 TN2b 세부 — UE ALandscapeStreamingProxy).
#include <Terrain/Actors/TerrainRegion.generated.h>

#include <Base/Compiler.h>
#if ROCKS_WITH_EDITOR_DATA
#include <Terrain/Actors/TerrainSharedProperties.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>

#include "../TerrainLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Text/NamePool.h>
#include <World/World.h>
#endif

namespace rocks {

TerrainRegion::TerrainRegion(Allocator& allocator) noexcept
    : TerrainProxy(allocator), terrain(allocator), overriddenSharedProperties(allocator) {
}

TerrainRegion::~TerrainRegion() noexcept = default;

#if ROCKS_WITH_EDITOR_DATA
bool TerrainRegion::CanEdit(const EditQuery& query) const noexcept {
    // 주인 → region 복사(Propagation)와 undo는 잠그지 않는다(UE CopyProperty·undo는 CanEditChange를
    // 거치지 않는다).
    if (query.origin != EditOrigin::User && query.origin != EditOrigin::Tool) {
        return true;
    }

    if (!Actor::CanEdit(query)) {
        return false;
    }

    const TerrainSharedProperty* shared = FindTerrainSharedPropertyByField(query.memberField);
    if (shared == nullptr) {
        return true;
    }

    // 원형(World 밖 — UE IsTemplate)은 상속 필드를 연다(ALandscapeProxy). 덮어쓰기 가능 필드는
    // 원형이어도 마커를 본다(ALandscapeStreamingProxy).
    if (shared->kind == TerrainSharedPropertyKind::Inherited) {
        return !HasWorld();
    }

    return IsOverridden(shared->name);
}

bool TerrainRegion::IsOverridden(StringView name) const noexcept {
    if (overriddenSharedProperties.IsEmpty()) {
        return false;
    }

    // World 밖 객체는 이름 pool을 볼 수 없어 마커 이름을 대조하지 못한다 — 마커가 있으면 연다(2.2절
    // 한계).
    if (!HasWorld()) {
        return true;
    }

    const NamePool* pool = GetWorld().Objects().Names();
    if (pool == nullptr) {
        Log::Error(terrain::LogTerrain,
                   "The terrain region override of '{Name}' could not be read: the region has "
                   "override marks but its world has no object name pool",
                   name);
        return false;
    }

    auto token = pool->TryFind(name);
    if (!token) {
        // 이름이 pool에 없으면 어느 region도 그 필드를 표시하지 않았다.
        if (token.Error() != ErrorCode::NotFound) {
            Log::Error(terrain::LogTerrain,
                       "The terrain region override of '{Name}' could not be read: the name could "
                       "not be looked up: {Error}",
                       name, ErrorCodeName(token.Error()));
        }

        return false;
    }

    for (const Name marked : overriddenSharedProperties) {
        if (marked == token.Value()) {
            return true;
        }
    }

    return false;
}

ObjectHandle TerrainRegion::OutlinerParent() const noexcept {
    const auto* subsystem = HasWorld() ? GetWorld().GetSubsystem<TerrainWorldSubsystem>() : nullptr;
    const TerrainInfo* const info =
        subsystem != nullptr ? subsystem->FindInfo(terrainGuid) : nullptr;
    return info != nullptr ? info->Owner() : ObjectHandle{};
}
#endif

} // namespace rocks

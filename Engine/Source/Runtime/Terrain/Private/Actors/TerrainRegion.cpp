// 지형 격자 한 칸 Actor(Docs/Design/Terrain 2.2절 TN2b 세부 — UE ALandscapeStreamingProxy).
#include <Terrain/Actors/TerrainRegion.generated.h>

#include <Base/Compiler.h>
#if ROCKS_WITH_EDITOR_DATA
#include <Terrain/Actors/TerrainSharedProperties.h>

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
    // 거치지 않는다). World 밖 region은 원형이다(UE IsTemplate).
    if ((query.origin != EditOrigin::User && query.origin != EditOrigin::Tool) || !HasWorld()) {
        return true;
    }

    const TerrainSharedProperty* shared = FindTerrainSharedPropertyByField(query.memberField);
    if (shared == nullptr) {
        return true;
    }

    if (shared->kind == TerrainSharedPropertyKind::Inherited) {
        return false;
    }

    const NamePool* pool = GetWorld().Objects().Names();
    if (pool == nullptr) {
        Log::Error(terrain::LogTerrain,
                   "Terrain region edit of '{Name}' was locked: the object name pool is missing",
                   shared->name);
        return false;
    }

    auto token = pool->TryFind(shared->name);
    if (!token) {
        // 이름이 pool에 없으면 어느 region도 그 필드를 표시하지 않았다.
        if (token.Error() != ErrorCode::NotFound) {
            Log::Error(terrain::LogTerrain,
                       "Terrain region edit of '{Name}' was locked: the override name could not "
                       "be looked up: {Error}",
                       shared->name, ErrorCodeName(token.Error()));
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
#endif

} // namespace rocks

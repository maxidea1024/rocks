#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/HashMap.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>
#include <World/Materials/SceneMaterialRef.h>

#include "TerrainDisplayMaterialKey.h"

namespace rocks {

class NamePool;
class RenderMaterialScene;

} // namespace rocks

namespace rocks::terrain {

// 표시가 만든 런타임 머티리얼이다(Docs/Design/Terrain 7.8.4절). 값이 같은 표시는 하나를 나누고,
// 마지막 쓰는 쪽이 놓으면 World에서도 놓는다.
//
// 사용 예:
//   auto flat = cache.Use(materials, names, key);   // 쓰는 수 하나
//   ... 새 표시를 보낸 뒤 ...
//   cache.Release(&materials, previous);
//
// 스레드: World의 게임 스레드 전용이다.
class TerrainDisplayMaterialCache final {
public:
    TerrainDisplayMaterialCache() noexcept = default;
    TerrainDisplayMaterialCache(const TerrainDisplayMaterialCache&) = delete;
    TerrainDisplayMaterialCache& operator=(const TerrainDisplayMaterialCache&) = delete;

    // key의 머티리얼을 하나 쓴다. 오류(쓰는 수 그대로): 만들기나 값 정하기의 오류, 할당 실패.
    Result<RuntimeMaterialId> Use(RenderMaterialScene& materials, NamePool& names,
                                  const TerrainDisplayMaterialKey& key) noexcept;

    // 쓰는 수를 하나 뺀다. materials가 null이면(World가 내려가는 중) 기억만 지운다.
    void Release(RenderMaterialScene* materials, RuntimeMaterialId id) noexcept;

    // 머티리얼을 하나 만들거나(id가 null) 값을 바꾼다. 나누어 쓰지 않는 머티리얼(붓)도 쓴다. 오류:
    // Use와 같다. 실패해도 만든 머티리얼은 id에 남는다.
    static Result<void> Apply(RenderMaterialScene& materials, NamePool& names,
                              const TerrainDisplayMaterialKey& key, RuntimeMaterialId& id) noexcept;

private:
    struct Entry {
        TerrainDisplayMaterialKey key;
        uint32 users = 0;
    };

    HashMap<TerrainDisplayMaterialKey, RuntimeMaterialId> ids_{TerrainAllocator()};
    HashMap<RuntimeMaterialId, Entry> entries_{TerrainAllocator()};
};

} // namespace rocks::terrain

#endif // ROCKS_WITH_EDITOR_DATA

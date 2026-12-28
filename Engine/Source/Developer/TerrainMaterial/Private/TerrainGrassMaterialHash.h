#pragma once

#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct MaterialCookGatherContext;
struct TerrainGatheredMaterial;

// grass map의 생성 키에 드는 머티리얼 해시다(Docs/Design/Terrain 6.8.2절 "머티리얼 해시").
// gathered는 material에서 모은 것이다. 오류: Registry 조회와 값 순회의 오류, 할당 실패.
Result<ContentHash> TerrainGrassMaterialHash(const MaterialCookGatherContext& context,
                                             ObjectHandle material,
                                             const TerrainGatheredMaterial& gathered) noexcept;

} // namespace rocks

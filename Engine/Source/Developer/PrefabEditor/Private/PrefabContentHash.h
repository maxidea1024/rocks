#pragma once

#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Prefab/PrefabCookFlatten.h>

namespace rocks::prefab_cook {

// 서버와 클라이언트가 같아야 하는 쿠킹 원형의 해시다(Docs/Design/GameNetworking 6.69절). 만들
// 객체를 정하는 모든 칸을 넣는다. cookedRevision은 편집 원본에서 나와 EditorOnly 값을 고쳐도
// 달라지므로 넣지 않는다.
ROCKS_PREFABEDITOR_API Result<ContentHash>
HashPrefabContent(const PrefabCookedFields& fields) noexcept;

} // namespace rocks::prefab_cook

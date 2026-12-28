#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <World/SoftEntityId.h>

namespace rocks {

class ActorDuplicateContext;
class World;

// 복제한 패치나 brush가 붙은 edit layer를 맞춘다(Docs/Design/Terrain 19.5절). terrain이 함께 복제한
// 지형이면 editLayer를 그 사본의 새 GUID로 바꾸고, 아니면 그대로 둔다. actor는 terrain을 든 사본
// Actor다. 오류: 할당 실패, actor가 World의 Actor가 아님.
Result<void> FollowDuplicatedTerrain(World& world, ActorDuplicateContext& context,
                                     ObjectHandle actor, const SoftEntityId& terrain,
                                     Guid& editLayer) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

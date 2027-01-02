#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>

namespace rocks {

class World;

// 식생을 심을 땅이 다 읽혔는지다: 레벨(World::IsLoadSettled)과 모든 정적 메시 컴포넌트의 메시다.
// 읽는 중인 메시는 충돌이 없어 광선이 지나간다. 컴포넌트를 모두 보므로 식물마다 부르지 않는다.
// 오류: 할당 실패.
Result<bool> IsFoliageGroundLoaded(World& world) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

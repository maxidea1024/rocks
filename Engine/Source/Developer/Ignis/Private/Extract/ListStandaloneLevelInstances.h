#pragma once

#include <Base/Guid.h>
#include <Core/Containers/HashSet.h>
#include <Core/Result.h>

namespace rocks {
class Allocator;
class World;
} // namespace rocks

namespace rocks::bake_extract {

// world에서 따로 읽는 레벨 인스턴스(LevelInstanceRuntimeBehavior::Standalone이거나 배치가 펼친
// 것)의 레벨 인스턴스 Guid를 out에 더한다. 그 안에 놓인 인스턴스도 든다. 게임에서 바깥 레벨의 셀에
// 나뉘지 않는 Level이라, 그 결과에는 스트리밍 주인이 없다(Docs/Design/Ignis 14.17.3절). 오류: 할당
// 실패.
Result<void> ListStandaloneLevelInstances(Allocator& allocator, World& world,
                                          HashSet<Guid>& out) noexcept;

} // namespace rocks::bake_extract

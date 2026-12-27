#pragma once

#include <World/World.h>

namespace rocks::editor {

// object가 사용자에게 보이는 Actor이거나 그런 Actor의
// Component인지다(Docs/Design/RocksStrata 24.5절 세부 14 — Actor::IsListedInOutliner). Outliner 행,
// 레벨 선택 명령, 선택 관문, Inspector의 객체 후보가 같은 판정을 쓴다. Actor도 Component도 아닌
// 객체(하위 객체)는 참이다. 게임 스레드 전용이다.
//
// 사용 예:
//   auto listed = IsListedInEditor(world, actor);
//   if (!listed || !listed.Value()) { return; }   // 고르지 않는다
//
// 오류: 빈 handle이나 사라진 객체는 StaleHandle, 객체를 읽지 못하면 그 오류다("보임"으로 바꾸지
// 않는다).
ROCKS_EDITORBACKEND_API Result<bool> IsListedInEditor(World& world, ObjectHandle object) noexcept;

} // namespace rocks::editor

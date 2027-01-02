#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

// object가 World에 펼친 prefab 인스턴스의 Actor이거나 그 안의 객체(Component, 하위 객체)인지다.
// 인스턴스의 override가 더한 Actor도 참이다. Unpack한 Actor와 끌어 놓는 동안 보이는 미리보기
// Actor는 거짓이다. 이 World의 객체가 아니면 거짓이다.
//
// 편집기의 거부가 모두 이 함수로 판정한다(Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.16절).
// World의 종류는 보지 않는다. 게임 중인 World의 객체를 물어도 같은 뜻이다.
//
// 사용 예:
//   if (IsPlacedPrefabObject(world, actor)) { /* 레벨에서 지우거나 옮겨 붙일 수 없다 */ }
//
// 게임 스레드 전용이다.
ROCKS_EDITORBACKEND_API bool IsPlacedPrefabObject(World& world, ObjectHandle object) noexcept;

} // namespace rocks::editor

#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 레벨 에디터가 actor를 골랐는지다. 고른 동안만 디버그 그림을 그리는 컴포넌트가 쓴다. 에디터는 고른
// Actor의 컴포넌트 가운데 보일 것이 있는 것에 표시를 남긴다(RenderSceneSubsystem::
// SetEditorSelection). 하나라도 표시가 있으면 참이다. 렌더 장면이 없는 World에서는 거짓이다.
//
// 사용 예:
//   if (world.Kind() == WorldKind::Editor && !IsActorSelectedInEditor(world, GetOwner())) {
//       return;
//   }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_WORLDINTEGRATION_API bool IsActorSelectedInEditor(World& world, ObjectHandle actor) noexcept;

} // namespace rocks

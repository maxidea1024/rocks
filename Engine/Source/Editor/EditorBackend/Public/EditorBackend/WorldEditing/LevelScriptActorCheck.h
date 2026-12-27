#pragma once

#include <World/World.h>

// 레벨 스크립트 Actor 판정이다(Docs/Design/LevelScript 11.10절 — 만들기·지우기 거부, 폴더, 기즈모,
// Outliner, Inspector 후보가 함께 쓴다). IsWorldSettingsActor와 같이 객체 형을 Registry에서 읽고
// 객체를 Borrow하지 않으므로 다른 Borrow 중에도 Busy가 나지 않는다. 게임 스레드 전용이다.
namespace rocks::editor {

// object가 LevelScript 파생(프로젝트·Sparks 레벨 스크립트 클래스 포함) Actor면 참, 다른 Actor·
// Component·하위 객체면 거짓이다. 오류: 형을 읽지 못하면 그 오류(빈·사라진 handle은 StaleHandle 등
// — 부르는 쪽이 처리한다, "아님"으로 바꾸지 않는다).
//
// 사용 예:
//   auto script = IsLevelScriptActor(world, actor);
//   if (!script) { return Result<void>::Failure(script.Error()); }
//   if (script.Value()) { /* Actor 명령에서 뺀다 */ }
ROCKS_EDITORBACKEND_API Result<bool> IsLevelScriptActor(World& world, ObjectHandle object) noexcept;

} // namespace rocks::editor

#pragma once

#include <World/World.h>

// Level의 WorldSettings Actor 판정이다(Docs/Design/RocksStrata/41-WorldSettingsPanel.ko.md 41.5절 0
// — 선택 관문·삭제·만들기·Inspector 후보가 함께 쓴다). 객체 형을 Registry에서 읽고 WorldSettings
// 파생인지 본다 — 객체를 Borrow하지 않으므로 다른 Borrow 중에도 Busy가 나지 않는다. 게임 스레드
// 전용이다.
namespace rocks::editor {

// object가 WorldSettings 파생(프로젝트 WorldSettings 클래스 포함) Actor면 참, 다른 Actor·Component·
// 하위 객체면 거짓이다. 오류: 형을 읽지 못하면 그 오류(빈·사라진 handle은 StaleHandle 등 —
// 부르는 쪽이 처리한다, "아님"으로 바꾸지 않는다).
//
// 사용 예:
//   auto settings = IsWorldSettingsActor(world, actor);
//   if (!settings) { return Result<void>::Failure(settings.Error()); }
//   if (settings.Value()) { /* 고르지·지우지 않는다 */ }
ROCKS_EDITORBACKEND_API Result<bool> IsWorldSettingsActor(World& world,
                                                          ObjectHandle object) noexcept;

} // namespace rocks::editor

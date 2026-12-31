#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::editor {

class EditorNotifications;
class EditorWorldSource;
class LevelViewportTracker;
class ShellTryoutState;

// source에서 고른 Actor나 컴포넌트를 복제할 수 있는지다(LevelDuplication::CanRun). 열린 World가
// 없거나 Tryout 중이면 거짓이다. 레벨 viewport, Modes 패널, 주 메뉴 Edit의 Duplicate가 함께 쓴다
// (Docs/Design/RocksStrata/61-DuplicateCommand.ko.md 61.4절).
bool CanDuplicateLevelSelection(Allocator& allocator, EditorWorldSource& source,
                                const ShellTryoutState* tryout) noexcept;

// source에서 고른 Actor나 컴포넌트를 복제하고 사본을 고른다. Actor는 tracker의 지금 viewport에서
// 보이는 두 축으로 조금 옮긴다. 복제하지 못한 것은 알림과 로그로 알린다. tracker와 notifications는
// null일 수 있다.
//
// 사용 예(viewport):
//   DuplicateLevelSelection(allocator_, *worldSource_, args_.tracker, args_.notifications);
void DuplicateLevelSelection(Allocator& allocator, EditorWorldSource& source,
                             const LevelViewportTracker* tracker,
                             EditorNotifications* notifications) noexcept;

} // namespace rocks::editor

#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {

class Text;

} // namespace rocks

namespace rocks::ui {

class CommandList;
class CommandSet;
class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationPreviewPanel;

// 편집기의 영역에서 본 보기 명령(SkeletonViewCommand)이 쓰는 첫 번호다. 번호는 사용자의 단축키
// 파일에 남는다.
inline constexpr uint64 AnimationSkeletonFirstCommand = 200;

// 세 창이 함께 쓰는 본 보기 명령이다(Docs/Design/AnimationGraph 23.8.1절). 편집기의 셋에 정의하고,
// 창의 목록에 잇고, viewport의 Show 메뉴에 "Bones" 하위 메뉴를 더한다. domain은 그 편집기의 명령 id
// 영역이고 category는 단축키 표의 묶음이다. 오류: 명령 정의의 오류.
//
// 사용 예:
//   (void)DefineAnimationSkeletonCommands(set, MyEditorCommandDomain, Text(CategoryText));
//   (void)MapAnimationSkeletonCommands(list, MyEditorCommandDomain, panel, allocator);
//   (void)AddAnimationSkeletonMenu(menu, commands, MyEditorCommandDomain, panel, allocator);
Result<void> DefineAnimationSkeletonCommands(ui::CommandSet& set, uint64 domain,
                                             const Text& category) noexcept;

// panel이 사라지거나 내용을 놓으면 명령이 꺼진다. 오류: 셋에 없는 명령 NotFound, 할당 실패.
Result<void> MapAnimationSkeletonCommands(ui::CommandList& list, uint64 domain,
                                          const WeakPtr<AnimationPreviewPanel>& panel,
                                          Allocator& allocator) noexcept;

// commands는 MapAnimationSkeletonCommands를 한 목록이다. 오류: 할당 실패.
Result<void> AddAnimationSkeletonMenu(ui::MenuBuilder& menu,
                                      const SharedPtr<ui::CommandList>& commands, uint64 domain,
                                      const WeakPtr<AnimationPreviewPanel>& panel,
                                      Allocator& allocator) noexcept;

} // namespace rocks::editor

#pragma once

#include <Base/Guid.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Menus/MenuInsert.h>
#include <Localization/Text.h>

namespace rocks::ui {

class CommandList;
class CommandSet;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationPreviewFinder;
class AnimationPreviewPanel;
class MenuOwnerToken;
class MenuRegistry;

// 편집기마다 다른 메시 묶음의 이름과 자리다.
struct AnimationPreviewMeshBarDesc {
    // 창 툴바의 메뉴 이름이다.
    StringView toolBar{};
    StringView section{};
    // 비워 두면 툴바의 끝이다.
    MenuInsert insert{};
    // "Apply to Asset" 명령의 id다. 창의 명령 셋에 있어야 한다.
    Guid applyCommand{};
};

// 창 툴바에 미리 보기의 메시 묶음을 더한다(Docs/Design/AnimationGraph 23.4절): 지금 메시의 이름이
// 적힌 콤보와 "Apply to Asset" 단추. 콤보를 열면 스켈레톤이 같은 메시만 나온다. 메시의 이름이
// 바뀌면 AnimationPreviewPanel이 툴바를 다시 짓게 한다.
//
// 사용 예(편집기의 등록과 명령):
//   constexpr AnimationPreviewMeshBarDesc MeshBar{.toolBar = MyToolBarName, ...};
//   (void)AddAnimationPreviewMeshBar(menus, owner, MeshBar, *this, allocator);
//   (void)DefineAnimationPreviewMeshCommand(set, MeshBar.applyCommand, Text(CategoryText));
//   (void)MapAnimationPreviewMeshCommand(list, MeshBar.applyCommand, panel);
//
// desc, finder, allocator는 owner보다 오래 산다. 오류: 메뉴 등록의 오류.
Result<void> AddAnimationPreviewMeshBar(MenuRegistry& menus, const MenuOwnerToken& owner,
                                        const AnimationPreviewMeshBarDesc& desc,
                                        const AnimationPreviewFinder& finder,
                                        Allocator& allocator) noexcept;

// "Apply to Asset" 명령을 셋에 정의한다. category는 단축키 표의 묶음이다. 오류: 명령 정의의 오류.
Result<void> DefineAnimationPreviewMeshCommand(ui::CommandSet& set, Guid id,
                                               const Text& category) noexcept;

// 목록에 동작을 넣는다. panel이 사라지거나 내용을 놓으면 명령이 꺼진다. 오류: 셋에 없는 명령
// NotFound, 할당 실패.
Result<void> MapAnimationPreviewMeshCommand(ui::CommandList& list, Guid id,
                                            const WeakPtr<AnimationPreviewPanel>& panel) noexcept;

} // namespace rocks::editor

#pragma once

#include <Core/Result.h>

namespace rocks::editor {

class AnimationGraphEditorRegistration;
class MenuOwnerToken;
class MenuRegistry;

// 창 툴바에 Debug Target 콤보를 더한다(Docs/Design/AnimationGraph 26.5절): 노드에 실행 상태를 보일
// 대상의 이름이 적히고, 열면 대상을 고른다. 고르면 AnimationGraphLiveControl이 툴바를 다시 짓게
// 한다. 툴바의 끝에 붙는다.
//
// 사용 예(편집기의 등록):
//   (void)AddAnimationGraphDebugTargetBar(menus, owner, *this);
//
// windows는 owner보다 오래 산다. 오류: 메뉴 등록의 오류.
Result<void>
AddAnimationGraphDebugTargetBar(MenuRegistry& menus, const MenuOwnerToken& owner,
                                const AnimationGraphEditorRegistration& windows) noexcept;

} // namespace rocks::editor

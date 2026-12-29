#pragma once

#include "AnimationPreviewKind.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

class CommandList;
class Element;
class MenuBuilder;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationPreviewControl;
class AnimationPreviewPanel;
class MenuOwnerToken;
class MenuRegistry;

// 창 툴바의 메시 묶음이 쓰는 것이다. 창이 아니면 둘 다 비어 있다.
struct AnimationPreviewWindow {
    SharedPtr<AnimationPreviewPanel> panel{};
    // 창의 명령 목록이다.
    SharedPtr<ui::CommandList> commands{};
};

// 툴바를 채울 때 그 창의 미리 보기를 찾는다. viewport 툴바의 묶음은 모든 미리 보기 창이 함께
// 쓰므로, 묶음을 채울 때 자기 편집기의 창인지 이것으로 본다. 편집기의 등록이 구현한다.
class AnimationPreviewFinder {
public:
    // 독 영역이 docks인 창이다. 이 편집기의 창이 아니거나 내용을 놓은 창이면 비어 있다.
    virtual AnimationPreviewWindow FindPreviewWindow(const ui::Element* docks) const noexcept = 0;

    // viewport의 미리 보기다. 이 편집기의 창이 아니거나 내용을 놓은 창이면 빈 참조다.
    virtual SharedPtr<AnimationPreviewControl>
    FindPreview(const ui::Element* viewport) const noexcept = 0;

protected:
    ~AnimationPreviewFinder() noexcept = default;
};

// 재생 줄의 빠르기 콤보가 여는 메뉴다(Docs/Design/AnimationGraph 23.6절 — UE Playback 메뉴): 빠르기
// 여덟과 Custom, 그 아래의 Custom Speed 칸. commands는 MapAnimationPreviewCommands를 한 목록이고
// 메뉴보다 오래 산다. 오류: 칸 만들기의 오류.
Result<void> FillAnimationPlaybackMenu(ui::MenuBuilder& menu, const ui::CommandList& commands,
                                       uint64 domain,
                                       const WeakPtr<AnimationPreviewControl>& control,
                                       const SharedPtr<ui::TextShaper>& shaper,
                                       Allocator& allocator) noexcept;

// viewport의 Show 메뉴에 "Animation" 하위 메뉴를 더한다: Root Motion과 메시의 후처리 그래프.
// kind가 Timeline이면 Root Motion에 "Loop and Reset"도 있다.
// EditorPreviewViewport::SetShowMenu의 함수에서 부른다.
//
// 사용 예:
//   viewport.SetShowMenu(ui::MenuFill::CreateLambda([commands](ui::MenuBuilder& menu) noexcept {
//       AddAnimationShowMenu(menu, commands, MyEditorCommandDomain, Kind);
//       return Result<void>::Success();
//   }));
void AddAnimationShowMenu(ui::MenuBuilder& menu, const SharedPtr<ui::CommandList>& commands,
                          uint64 domain, AnimationPreviewKind kind) noexcept;

// viewport 툴바의 View 묶음 뒤에 LOD 콤보를 더한다. section은 편집기마다 다른 묶음 이름이다.
// finder는 owner보다 오래 산다. LOD가 다른 곳에서 바뀌면 EditorPreviewViewport::RefreshToolBar를
// 부른다. 오류: 메뉴 등록의 오류.
Result<void> RegisterAnimationPreviewLod(MenuRegistry& menus, const MenuOwnerToken& owner,
                                         StringView section,
                                         const AnimationPreviewFinder& finder) noexcept;

} // namespace rocks::editor

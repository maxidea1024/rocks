#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks::ui {

class BindingManager;
class CommandList;
class CommandSet;
class DockManager;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationGraphApplying;
class AnimationGraphLiveControl;
class AnimationGraphNodeActions;
class AnimationGraphPreview;
class GraphFindResults;
class MenuOwnerToken;
class MenuRegistry;
struct GraphActiveCanvas;

// 애니메이션 그래프 창의 명령 목록을 만들 재료다.
struct AnimationGraphCommandArgs {
    // Strata.AnimationGraphEditor 셋이다. 목록이 함께 쥔다.
    SharedPtr<ui::CommandSet> set{};
    const ui::BindingManager* bindings = nullptr;
    // Home과 연결선 모양은 부를 때의 활성 캔버스에 한다.
    SharedPtr<GraphActiveCanvas> active{};
    WeakPtr<ui::DockManager> docks{};
    WeakPtr<GraphFindResults> find{};
    WeakPtr<AnimationGraphApplying> applying{};
    WeakPtr<AnimationGraphNodeActions> actions{};
    WeakPtr<AnimationGraphPreview> preview{};
    WeakPtr<AnimationGraphLiveControl> live{};
    // Home이 찾는 노드 종류다(복사한다).
    Span<const Name> homeTypes{};
};

// set에 이 편집기의 명령을 정의한다. 오류: 명령 정의의 오류.
Result<void> DefineAnimationGraphCommands(ui::CommandSet& set, Allocator& allocator) noexcept;

// 툴바의 묶음과 연결선 하위 메뉴를 등록한다(Docs/Design/AnimationGraph 21.3절). 툴바 자체는 창
// host가 등록한다. 오류: 메뉴 등록의 오류.
Result<void> AddAnimationGraphToolBar(MenuRegistry& menus, const MenuOwnerToken& owner) noexcept;

// 창 하나의 명령 목록을 만든다: Compile, Find, Home, 연결선 모양, 노드 메뉴의 명령, 미리 보기의
// 재생과 메시 적기. 목록은 창보다 오래 살 수 있으므로(host 메뉴 문맥이 쥔다) 창의 부품을 약하게
// 잡는다. 캔버스에 열린 그래프가 있는 동안만 켜진다(미리 보기의 것은 장면이 있는 동안). Compile은
// 끄는 중이거나 물음이 떠 있으면 꺼진다.
//
// 사용 예:
//   auto list = MakeAnimationGraphCommandList(allocator, {.set = set, .bindings = editor.bindings,
//                                                         .active = active, .docks = docks,
//                                                         .find = find, .applying = applying,
//                                                         .actions = actions, .preview = preview,
//                                                         .homeTypes = homeTypes});
//
// 오류: set, bindings, active, homeTypes가 없음 InvalidArgument, 셋에 없는 명령 NotFound, 할당
// 실패.
Result<SharedPtr<ui::CommandList>>
MakeAnimationGraphCommandList(Allocator& allocator, const AnimationGraphCommandArgs& args) noexcept;

} // namespace rocks::editor

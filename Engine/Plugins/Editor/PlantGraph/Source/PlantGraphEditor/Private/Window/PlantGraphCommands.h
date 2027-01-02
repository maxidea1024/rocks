#pragma once

#include "../Preview/PlantPreviewValue.h"
#include "../Preview/PlantPreviewView.h"
#include "../Preview/PlantValueDisplay.h"

#include <Core/Delegate.h>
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

class GraphCanvas;
class GraphFindResults;
class MenuOwnerToken;
class MenuRegistry;

} // namespace rocks::editor

namespace rocks::plant {

// 창 명령 목록의 재료다. 대리자들은 isOpen이 참인 동안만 부른다.
//
// 인스턴스 편집기에는 canvas, docks, find, toggleLock, isLocked가 없고, 그래프 편집기에는
// openGraph, canOpenGraph가 없다.
struct PlantGraphCommandArgs {
    // Strata.PlantGraphEditor 셋이다. 목록이 공유 소유로 쥔다.
    SharedPtr<ui::CommandSet> set;
    const ui::BindingManager* bindings = nullptr;
    WeakPtr<editor::GraphCanvas> canvas{};
    WeakPtr<ui::DockManager> docks{};
    WeakPtr<editor::GraphFindResults> find{};
    // Home이 찾는 노드 종류다.
    Name exportType{};
    // 창이 살아 있는지다. 명령 목록은 창보다 오래 살 수 있다.
    Delegate<bool()> isOpen{};
    Delegate<void()> regenerate{};
    Delegate<void()> stop{};
    Delegate<bool()> canStop{};
    Delegate<void()> toggleLock{};
    Delegate<bool()> isLocked{};
    Delegate<PlantPreviewView()> view{};
    Delegate<void(PlantPreviewView)> setView{};
    Delegate<PlantPreviewValue()> value{};
    Delegate<void(PlantPreviewValue)> setValue{};
    Delegate<PlantValueDisplay()> display{};
    Delegate<void(const PlantValueDisplay&)> setDisplay{};
    // 칠할 값이 있는지와, 눈의 방향이 있는지다.
    Delegate<bool()> hasValue{};
    Delegate<bool()> hasDirections{};
    Delegate<void()> exportPlants{};
    Delegate<bool()> canExport{};
    Delegate<void()> openGraph{};
    Delegate<bool()> canOpenGraph{};
};

class PlantPreview;

// 미리보기를 읽고 바꾸는 대리자를 채운다. preview는 args.isOpen이 거짓이 될 때까지 산다.
void BindPlantPreview(PlantGraphCommandArgs& args, PlantPreview& preview) noexcept;

// 식물 그래프 편집기의 명령을 set에 더한다(Docs/Design/Foliage 21.3절). 오류: 할당 실패.
Result<void> DefinePlantGraphCommands(ui::CommandSet& set) noexcept;

// 툴바와 그 메뉴를 등록한다. owner가 놓이면 함께 풀린다. 오류: 메뉴 등록의 오류.
Result<void> RegisterPlantGraphToolBar(editor::MenuRegistry& menus,
                                       const editor::MenuOwnerToken& owner) noexcept;

// 인스턴스 편집기의 툴바다. Show 메뉴는 그래프 편집기의 것을 쓰므로 그다음에 부른다.
Result<void> RegisterPlantInstanceToolBar(editor::MenuRegistry& menus,
                                          const editor::MenuOwnerToken& owner) noexcept;

// 창 명령 목록을 만든다. 목록은 창보다 오래 살 수 있으므로(host 메뉴 문맥이 쥔다) 창이 그래프를
// 놓은 뒤에는 모두 꺼진다.
//
// 오류: 재료가 모자람 InvalidArgument, 셋에 없는 명령 NotFound, 할당 실패.
Result<SharedPtr<ui::CommandList>> MakePlantGraphCommandList(Allocator& allocator,
                                                             PlantGraphCommandArgs&& args) noexcept;

} // namespace rocks::plant

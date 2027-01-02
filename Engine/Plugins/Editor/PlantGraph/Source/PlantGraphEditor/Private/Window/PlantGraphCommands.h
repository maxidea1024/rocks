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

// 창 명령 목록의 재료다. 대리자들은 캔버스에 열린 그래프가 있는 동안만 부른다.
struct PlantGraphCommandArgs {
    // Strata.PlantGraphEditor 셋이다. 목록이 공유 소유로 쥔다.
    SharedPtr<ui::CommandSet> set;
    const ui::BindingManager* bindings = nullptr;
    WeakPtr<editor::GraphCanvas> canvas{};
    WeakPtr<ui::DockManager> docks{};
    WeakPtr<editor::GraphFindResults> find{};
    // Home이 찾는 노드 종류다.
    Name exportType{};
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
};

// 식물 그래프 편집기의 명령을 set에 더한다(Docs/Design/Foliage 21.3절). 오류: 할당 실패.
Result<void> DefinePlantGraphCommands(ui::CommandSet& set) noexcept;

// 툴바와 그 메뉴를 등록한다. owner가 놓이면 함께 풀린다. 오류: 메뉴 등록의 오류.
Result<void> RegisterPlantGraphToolBar(editor::MenuRegistry& menus,
                                       const editor::MenuOwnerToken& owner) noexcept;

// 창 명령 목록을 만든다. 목록은 창보다 오래 살 수 있으므로(host 메뉴 문맥이 쥔다) 창이 그래프를
// 놓은 뒤에는 모두 꺼진다.
//
// 오류: 재료가 모자람 InvalidArgument, 셋에 없는 명령 NotFound, 할당 실패.
Result<SharedPtr<ui::CommandList>> MakePlantGraphCommandList(Allocator& allocator,
                                                             PlantGraphCommandArgs&& args) noexcept;

} // namespace rocks::plant

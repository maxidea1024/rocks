#pragma once

#include "../GalleryGrid.h"

#include <Core/Memory/UniquePtr.h>
#include <ToolElements/Colors/ColorPickerButton.h>
#include <ToolElements/Controls/CommandBindingTable.h>
#include <ToolElements/Inputs/TransformInputBox.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <UiFramework/Controls/RotatorInputBox.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/SizeBox.h>

// 에디터 부품 탭이다(Docs/Design/UiToolkit 16.7·32.5·34.8절 — Rocks 추가). UW4d1 행: Toolbar(Normal
// — Save·Undo·Redo 명령, Grid 체크 명령, Play 토글, Options 콤보, 검색 위젯 칸), Slim Toolbar(같은
// 블록), Narrow Toolbar(폭 NarrowToolBarWidth — 넘침 버튼과 메뉴). UW4d2 행: Rotator Input(°·축
// 색), Transform Input(배율 잠금·되돌리기·Copy/Paste), Color Property(색 막대 + 피커), Command
// Bindings(툴바 명령 표 — 아래 상태 글자에 마지막 실행 명령과 실행 횟수). 메뉴 막대 견본은 창 위 주
// 메뉴 막대다.
namespace rocks::ui::gallery {

// 좁은 툴바 폭이다(넘침 견본 — 32.5절).
inline constexpr float NarrowToolBarWidth = 160.0f;
// 명령 표 견본 크기다(갤러리 행 칸 폭 안 — 이름 칸 최소를 UE 500에서 줄인다, 34.7절).
inline constexpr Vec2 BindingTableSampleSize{860.0f, 220.0f};
inline constexpr float BindingTableSampleNameWidth = 380.0f;

// 툴바 견본의 명령·상태다(툴바가 빌린다 — 페이지가 툴바보다 오래 산다). self-test가 센다.
struct EditorPartsData {
    explicit EditorPartsData(Allocator& owner) noexcept
        : allocator(owner), definitions(owner), bindings(owner) {
    }

    Allocator& allocator;
    CommandSet definitions;
    BindingManager bindings;
    SharedPtr<CommandList> commands;
    // 명령 표 아래 상태 글자다(마지막 실행 명령·실행 횟수).
    SharedPtr<TextLabel> status;
    SharedPtr<TextShaper> shaper;
    int executions = 0;
    int saves = 0;
    int undos = 0;
    int redos = 0;
    int options = 0;
    bool canSave = true;
    bool grid = false;
    bool playing = false;
};

struct EditorPartsPage {
    // 툴바가 빌린 명령·상태다 — 맨 앞에 두어 툴바(root 이하)보다 나중에 풀린다.
    UniquePtr<EditorPartsData> data;
    SharedPtr<Element> root;
    UniquePtr<GalleryGrid> grid;
    SharedPtr<ToolBar> toolbar;
    SharedPtr<ToolBar> slim;
    SharedPtr<ToolBar> narrow;
    // 좁은 툴바를 담은 폭 상자다(self-test가 넓혀 넘침이 사라지는지 본다).
    SharedPtr<SizeBox> narrowBox;
    SharedPtr<RotatorInputBox> rotator;
    SharedPtr<TransformInputBox> transform;
    SharedPtr<ColorPickerButton> color;
    SharedPtr<CommandBindingTable> bindingTable;
};

// 견본 명령 id다(self-test가 실행한다).
inline constexpr Guid EditorPartsSaveId{0x45505452ull, 1};
inline constexpr Guid EditorPartsUndoId{0x45505452ull, 2};
inline constexpr Guid EditorPartsRedoId{0x45505452ull, 3};
inline constexpr Guid EditorPartsGridId{0x45505452ull, 4};

Result<EditorPartsPage> BuildEditorPartsPage(GalleryContext& context) noexcept;

} // namespace rocks::ui::gallery

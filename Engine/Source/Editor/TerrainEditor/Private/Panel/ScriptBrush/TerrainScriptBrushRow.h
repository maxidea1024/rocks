#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Layers/TerrainLayerRowFrame.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Brushes/TerrainBrushTarget.h>

namespace rocks {

class TerrainScriptBrushCommands;
class TerrainScriptBrushListView;
struct TerrainScriptBrushEntry;

namespace ui {

class Button;
class HorizontalStack;
class TextLabel;

} // namespace ui

// 스크립트 brush 목록의 줄 하나다(Docs/Design/Terrain 18.10.2절). 누르면 Script Brush 도구가 되고
// 그 brush만 선택된다. 오른쪽을 누르면 메뉴가 열리고, 끌면 차례나 edit layer가 바뀐다. 단추를 누른
// 것은 줄을 고르지 않는다.
//
// 사용 예:
//   auto row = SharedPtr<TerrainScriptBrushRow>::TryMake(allocator, allocator, view, commands,
//                                                        entry.brush);
//   if (row && row.Value()->Initialize()) {
//       (void)row.Value()->Sync(entry);
//   }
//
// 수명: view가 줄을 갖는다. UI 스레드 전용이다.
class TerrainScriptBrushRow final : public TerrainLayerRowFrame {
    ROCKS_UI_ELEMENT(TerrainScriptBrushRow, TerrainLayerRowFrame)

public:
    TerrainScriptBrushRow(Allocator& allocator, TerrainScriptBrushListView& view,
                          SharedPtr<TerrainScriptBrushCommands> commands,
                          ObjectHandle brush) noexcept;
    ~TerrainScriptBrushRow() noexcept override;

    // 칸을 만든다. 한 번만 부른다. 오류: 칸을 만드는 오류. 실패한 줄은 버린다.
    Result<void> Initialize() noexcept;
    // brush의 지금 값에 맞춘다.
    Result<void> Sync(const TerrainScriptBrushEntry& entry) noexcept;

    ObjectHandle Brush() const noexcept {
        return brush_;
    }

    // 줄의 칸이다. Initialize 뒤에 있다.
    const SharedPtr<ui::Button>& EyeButton() const noexcept {
        return eye_;
    }
    const SharedPtr<ui::TextLabel>& NameLabel() const noexcept {
        return name_;
    }
    // 상태의 그림이다. 알릴 상태가 없으면 자리도 없다.
    const SharedPtr<ui::Frame>& StateIcon() const noexcept {
        return state_;
    }
    const SharedPtr<ui::Button>& AffectsButton(TerrainBrushTarget target) const noexcept {
        return affects_[static_cast<usize>(target)];
    }

private:
    static constexpr usize TargetCount = 3;

    void OnRowClicked() noexcept override;
    void OnRowMenu(const ui::PointerEvent& event) noexcept override;
    bool CanDragRow() const noexcept override;
    SharedPtr<editor::EditorDragOperation> BeginRowDrag() noexcept override;
    DropPlace FindDropPlace(const ui::DragOperation& drag) const noexcept override;
    void DropRow(const ui::DragOperation& drag) noexcept override;

    Result<void> MakeStartCells(ui::HorizontalStack& cells) noexcept;
    Result<void> MakeNameCell(ui::HorizontalStack& cells) noexcept;
    Result<void> MakeAffectsButtons(ui::HorizontalStack& cells) noexcept;
    Result<void> SyncState(const TerrainScriptBrushEntry& entry) noexcept;

    Allocator& allocator_;
    TerrainScriptBrushListView& view_;
    SharedPtr<TerrainScriptBrushCommands> commands_;
    ObjectHandle brush_;
    SharedPtr<ui::Button> eye_;
    SharedPtr<ui::TextLabel> name_;
    SharedPtr<ui::Frame> state_;
    SharedPtr<ui::Button> affects_[TargetCount];
    Text stateTip_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

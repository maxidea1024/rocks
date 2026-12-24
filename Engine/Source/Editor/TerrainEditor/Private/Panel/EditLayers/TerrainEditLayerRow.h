#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditLayers/TerrainEditLayerAction.h"
#include "../Layers/TerrainLayerRowFrame.h"

#include <Base/Guid.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>

namespace rocks {

class TerrainEditLayerCommands;
class TerrainEditLayerListView;
struct TerrainEditLayerEntry;

namespace ui {

class Button;
class HorizontalStack;
class InlineEditableText;
class NumericEntryBox;

} // namespace ui

// Edit Layers의 줄 하나다(Docs/Design/Terrain 8.11.3절 — UE
// FLandscapeEditorCustomNodeBuilder_EditLayersStack::GenerateRow). 누르면 도구가 고칠 layer가 되고,
// 오른쪽을 누르면 메뉴가 열리고, 끌면 layer의 차례가 바뀐다. 단추와 칸을 누른 것은 줄을 고르지
// 않는다.
//
// 사용 예:
//   auto row = SharedPtr<TerrainEditLayerRow>::TryMake(allocator, allocator, view, commands,
//                                                      entry.layer);
//   if (row && row.Value()->Initialize(entry)) {
//       (void)row.Value()->Sync(entry);
//   }
//
// 수명: view가 줄을 갖는다. UI 스레드 전용이다.
class TerrainEditLayerRow final : public TerrainLayerRowFrame {
    ROCKS_UI_ELEMENT(TerrainEditLayerRow, TerrainLayerRowFrame)

public:
    TerrainEditLayerRow(Allocator& allocator, TerrainEditLayerListView& view,
                        SharedPtr<TerrainEditLayerCommands> commands, const Guid& layer) noexcept;
    ~TerrainEditLayerRow() noexcept override;

    // 칸을 만든다. 한 번만 부른다. 오류: 칸을 만드는 오류. 실패한 줄은 버린다.
    Result<void> Initialize(const TerrainEditLayerEntry& entry) noexcept;
    // layer의 지금 값에 맞춘다. 고치는 중인 이름과 끄는 중인 알파는 덮지 않는다.
    Result<void> Sync(const TerrainEditLayerEntry& entry) noexcept;
    // 이름을 고치기 시작한다. 고칠 수 없는 layer면 아무 일도 없다.
    void BeginRename() noexcept;

    const Guid& Layer() const noexcept {
        return layer_;
    }

    // 줄의 칸이다. Initialize 뒤에 있다.
    const SharedPtr<ui::Button>& LockButton() const noexcept {
        return lock_;
    }
    const SharedPtr<ui::Button>& EyeButton() const noexcept {
        return eye_;
    }
    const SharedPtr<ui::InlineEditableText>& NameText() const noexcept {
        return name_;
    }
    // "Alpha"와 숫자 칸을 담은 칸이다. 알파가 없는 대상이면 자리만 있다.
    const SharedPtr<ui::HorizontalStack>& AlphaCell() const noexcept {
        return alphaCell_;
    }
    const SharedPtr<ui::NumericEntryBox>& AlphaBox() const noexcept {
        return alpha_;
    }
    const SharedPtr<ui::Button>& InspectButton() const noexcept {
        return inspect_;
    }
    const SharedPtr<ui::Button>& DeleteButton() const noexcept {
        return delete_;
    }

private:
    void OnRowClicked() noexcept override;
    void OnRowDoubleClicked() noexcept override;
    void OnRowMenu(const ui::PointerEvent& event) noexcept override;
    bool CanDragRow() const noexcept override;
    SharedPtr<editor::EditorDragOperation> BeginRowDrag() noexcept override;
    DropPlace FindDropPlace(const ui::DragOperation& drag) const noexcept override;
    void DropRow(const ui::DragOperation& drag) noexcept override;

    // 칸을 만든다(TerrainEditLayerRowCells.cpp).
    Result<void> MakeKindCells(ui::HorizontalStack& cells,
                               const TerrainEditLayerEntry& entry) noexcept;
    Result<void> MakeStateButtons(ui::HorizontalStack& cells) noexcept;
    Result<void> MakeNameCell(ui::HorizontalStack& cells) noexcept;
    Result<void> MakeAlphaCell(ui::HorizontalStack& cells) noexcept;
    void HookAlpha() noexcept;
    Result<void> MakeEndButtons(ui::HorizontalStack& cells) noexcept;

    // 이름을 고칠 수 있는지와 그 툴팁이다.
    Result<void> SyncNameState() noexcept;
    Result<void> SyncAlpha(const TerrainEditLayerEntry& entry) noexcept;

    Allocator& allocator_;
    TerrainEditLayerListView& view_;
    SharedPtr<TerrainEditLayerCommands> commands_;
    Guid layer_;
    SharedPtr<ui::Button> lock_;
    SharedPtr<ui::Button> eye_;
    SharedPtr<ui::InlineEditableText> name_;
    SharedPtr<ui::HorizontalStack> alphaCell_;
    SharedPtr<ui::NumericEntryBox> alpha_;
    SharedPtr<ui::Button> inspect_;
    SharedPtr<ui::Button> delete_;
    Text eyeTip_;
    Text alphaTip_;
    Text alphaBoxTip_;
    Text nameTip_;
    Text deleteTip_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

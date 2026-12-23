#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainLayerTarget.h"

#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Input/InputTypes.h>
#include <UiCore/ElementAttribute.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks {

class TerrainLayerCommands;
class TerrainLayerListView;
class TerrainLayerThumbnail;
struct TerrainLayerEntry;

namespace editor {

class InspectorAssetEntryBox;

} // namespace editor

namespace ui {

class Button;
class CheckBox;
class HorizontalStack;
class InlineEditableText;
class SegmentedControl;
class TextLabel;
class VerticalStack;

} // namespace ui

// Target Layers의 줄 하나다(Docs/Design/Terrain 8.10.5절 — UE
// FLandscapeEditorCustomNodeBuilder_TargetLayers::GenerateRow). 누르면 칠할 layer가 되고, 오른쪽을
// 누르면 메뉴가 열리고, 끌면 보이는 차례가 바뀐다. 단추와 칸을 누른 것은 그것이 처리하므로 줄을
// 고르지 않는다. 높이와 구멍의 줄은 그림과 이름뿐이다.
//
// 사용 예:
//   auto row = SharedPtr<TerrainLayerRow>::TryMake(allocator, allocator, view, commands,
//                                                  TerrainLayerTarget::Weight, entry.layer);
//   if (row && row.Value()->Initialize()) {
//       (void)row.Value()->Sync(entry);
//   }
//
// 수명: view가 줄을 갖는다. UI 스레드 전용이다.
class TerrainLayerRow final : public ui::Frame {
    ROCKS_UI_ELEMENT(TerrainLayerRow, ui::Frame)

public:
    // layer는 target이 Weight일 때의 이름이다. 나머지는 빈 이름이다.
    TerrainLayerRow(Allocator& allocator, TerrainLayerListView& view,
                    SharedPtr<TerrainLayerCommands> commands, TerrainLayerTarget target,
                    Name layer) noexcept;
    ~TerrainLayerRow() noexcept override;

    // 칸을 만든다. 한 번만 부른다. 오류: 칸을 만드는 오류. 실패한 줄은 버린다.
    Result<void> Initialize() noexcept;
    // 칠 layer의 지금 값에 맞춘다. 고치는 중인 이름은 덮지 않는다.
    Result<void> Sync(const TerrainLayerEntry& entry) noexcept;
    // 이름을 고치기 시작한다. 칠 layer의 줄이 아니면 아무 일도 없다.
    void BeginRename() noexcept;

    TerrainLayerTarget Target() const noexcept {
        return target_;
    }
    Name Layer() const noexcept {
        return layer_;
    }
    // 놓으면 들어갈 자리다. 참이면 이 줄의 아래, 거짓이면 위다. 끄는 줄이 없으면 비어 있다.
    const Optional<bool>& DropsBelow() const noexcept {
        return dropsBelow_;
    }

    // 줄의 칸이다. 높이와 구멍의 줄에서는 그림 말고 모두 null이다.
    const SharedPtr<TerrainLayerThumbnail>& Thumbnail() const noexcept {
        return thumbnail_;
    }
    const SharedPtr<ui::InlineEditableText>& NameText() const noexcept {
        return name_;
    }
    const SharedPtr<ui::TextLabel>& BlendLabel() const noexcept {
        return blend_;
    }
    const SharedPtr<editor::InspectorAssetEntryBox>& AssetBox() const noexcept {
        return asset_;
    }
    const SharedPtr<ui::Button>& CreateButton() const noexcept {
        return create_;
    }
    const SharedPtr<ui::Button>& RemoveButton() const noexcept {
        return remove_;
    }
    const SharedPtr<ui::CheckBox>& SubtractiveBox() const noexcept {
        return subtractive_;
    }
    const SharedPtr<ui::SegmentedControl>& ChannelSwitch() const noexcept {
        return channels_;
    }

    ui::AccessibleRole GetAccessibleRole() const noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    Result<void> OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(ui::PointerSource source, uint32 userId,
                              uint32 pointerId) noexcept override;
    ui::PointerReply OnDragDetected(const ui::PointerEvent& event) noexcept override;
    ui::DragOverReply OnDragOver(const ui::DragEvent& event) noexcept override;
    void OnDragLeave(const ui::DragEvent& event) noexcept override;
    bool OnDrop(const ui::DragEvent& event) noexcept override;

private:
    // 칸을 만든다(TerrainLayerRowCells.cpp).
    Result<void> MakeParts() noexcept;
    Result<void> MakeTargetLabel(ui::HorizontalStack& cells) noexcept;
    Result<void> MakeWeightCells(ui::HorizontalStack& cells) noexcept;
    Result<void> MakeNameLine(ui::VerticalStack& lines) noexcept;
    Result<void> MakeAssetLine(ui::VerticalStack& lines) noexcept;
    Result<void> MakeSubtractiveLine(ui::VerticalStack& lines) noexcept;
    Result<void> MakeChannelLine(ui::VerticalStack& lines) noexcept;

    bool IsWeight() const noexcept {
        return target_ == TerrainLayerTarget::Weight;
    }
    void SetDropsBelow(const Optional<bool>& below) noexcept;

    Allocator& allocator_;
    TerrainLayerListView& view_;
    SharedPtr<TerrainLayerCommands> commands_;
    TerrainLayerTarget target_;
    Name layer_;
    SharedPtr<TerrainLayerThumbnail> thumbnail_;
    SharedPtr<ui::InlineEditableText> name_;
    SharedPtr<ui::TextLabel> blend_;
    SharedPtr<editor::InspectorAssetEntryBox> asset_;
    SharedPtr<ui::Button> create_;
    SharedPtr<ui::Button> remove_;
    SharedPtr<ui::CheckBox> subtractive_;
    SharedPtr<ui::SegmentedControl> channels_;
    ui::ElementAttribute<bool, ui::InvalidateReason::Paint> isSelected_;
    // 이 줄에서 누른 단추다.
    Optional<input::MouseButton> pressed_;
    Optional<bool> dropsBelow_;
    uint32 hoverCount_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

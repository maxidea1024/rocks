#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Input/InputTypes.h>
#include <UiCore/ElementAttribute.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks {

namespace editor {

class EditorDragOperation;

} // namespace editor

namespace ui {

class DragOperation;

} // namespace ui

// 지형 패널의 목록에 있는 줄 하나의 바탕이다(Docs/Design/Terrain 8.10.5절, 8.11.3절). 고른 표시와
// 올린 표시, 놓을 자리의 선, 누름과 끌기를 맡는다. 줄의 칸과 하는 일은 파생 클래스가 정한다.
//
// - 왼쪽을 누르고 줄 안에서 떼면 OnRowClicked, 오른쪽이면 OnRowMenu다. 칸을 누른 것은 그 칸이
//   처리하므로 오지 않는다. 왼쪽으로 두 번 누르면 두 번째에 OnRowClicked 뒤로 OnRowDoubleClicked도
//   온다.
// - 끌기는 CanDragRow가 참인 줄에서만 시작한다.
//
// 사용 예:
//   class MyRow final : public TerrainLayerRowFrame {
//       void OnRowClicked() noexcept override { commands_->Select(layer_); }
//       ...
//   };
//
// UI 스레드 전용이다.
class TerrainLayerRowFrame : public ui::Frame {
    ROCKS_UI_ELEMENT(TerrainLayerRowFrame, ui::Frame)

public:
    ~TerrainLayerRowFrame() noexcept override;

    // 놓으면 들어갈 자리다. 참이면 이 줄의 아래, 거짓이면 위다. 끄는 줄이 없으면 비어 있다.
    const Optional<bool>& DropsBelow() const noexcept {
        return dropsBelow_;
    }

    // 놓으면 이 줄 안에 들어가는지다. 끄는 것이 없으면 거짓이다.
    bool DropsInto() const noexcept {
        return dropsInto_;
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

protected:
    // 끌어온 것을 이 줄에 놓을 때의 자리다.
    struct DropPlace {
        // 거짓이면 받지 않는다.
        bool isAccepted = false;
        // DropsBelow가 된다. 받지만 바뀌는 것이 없으면 비어 있다.
        Optional<bool> isBelow;
        // 줄의 위나 아래가 아니라 줄이 나타내는 것 안에 넣는지다. 줄 전체를 표시한다.
        bool isInto = false;
    };

    explicit TerrainLayerRowFrame(Allocator& allocator) noexcept;

    // 그릴 때마다 고른 줄인지 물을 함수다. 없으면 고른 표시가 없다.
    void BindSelected(Delegate<bool()>&& isSelected) noexcept;

private:
    virtual void OnRowClicked() noexcept = 0;
    // 줄이 하는 일이 없으면 그대로 둔다.
    virtual void OnRowDoubleClicked() noexcept {
    }
    virtual void OnRowMenu(const ui::PointerEvent& event) noexcept = 0;
    virtual bool CanDragRow() const noexcept = 0;
    // 이 줄을 끄는 연산이다. 만들지 못하면 null이고 끌기가 시작되지 않는다.
    virtual SharedPtr<editor::EditorDragOperation> BeginRowDrag() noexcept = 0;
    virtual DropPlace FindDropPlace(const ui::DragOperation& drag) const noexcept = 0;
    // FindDropPlace가 받는다고 한 것을 놓았다.
    virtual void DropRow(const ui::DragOperation& drag) noexcept = 0;

    void ShowDropPlace(const DropPlace& place) noexcept;

    ui::ElementAttribute<bool, ui::InvalidateReason::Paint> isSelected_;
    // 이 줄에서 누른 단추다.
    Optional<input::MouseButton> pressed_;
    // 그 누름이 두 번 누르기의 두 번째인지다.
    bool isSecondPress_ = false;
    Optional<bool> dropsBelow_;
    bool dropsInto_ = false;
    // 위에 있는 끌기를 받겠다고 했는지다.
    bool acceptsDrag_ = false;
    uint32 hoverCount_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

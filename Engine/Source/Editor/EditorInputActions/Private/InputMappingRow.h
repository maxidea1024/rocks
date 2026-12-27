#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "InputMappingRowPlace.h"

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>
#include <UiFramework/Layout/StackPanel.h>

namespace rocks::ui {

class Button;
class Frame;

} // namespace rocks::ui

namespace rocks::editor {

// 줄의 재료다.
struct InputMappingRowArgs {
    // 줄이 든 화면을 가리는 값이다(InputMappingDragOperation::Owner).
    const void* owner = nullptr;
    InputMappingRowPlace place{};
    // 끄는 동안 커서 옆에 보일 이름이다. 끌기 시작할 때 묻는다.
    Delegate<Text()> label{};
    bool isReadOnly = false;
    // 손잡이와 단추 사이를 채우는 칸이다(액션 고르기나 키). 필수다.
    SharedPtr<ui::Element> content{};
    // 비면 더하기 단추가 없다.
    Delegate<void()> add{};
    Text addToolTip{};
    Delegate<void()> remove{};
    Text removeToolTip{};
    // moved 줄을 이 줄의 side로 옮긴다.
    Delegate<void(const InputMappingRowPlace& moved, InputDropSide side)> drop{};
};

// 매핑 화면의 액션 머리와 매핑의 줄이다(Docs/Design/InputActions 9.4절 — UE 묶음의 HeaderRow와
// DragDropHandler): 끌기 손잡이, 칸, 더하기, 지우기. 손잡이를 끌어 형제 줄에 놓으면 그 위나 아래로
// 옮긴다. 옮길 수 있는 자리에는 선이 보인다. 읽기 전용이면 손잡이와 단추가 꺼진다.
//
// 값은 만들 때의 것이다. 바뀌면 줄을 다시 만든다. UI 스레드 전용이다.
//
// 사용 예(묶음의 makeWholeRow):
//   auto row = InputMappingRow::Make(allocator, rowUi,
//                                    {.owner = this, .place = place, .label = name.Clone(),
//                                     .content = box, .remove = ..., .removeToolTip = ...});
class InputMappingRow final : public ui::StackPanel {
    ROCKS_UI_ELEMENT(InputMappingRow, ui::StackPanel)

public:
    explicit InputMappingRow(Allocator& allocator) noexcept;
    ~InputMappingRow() noexcept override;

    // 오류: ui.shaper나 content가 없음 InvalidArgument, 할당·부품 만들기 실패.
    static Result<SharedPtr<InputMappingRow>> Make(Allocator& allocator, const InspectorRowUi& ui,
                                                   InputMappingRowArgs&& args) noexcept;

    const InputMappingRowPlace& Place() const noexcept {
        return args_.place;
    }

    // 부품이다(시험·self-test). 더하기 단추가 없으면 null이다.
    const SharedPtr<ui::Frame>& Handle() const noexcept {
        return handle_;
    }

    const SharedPtr<ui::Button>& AddButton() const noexcept {
        return add_;
    }

    const SharedPtr<ui::Button>& RemoveButton() const noexcept {
        return remove_;
    }

    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    ui::PointerReply OnDragDetected(const ui::PointerEvent& event) noexcept override;
    ui::DragOverReply OnDragOver(const ui::DragEvent& event) noexcept override;
    void OnDragLeave(const ui::DragEvent& event) noexcept override;
    bool OnDrop(const ui::DragEvent& event) noexcept override;
    Result<void> OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept override;

private:
    Result<void> Build() noexcept;
    Result<void> AddHandle() noexcept;
    Result<void> AddButtons() noexcept;
    // event가 끄는 줄을 놓을 자리다. 받을 수 없으면 빈 값이다.
    Optional<InputDropSide> SideAt(const ui::DragEvent& event) const noexcept;
    void SetSide(Optional<InputDropSide> side) noexcept;

    Allocator& allocator_;
    InputMappingRowArgs args_{};
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::Frame> handle_;
    SharedPtr<ui::Button> add_;
    SharedPtr<ui::Button> remove_;
    Optional<InputDropSide> side_{};
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

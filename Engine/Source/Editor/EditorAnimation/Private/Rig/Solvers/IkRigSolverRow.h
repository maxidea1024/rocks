#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <UiCore/DragEvent.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class Button;
class CheckBox;
class StackPanel;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

class IkRigSolverStack;

// IkRigSolverStack의 행이다(Docs/Design/IkRig 6.10절): 끄는 손잡이, 켜기 체크, 이름, 잘못의 글,
// 지우기 단추. 목록이 행을 다시 쓰므로 Bind가 솔버를 바꾼다. UI 스레드 전용이다.
class IkRigSolverRow final : public ui::Element {
    ROCKS_UI_ELEMENT(IkRigSolverRow, ui::Element)

public:
    // stack은 이 행보다 오래 산다.
    IkRigSolverRow(Allocator& allocator, IkRigSolverStack& stack) noexcept;
    ~IkRigSolverRow() noexcept override;

    // 오류: 두 번 AlreadyExists, 할당과 글자의 오류.
    Result<void> Initialize() noexcept;
    // item의 솔버를 보인다. 오류: Initialize 전이거나 목록에 없는 키 NotReady, 글자의 오류.
    Result<void> Bind(ui::TableItem item) noexcept;

    const ui::TableItem& Item() const noexcept {
        return item_;
    }

    ObjectHandle Solver() const noexcept {
        return solver_;
    }

    // 놓을 자리의 선이다. 참이면 행의 아래다.
    const Optional<bool>& DropLine() const noexcept {
        return dropBelow_;
    }

    ui::CheckBox* EnabledBox() const noexcept;
    ui::TextLabel* TitleLabel() const noexcept;
    ui::TextLabel* ProblemLabel() const noexcept;
    ui::Button* RemoveButton() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept override;
    ui::DragOverReply OnDragOver(const ui::DragEvent& event) noexcept override;
    void OnDragLeave(const ui::DragEvent& event) noexcept override;
    bool OnDrop(const ui::DragEvent& event) noexcept override;

private:
    Result<void> BuildEnabledBox() noexcept;
    Result<void> BuildLabels() noexcept;
    Result<void> BuildRemoveButton() noexcept;
    Result<void> BuildLine() noexcept;
    bool IsBelow(const ui::DragEvent& event) const noexcept;
    void SetDropLine(Optional<bool> isBelow) noexcept;

    Allocator& allocator_;
    IkRigSolverStack& stack_;
    SharedPtr<ui::CheckBox> enabled_;
    SharedPtr<ui::TextLabel> title_;
    SharedPtr<ui::TextLabel> problem_;
    SharedPtr<ui::Button> remove_;
    SharedPtr<ui::StackPanel> line_;
    ui::TableItem item_{};
    ObjectHandle solver_{};
    Optional<bool> dropBelow_{};
};

} // namespace rocks::editor

#pragma once

#include "IkRigChainList.h"

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class Button;

} // namespace rocks::ui

namespace rocks::editor {

class IkRigBoneCombo;

// IkRigChainList의 행이다(Docs/Design/IkRig 6.10절): 고치는 이름, 시작 본, 끝 본, 목표, 지우기
// 단추. 칸의 자리는 열 머리를 따른다. 목록이 행을 다시 쓰므로 Bind가 사슬을 바꾼다. UI 스레드
// 전용이다.
class IkRigChainRow final : public ui::Element {
    ROCKS_UI_ELEMENT(IkRigChainRow, ui::Element)

public:
    // list는 이 행보다 오래 산다.
    IkRigChainRow(Allocator& allocator, IkRigChainList& list) noexcept;
    ~IkRigChainRow() noexcept override;

    // 오류: 두 번 AlreadyExists, 할당과 글자의 오류.
    Result<void> Initialize() noexcept;
    // item의 사슬을 보인다. 오류: Initialize 전이거나 목록에 없는 키 NotReady, 글자의 오류.
    Result<void> Bind(ui::TableItem item) noexcept;

    const ui::TableItem& Item() const noexcept {
        return item_;
    }

    // 보이는 사슬의 이름이다.
    Name Chain() const noexcept;

    ui::Element* NameBox() const noexcept;
    IkRigBoneCombo* BoneCombo(IkRigChainList::BoneField field) const noexcept;
    ui::Element* GoalCombo() const noexcept;
    ui::Button* RemoveButton() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // 칸이 쓰고 읽을 사슬이다. 칸이 행보다 오래 남을 수 있어 함께 쥔다.
    struct Target {
        // 행이 없어지면 null이다.
        IkRigChainList* list = nullptr;
        Name chain{};
    };

    Result<void> BuildName() noexcept;
    Result<void> BuildBone(IkRigChainList::BoneField field) noexcept;
    Result<void> BuildGoal() noexcept;
    Result<void> BuildRemoveButton() noexcept;
    Result<void> ShowBones(usize chain) noexcept;
    SharedPtr<IkRigBoneCombo>& BoneSlot(IkRigChainList::BoneField field) noexcept {
        return field == IkRigChainList::BoneField::Start ? start_ : end_;
    }

    // column 안의 왼쪽(지우기 단추는 오른쪽)에 놓는다.
    Result<void> PlaceCell(ui::Element& cell, usize column, float minWidth, bool isAtEnd) noexcept;

    Allocator& allocator_;
    IkRigChainList& list_;
    SharedPtr<Target> target_;
    SharedPtr<ui::Element> name_;
    SharedPtr<IkRigBoneCombo> start_;
    SharedPtr<IkRigBoneCombo> end_;
    SharedPtr<ui::Element> goal_;
    SharedPtr<ui::Button> remove_;
    ui::TableItem item_{};
};

} // namespace rocks::editor

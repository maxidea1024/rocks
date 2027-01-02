#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/DragDrop/EditorDropHint.h>
#include <Localization/Text.h>
#include <SkeletonView/SkeletonTreeRowView.h>

namespace rocks::ui {

class InlineEditableText;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

struct SkeletonItem;
class IkRigTree;

// Hierarchy 탭의 행이다(Docs/Design/IkRig 6.10절): 아이콘, 이름, 사슬의 이름. 고른 솔버와 이어진
// 것은 기울임꼴이고 나머지는 흐리다. 목표의 이름은 칸 안에서 고친다. UI 스레드 전용이다.
class IkRigTreeRow final : public SkeletonTreeRowView {
    ROCKS_UI_ELEMENT(IkRigTreeRow, SkeletonTreeRowView)

public:
    IkRigTreeRow(Allocator& allocator, IkRigTree& tree) noexcept;
    ~IkRigTreeRow() noexcept override;

    Result<void> Initialize() noexcept override;
    // 고치던 이름을 확정하지 않고 닫는다.
    void CancelEditing() noexcept;

    // 시험이 보는 칸이다.
    ui::TextLabel* Name() const noexcept override;
    // 목표의 이름 칸이다(목표가 아니면 null).
    ui::InlineEditableText* Editor() const noexcept;
    ui::TextLabel* Chain() const noexcept;

    Result<void> OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept override;
    void ApplyStyles(const ui::UiHostServices& host) noexcept override;
    ui::DragOverReply OnDragOver(const ui::DragEvent& event) noexcept override;
    void OnDragLeave(const ui::DragEvent& event) noexcept override;
    bool OnDrop(const ui::DragEvent& event) noexcept override;

protected:
    void OnItemChanging() noexcept override;
    Result<void> BindName(uint32 item) noexcept override;
    Result<void> BindCells(uint32 item) noexcept override;
    ui::VectorImageKey IconOf(const SkeletonItem& entry) const noexcept override;
    bool IsSlanted(const SkeletonItem& entry) const noexcept override;
    Text ToolTipOf(const SkeletonItem& entry) const noexcept override;
    Result<float> ArrangeTitle(const ui::Geometry& row, float x, float width) noexcept override;
    Result<void> ArrangeCells(const ui::Geometry& row) noexcept override;
    ui::ColorRef TitleColorOf(uint32 item) const noexcept override;

private:
    Result<SharedPtr<ui::InlineEditableText>> MakeEditor() noexcept;
    void HandleCommitted(StringView text, bool isCancelled) noexcept;
    bool IsGoal() const noexcept;

    Allocator& allocator_;
    IkRigTree& tree_;
    SharedPtr<ui::InlineEditableText> editor_;
    SharedPtr<ui::TextLabel> chain_;
    EditorDropHint hint_;
    // editor_에 보인 글이다(바꾸지 않은 확정을 가린다).
    String shownName_;
};

} // namespace rocks::editor

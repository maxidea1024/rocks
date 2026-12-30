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
class SkeletonBlendCell;
class SkeletonRetargetCell;
class SkeletonTree;

// 스킨 메시 창의 Skeleton 트리 행이다(Docs/Design/MeshEditor 17.4절 6). 소켓과 가상 본의 이름은 칸
// 안에서 고친다(17.7절 8, 17.9절). 가상 본의 접두사("VB")는 고칠 수 없는 글자로 칸 앞에 보인다.
// "Translation Retargeting" 열이 보이면 스켈레톤에 있는 본에 방식을 고르는 칸이 있다(17.9절 MX9e2).
// "Blend Profile" 열이 보이고 프로필을 골랐으면 스켈레톤에 있는 본과 가상 본에 값 칸이 있다(MX9e3).
// 소유 스레드 전용이다.
class SkeletonTreeRow final : public SkeletonTreeRowView {
    ROCKS_UI_ELEMENT(SkeletonTreeRow, SkeletonTreeRowView)

public:
    SkeletonTreeRow(Allocator& allocator, SkeletonTree& tree) noexcept;
    ~SkeletonTreeRow() noexcept override;

    Result<void> Initialize() noexcept override;
    void SyncColumns() noexcept override;
    // 트리가 고른 블렌드 프로필이 바뀌었다. 값 칸을 맞춘다. 실패는 Warning으로 남긴다.
    void SyncBlendProfile() noexcept;
    // 고치던 이름을 확정하지 않고 닫는다.
    void CancelEditing() noexcept;
    // 고치던 블렌드 프로필 값을 확정하지 않고 버린다.
    void CancelBlend() noexcept;

    // 시험이 보는 칸이다.
    ui::TextLabel* Name() const noexcept override;
    // 가상 본의 접두사다. 다른 항목이면 접혀 있다.
    ui::TextLabel* Prefix() const noexcept;
    // 소켓이나 가상 본의 이름 칸이다(본이면 null).
    ui::InlineEditableText* Editor() const noexcept;
    // retargeting 방식의 칸이다. 열이 숨었거나 방식이 없는 항목이면 접혀 있다.
    SkeletonRetargetCell* Retargeting() const noexcept;
    // 블렌드 프로필의 값 칸이다. 열이 숨었거나 값이 없는 항목이면 접혀 있다.
    SkeletonBlendCell* Blend() const noexcept;

    Result<void> OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept override;
    void ApplyStyles(const ui::UiHostServices& host) noexcept override;
    ui::DragOverReply OnDragOver(const ui::DragEvent& event) noexcept override;
    void OnDragLeave(const ui::DragEvent& event) noexcept override;
    bool OnDrop(const ui::DragEvent& event) noexcept override;

protected:
    // 고치던 이름을 버린다. 같은 항목의 이름을 고치는 중이면 이름 칸은 그대로 둔다.
    void OnItemChanging() noexcept override;
    Result<void> BindName(uint32 item) noexcept override;
    Result<void> BindCells(uint32 item) noexcept override;
    // 소켓이면 끌기의 안내를 붙인다.
    Text ToolTipOf(const SkeletonItem& entry) const noexcept override;
    Result<float> ArrangeTitle(const ui::Geometry& row, float x, float width) noexcept override;
    Result<void> ArrangeCells(const ui::Geometry& row) noexcept override;

private:
    Result<SharedPtr<ui::InlineEditableText>> MakeEditor() noexcept;
    void HandleCommitted(StringView text, bool cancelled) noexcept;
    // 이름 name을 접두사와 이름 칸에 보인다.
    Result<void> BindEditor(StringView name) noexcept;
    Result<void> BindRetargeting(uint32 item) noexcept;
    Result<void> BindBlend(const SkeletonItem& entry) noexcept;
    // 열 column의 자리에 칸을 놓는다. 접힌 칸이면 아무것도 하지 않는다.
    Result<void> ArrangeCell(ui::Element& cell, usize column, const ui::Geometry& row) noexcept;

    Allocator& allocator_;
    SkeletonTree& tree_;
    // 본의 이름은 기반의 레이블이고, 나머지는 prefix_와 editor_다.
    SharedPtr<ui::TextLabel> prefix_;
    SharedPtr<ui::InlineEditableText> editor_;
    SharedPtr<SkeletonRetargetCell> retargeting_;
    SharedPtr<SkeletonBlendCell> blend_;
    EditorDropHint hint_;
    // editor_에 보인 글이다(바꾸지 않은 확정을 가린다).
    String shownName_;
    // 보이는 항목에 retargeting 방식이 있다.
    bool hasRetargeting_ = false;
    // 고른 블렌드 프로필에 보이는 항목의 값이 있다.
    bool hasBlend_ = false;
};

} // namespace rocks::editor

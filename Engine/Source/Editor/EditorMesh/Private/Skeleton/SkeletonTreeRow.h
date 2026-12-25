#pragma once

#include "SkeletonItemRef.h"

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/DragDrop/EditorDropHint.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class ExpanderArrow;
class Frame;
class InlineEditableText;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

struct SkeletonItem;
class SkeletonBlendCell;
class SkeletonRetargetCell;
class SkeletonTree;

// Skeleton 트리의 행이다(Docs/Design/MeshEditor 17.4절 6): 펼침 화살표, 종류 아이콘, 이름,
// 꼬리글(본 번호나 메시 소켓 표시). 소켓과 가상 본의 이름은 칸 안에서 고친다(17.7절 8, 17.9절).
// 가상 본의 접두사("VB")는 고칠 수 없는 글자로 칸 앞에 보인다. "Translation Retargeting" 열이
// 보이면 스켈레톤에 있는 본에 방식을 고르는 칸이 있다(17.9절 MX9e2). "Blend Profile" 열이 보이고
// 프로필을 골랐으면 스켈레톤에 있는 본과 가상 본에 값 칸이 있다(MX9e3). 트리가 행을 다시 쓰므로
// Bind가 값을 바꾼다. 바탕과 글자색은 목록이 맡는다. 소유 스레드 전용이다.
class SkeletonTreeRow final : public ui::Element {
    ROCKS_UI_ELEMENT(SkeletonTreeRow, ui::Element)

public:
    SkeletonTreeRow(Allocator& allocator, SkeletonTree& tree) noexcept;
    ~SkeletonTreeRow() noexcept override;

    // 칸을 만든다. 오류: 두 번 AlreadyExists, 할당의 오류.
    Result<void> Initialize() noexcept;
    // 항목 item을 보인다. 같은 항목의 이름을 고치는 중이면 이름 칸은 그대로 둔다. 오류: Initialize
    // 전이거나 모델에 없는 키 NotReady, 글자의 오류(Warning을 남긴다).
    Result<void> Bind(ui::TableItem item) noexcept;
    // 트리의 열이 바뀌었다. 칸의 보이기와 자리를 맞춘다.
    void SyncColumns() noexcept;
    // 트리가 고른 블렌드 프로필이 바뀌었다. 값 칸을 맞춘다. 실패는 Warning으로 남긴다.
    void SyncBlendProfile() noexcept;
    // 고치던 이름을 확정하지 않고 닫는다.
    void CancelEditing() noexcept;
    // 고치던 블렌드 프로필 값을 확정하지 않고 버린다.
    void CancelBlend() noexcept;

    const ui::TableItem& Item() const noexcept {
        return item_;
    }

    // 시험이 보는 칸이다.
    ui::ExpanderArrow* Expander() const noexcept;
    ui::TextLabel* Name() const noexcept;
    // 가상 본의 접두사다. 다른 항목이면 접혀 있다.
    ui::TextLabel* Prefix() const noexcept;
    // 소켓이나 가상 본의 이름 칸이다(본이면 null).
    ui::InlineEditableText* Editor() const noexcept;
    ui::TextLabel* Suffix() const noexcept;
    ui::Frame* Icon() const noexcept;
    // retargeting 방식의 칸이다. 열이 숨었거나 방식이 없는 항목이면 접혀 있다.
    SkeletonRetargetCell* Retargeting() const noexcept;
    // 블렌드 프로필의 값 칸이다. 열이 숨었거나 값이 없는 항목이면 접혀 있다.
    SkeletonBlendCell* Blend() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept override;
    void ApplyStyles(const ui::UiHostServices& host) noexcept override;
    ui::DragOverReply OnDragOver(const ui::DragEvent& event) noexcept override;
    void OnDragLeave(const ui::DragEvent& event) noexcept override;
    bool OnDrop(const ui::DragEvent& event) noexcept override;

private:
    Result<SharedPtr<ui::InlineEditableText>> MakeEditor() noexcept;
    void HandleCommitted(StringView text, bool cancelled) noexcept;
    Result<void> BindName(uint32 item) noexcept;
    // 이름 name을 접두사와 이름 칸에 보인다.
    Result<void> BindEditor(StringView name) noexcept;
    Result<void> BindSuffix(const SkeletonItem& entry) noexcept;
    Result<void> BindRetargeting(const SkeletonItem& entry) noexcept;
    Result<void> BindBlend(const SkeletonItem& entry) noexcept;
    // 열 column의 자리에 칸을 놓는다. 접힌 칸이면 아무것도 하지 않는다.
    Result<void> ArrangeCell(ui::Element& cell, usize column,
                             const ui::Geometry& geometry) noexcept;
    // 이름 열에 드는 칸들을 놓는다.
    Result<void> ArrangeName(const ui::Geometry& geometry) noexcept;

    Allocator& allocator_;
    SkeletonTree& tree_;
    SharedPtr<ui::ExpanderArrow> expander_;
    SharedPtr<ui::Frame> icon_;
    // 이름은 둘 가운데 하나로 보인다. 본은 name_, 나머지는 prefix_와 editor_다.
    SharedPtr<ui::TextLabel> name_;
    SharedPtr<ui::TextLabel> prefix_;
    SharedPtr<ui::InlineEditableText> editor_;
    SharedPtr<ui::TextLabel> suffix_;
    SharedPtr<SkeletonRetargetCell> retargeting_;
    SharedPtr<SkeletonBlendCell> blend_;
    EditorDropHint hint_;
    // editor_에 보인 글이다(바꾸지 않은 확정을 가린다).
    String shownName_;
    SkeletonItemRef ref_{};
    ui::TableItem item_{};
    // 보이는 항목에 retargeting 방식이 있다.
    bool hasRetargeting_ = false;
    // 고른 블렌드 프로필에 보이는 항목의 값이 있다.
    bool hasBlend_ = false;
};

} // namespace rocks::editor

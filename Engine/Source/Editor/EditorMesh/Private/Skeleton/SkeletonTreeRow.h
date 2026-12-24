#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class ExpanderArrow;
class Frame;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

struct SkeletonItem;
class SkeletonTree;

// Skeleton 트리의 행이다(Docs/Design/MeshEditor 17.4절 6): 펼침 화살표, 종류 아이콘, 이름,
// 꼬리글(본 번호나 메시 소켓 표시). 트리가 행을 다시 쓰므로 Bind가 값을 바꾼다. 소유 스레드
// 전용이다.
class SkeletonTreeRow final : public ui::Element {
    ROCKS_UI_ELEMENT(SkeletonTreeRow, ui::Element)

public:
    SkeletonTreeRow(Allocator& allocator, SkeletonTree& tree) noexcept;
    ~SkeletonTreeRow() noexcept override;

    // 칸을 만든다. 오류: 두 번 AlreadyExists, 할당의 오류.
    Result<void> Initialize() noexcept;
    // 항목 item을 보인다. 오류: Initialize 전이거나 모델에 없는 키 NotReady, 글자의 오류(Warning을
    // 남긴다).
    Result<void> Bind(ui::TableItem item) noexcept;
    void SetSelected(bool selected) noexcept;

    const ui::TableItem& Item() const noexcept {
        return item_;
    }

    // 시험이 보는 칸이다.
    ui::ExpanderArrow* Expander() const noexcept;
    ui::TextLabel* Name() const noexcept;
    ui::TextLabel* Suffix() const noexcept;
    ui::Frame* Icon() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;

private:
    Result<void> BindName(uint32 item) noexcept;
    Result<void> BindSuffix(const SkeletonItem& entry) noexcept;
    // 찾는 글과 맞는 부분을 강조한다.
    Result<void> HighlightName(StringView name) noexcept;

    Allocator& allocator_;
    SkeletonTree& tree_;
    SharedPtr<ui::ExpanderArrow> expander_;
    SharedPtr<ui::Frame> icon_;
    SharedPtr<ui::TextLabel> name_;
    SharedPtr<ui::TextLabel> suffix_;
    ui::TableItem item_{};
    uint32 hoverCount_ = 0;
    bool selected_ = false;
};

} // namespace rocks::editor

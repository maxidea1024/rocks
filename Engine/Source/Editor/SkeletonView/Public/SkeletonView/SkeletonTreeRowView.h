#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <SkeletonView/SkeletonItemRef.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Element.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class ExpanderArrow;
class Frame;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

struct SkeletonItem;
class SkeletonTreeView;

// Skeleton 트리의 행이다(Docs/Design/AnimationGraph 23.8.2절, MeshEditor 17.4절 6): 펼침 화살표,
// 종류 아이콘, 이름, 꼬리글(본 번호나 메시 소켓 표시). 트리가 행을 다시 쓰므로 Bind가 값을 바꾼다.
// 바탕과 글자색은 목록이 맡는다. 메시 편집기가 이어받아 이름 칸과 다른 열의 칸을 더한다. 소유
// 스레드 전용이다.
class ROCKS_SKELETONVIEW_API SkeletonTreeRowView : public ui::Element {
    ROCKS_UI_ELEMENT(SkeletonTreeRowView, ui::Element)

public:
    SkeletonTreeRowView(Allocator& allocator, SkeletonTreeView& tree) noexcept;
    ~SkeletonTreeRowView() noexcept override;

    // 칸을 만든다. 이어받는 쪽은 이것을 먼저 부르고 자기 칸을 더한다. 오류: 두 번 AlreadyExists,
    // 할당의 오류.
    virtual Result<void> Initialize() noexcept;
    // 항목 item을 보인다. 오류: Initialize 전이거나 모델에 없는 키 NotReady, 글자의 오류(Warning을
    // 남긴다).
    Result<void> Bind(ui::TableItem item) noexcept;
    // 트리의 열이 바뀌었다. 칸의 자리를 맞춘다.
    virtual void SyncColumns() noexcept;

    const ui::TableItem& Item() const noexcept {
        return item_;
    }

    // 보이는 항목이다(Bind 전이면 이름이 None이다).
    const SkeletonItemRef& Ref() const noexcept {
        return ref_;
    }

    // 시험이 보는 칸이다. Name은 지금 이름을 보이는 레이블이다.
    ui::ExpanderArrow* Expander() const noexcept;
    virtual ui::TextLabel* Name() const noexcept;
    ui::TextLabel* Suffix() const noexcept;
    ui::Frame* Icon() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

protected:
    // 칸 사이의 간격이다.
    static constexpr float CellGap = 4.0f;

    // ---- 이어받는 쪽의 자리 ----

    // 다른 항목으로 바뀐다. Ref는 아직 앞의 항목이다. 기본은 아무것도 하지 않는다.
    virtual void OnItemChanging() noexcept;
    // 항목의 이름을 보인다. 기본은 레이블이다.
    virtual Result<void> BindName(uint32 item) noexcept;
    // 이름 열 뒤의 칸을 맞춘다. 기본은 아무것도 하지 않는다.
    virtual Result<void> BindCells(uint32 item) noexcept;
    // 행의 아이콘이다. 기본은 본과 소켓의 것이고, Extra는 더한 쪽이 이어받아 준다.
    virtual ui::VectorImageKey IconOf(const SkeletonItem& entry) const noexcept;
    // 이름을 기울여 쓸지다. 기본은 지금 그리는 LOD가 쓰지 않는 본이다.
    virtual bool IsSlanted(const SkeletonItem& entry) const noexcept;
    // 행의 도움말이다.
    virtual Text ToolTipOf(const SkeletonItem& entry) const noexcept;
    // 이름의 칸을 row의 x부터 놓고 쓴 폭을 돌려준다. 폭은 width를 넘지 않는다.
    virtual Result<float> ArrangeTitle(const ui::Geometry& row, float x, float width) noexcept;
    // 이름 열 뒤의 칸을 놓는다. 기본은 아무것도 하지 않는다.
    virtual Result<void> ArrangeCells(const ui::Geometry& row) noexcept;

    // ---- 이어받는 쪽이 쓰는 것 ----

    // 이름의 글자 색이다. 거르기로 자리만 지키는 항목과 메시에 쓰이지 않는 본은 흐리다.
    virtual ui::ColorRef TitleColorOf(uint32 item) const noexcept;
    // 기본 이름 레이블을 보이거나 접는다.
    void ShowTitle(bool shown) noexcept;
    // child를 row의 x에 높이 가운데로 놓는다.
    static Result<void> PlaceCell(ui::Element& child, const ui::Geometry& row, float x,
                                  Vec2 size) noexcept;

private:
    Result<void> BindSuffix(const SkeletonItem& entry) noexcept;
    // 이름 열에 드는 칸들을 놓는다.
    Result<void> ArrangeNameColumn(const ui::Geometry& row) noexcept;

    Allocator& allocator_;
    SkeletonTreeView& tree_;
    SharedPtr<ui::ExpanderArrow> expander_;
    SharedPtr<ui::Frame> icon_;
    SharedPtr<ui::TextLabel> name_;
    SharedPtr<ui::TextLabel> suffix_;
    SkeletonItemRef ref_{};
    ui::TableItem item_{};
};

} // namespace rocks::editor

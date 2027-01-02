#pragma once

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class CheckBox;
class Frame;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

class SaveContentList;

// 행 높이다(고르기 칸 18 + 위아래 3 — UE SPackagesDialog의 칸 여백).
inline constexpr float SaveContentRowHeight = 24.0f;

// Save Content 목록의 행이다(UE SPackagesDialog::GenerateWidgetForItemAndColumn): 고르기 칸, 종류
// 아이콘과 에셋 이름, 패키지 경로(툴팁은 파일 경로), 종류 이름을 머리 줄의 열 자리에 놓는다. 고르기
// 칸은 목록의 상태를 묶어 보인다. 목록이 행보다 오래 산다.
class SaveContentListRow final : public ui::Element {
    ROCKS_UI_ELEMENT(SaveContentListRow, ui::Element)

public:
    SaveContentListRow(Allocator& allocator, SaveContentList& list) noexcept;
    ~SaveContentListRow() noexcept override;

    // 부품을 만든다. 오류: 할당·셰이핑 실패.
    Result<void> Initialize() noexcept;
    // item의 행을 보인다. 오류: 모르는 키 NotFound, 할당·셰이핑 실패.
    Result<void> Bind(ui::TableItem item) noexcept;

    uint64 Key() const noexcept {
        return key_;
    }

    ui::CheckBox* Check() const noexcept {
        return check_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Allocator& allocator_;
    SaveContentList& list_;
    uint64 key_ = 0;
    SharedPtr<ui::CheckBox> check_;
    SharedPtr<ui::Frame> icon_;
    SharedPtr<ui::TextLabel> name_;
    SharedPtr<ui::TextLabel> path_;
    SharedPtr<ui::TextLabel> type_;
};

} // namespace rocks::editor

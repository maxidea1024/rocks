#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 행 높이다(이름 줄 + 경로 줄 — 목록 SetRowHeight와 행 ComputeDesiredSize가 같이 쓴다).
inline constexpr float ProjectsRowHeight = 40.0f;

// Projects 패널 최근 목록의 행이다(Docs/Design/RocksStrata 30.4절 8 ST7c3 — UE Project Browser
// 항목을 목록 한 줄로). 윗줄 왼쪽은 이름(지금 프로젝트면 "(open)", 없는 경로면 "(missing)" 표지),
// 오른쪽은 마지막 연 때, 아랫줄은 기술자 경로다. 없는 경로의 행은 모든 글이 흐리다. 목록이 행을
// 다시 쓰므로 Bind가 글을 바꾼다. UI 스레드에서만 쓴다.
class ProjectsRow final : public ui::Element {
    ROCKS_UI_ELEMENT(ProjectsRow, ui::Element)

public:
    // 행 하나에 보일 값이다.
    struct Content {
        Text name;
        Text opened;
        Text path;
        bool missing = false;
    };

    ProjectsRow(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~ProjectsRow() noexcept override;

    // 글 칸을 만든다. 오류: 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;
    // item의 글로 바꾼다. 오류: Initialize 전 NotReady, 셰이핑 오류.
    Result<void> Bind(ui::TableItem item, const Content& content) noexcept;
    void SetSelected(bool selected) noexcept;

    bool IsMissing() const noexcept {
        return missing_;
    }

    // 이름 줄 글이다(self-test).
    ui::TextLabel* NameLabel() const noexcept {
        return name_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;

private:
    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::TextLabel> name_;
    SharedPtr<ui::TextLabel> opened_;
    SharedPtr<ui::TextLabel> path_;
    ui::TableItem item_{};
    uint32 hoverCount_ = 0;
    bool selected_ = false;
    bool missing_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor

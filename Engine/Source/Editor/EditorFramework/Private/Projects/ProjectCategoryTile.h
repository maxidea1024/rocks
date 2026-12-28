#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 분류 칸의 크기다(UE ProjectBrowser.MajorCategory.Size).
inline constexpr float ProjectCategoryTileWidth = 304.0f;
inline constexpr float ProjectCategoryTileHeight = 104.0f;

// 새 프로젝트 창의 분류 칸이다(Docs/Design/RocksStrata 43.4.3절 2 — UE SMajorCategoryTile). 그림이
// 칸을 채우고 왼쪽 아래에 대문자 이름이 있다. 고른 칸과 마우스를 올린 칸은 테두리를 그린다. 목록이
// 칸을 다시 쓰므로 Bind가 내용을 바꾼다. UI 스레드에서만 쓴다.
class ProjectCategoryTile final : public ui::Element {
    ROCKS_UI_ELEMENT(ProjectCategoryTile, ui::Element)

public:
    ProjectCategoryTile(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~ProjectCategoryTile() noexcept override;

    // 이름 글을 만든다. 오류: 두 번 부르면 AlreadyExists, 할당 실패.
    Result<void> Initialize() noexcept;
    // 이름과 그림(색 있는 SVG 300×100)을 바꾼다. 오류: Initialize 전 NotReady, 셰이핑 오류.
    Result<void> Bind(const Text& name, ui::VectorImageKey picture) noexcept;
    void SetSelected(bool selected) noexcept;

    bool IsSelected() const noexcept {
        return selected_;
    }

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
    ui::VectorImageKey picture_{};
    uint32 hoverCount_ = 0;
    bool selected_ = false;
};

} // namespace rocks::editor

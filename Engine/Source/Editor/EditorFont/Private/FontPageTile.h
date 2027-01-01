#pragma once

#include "FontIssueNotes.h"
#include "FontPageFile.h"

#include <Base/Types.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiCore/Rendering/UiTexture.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class FontIssueMarker;

// 페이지 사이의 간격이다(UE FFontEditorViewportClient의 PageGap).
inline constexpr float FontPageGap = 4.0f;

// Texture Pages 탭의 페이지 하나다(Docs/Design/Font 17.7절). 체크무늬 위에 페이지를 원래 크기로
// 그리고, 고른 페이지에 테두리와 옅은 강조색을 보인다. 그릴 수 없으면 까닭 한 줄이다. 검사 결과가
// 있으면 왼쪽 위에 아이콘을 보인다.
//
// 사용 예(목록의 행 소스):
//   auto tile = SharedPtr<FontPageTile>::TryMake(allocator, allocator, shaper);
//   if (auto built = tile.Value()->Initialize(); !built) { return built; }
//   (void)tile.Value()->Show(number, shape, texture, {}, notes);
//
// UI 스레드 전용이다.
class FontPageTile final : public ui::Element {
    ROCKS_UI_ELEMENT(FontPageTile, ui::Element)

public:
    FontPageTile(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~FontPageTile() noexcept override;

    // 오류: 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;

    // number 번째 페이지를 보인다. problem이 비면 shape 크기의 자리에 texture를 그린다(없으면
    // 체크무늬만). 오류: 글자의 할당 실패.
    Result<void> Show(uint32 number, const FontPageShape& shape, ui::UiTextureId texture,
                      const Text& problem, const FontIssueNotes& notes) noexcept;
    void SetSelected(bool isSelected) noexcept;

    uint32 Number() const noexcept {
        return number_;
    }

    bool IsSelected() const noexcept {
        return isSelected_;
    }

    // 지금 그리는 텍스처와 그릴 수 없는 까닭이다(시험).
    ui::UiTextureId Texture() const noexcept {
        return texture_;
    }

    const Text& Problem() const noexcept {
        return problem_;
    }

    const FontIssueMarker* Marker() const noexcept {
        return marker_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    Result<void> OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept override;
    Text DefaultAccessibleText() const noexcept override;

private:
    // 페이지나 까닭이 차지하는 크기다(간격은 빼고).
    Vec2 ContentSize() const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<FontIssueMarker> marker_{};
    SharedPtr<ui::TextLabel> reason_{};
    uint32 number_ = 0;
    Vec2 pageSize_{};
    ui::UiTextureId texture_ = ui::NoUiTexture;
    Text problem_{};
    bool isSelected_ = false;
};

} // namespace rocks::editor

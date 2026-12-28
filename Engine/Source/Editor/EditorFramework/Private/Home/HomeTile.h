#pragma once

#include <Core/Math/Rect.h>
#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiCore/Rendering/UiTexture.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 타일 칸 크기다(UE SProjectBrowser ThumbnailSize 102 + 내용 여백 — TileView 항목 111×162).
inline constexpr float HomeTileWidth = 111.0f;
inline constexpr float HomeTileHeight = 162.0f;

// 홈 창 최근 프로젝트 타일이다(Docs/Design/RocksStrata 43.4.1절 6 — UE SProjectBrowser
// MakeProjectViewWidget). 새 프로젝트 창의 템플릿 타일(43.4.3절 2)도 이것이다. 위는 그림
// 칸(102×102, 기본 그림 Rocks 로고), 아래는 이름(줄바꿈)과 엔진 버전 칸이다. 이름 칸 바탕과 전체
// 테두리가 올림·선택을 보인다. 없는 경로의 타일은 흐리다. 목록이 타일을 다시 쓰므로 Bind가 글을
// 바꾼다. UI 스레드에서만 쓴다.
class HomeTile final : public ui::Element {
    ROCKS_UI_ELEMENT(HomeTile, ui::Element)

public:
    // 타일 하나에 보일 값이다.
    struct Content {
        Text name;
        // 이름 칸 맨 아래의 엔진 버전이다. 비면(Text()) 그 줄을 두지 않는다 — 새 프로젝트 창의
        // 템플릿 타일이다.
        Text version;
        bool missing = false;
        // 그림 칸의 그림이다(색 있는 SVG — 새 프로젝트 창의 템플릿). 비면 Rocks 로고다.
        ui::VectorImageKey picture{};
        // 그림 칸 전체를 채우는 그림이다(정사각형 — 프로젝트 썸네일, 43.4.5절). 있으면 picture를
        // 쓰지 않는다. 타일을 그리는 동안 텍스처가 산다.
        ui::UiTextureId image = ui::NoUiTexture;
    };

    HomeTile(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~HomeTile() noexcept override;

    // 글 칸을 만든다. 오류: 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;
    // item의 글로 바꾼다. 오류: Initialize 전 NotReady, 셰이핑 오류.
    Result<void> Bind(ui::TableItem item, const Content& content) noexcept;
    void SetSelected(bool selected) noexcept;

    uint64 Key() const noexcept {
        return item_.key;
    }

    bool IsMissing() const noexcept {
        return missing_;
    }

    bool IsSelected() const noexcept {
        return selected_;
    }

    // 이름 글이다(self-test).
    ui::TextLabel* NameLabel() const noexcept {
        return name_.Get();
    }

    // 그림 칸을 채운 그림이다(없으면 NoUiTexture — self-test).
    ui::UiTextureId Image() const noexcept {
        return image_;
    }

    // 그림 칸의 자리(타일 로컬)다(self-test가 캡처에서 그림을 견준다).
    static Box2<float> PictureRect() noexcept;

    ui::TextLabel* VersionLabel() const noexcept {
        return version_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;

private:
    void ApplyTextColors() noexcept;
    bool IsHovered() const noexcept {
        return hoverCount_ != 0;
    }

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::TextLabel> name_;
    SharedPtr<ui::TextLabel> version_;
    ui::TableItem item_{};
    uint32 hoverCount_ = 0;
    bool selected_ = false;
    bool missing_ = false;
    ui::VectorImageKey picture_{};
    ui::UiTextureId image_ = ui::NoUiTexture;
    bool initialized_ = false;
};

} // namespace rocks::editor

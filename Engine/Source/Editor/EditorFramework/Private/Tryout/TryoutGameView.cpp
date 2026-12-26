#include "TryoutGameView.h"

#include <UiCore/PaintList.h>

// Tryout 게임 화면 요소다(Docs/Design/RocksStrata 53.3절).
namespace rocks::editor {

namespace {

// 장면이 없는 화면의 색이다(렌더 view outputClear 기본과 같은 검정).
constexpr LinearColor GameViewBackgroundColor{0.0f, 0.0f, 0.0f, 1.0f};
// 렌더 타깃 그림의 tint다(색을 바꾸지 않는다).
constexpr LinearColor GameViewImageTint{1.0f, 1.0f, 1.0f, 1.0f};

} // namespace

TryoutGameView::TryoutGameView(Allocator& allocator, ShellSceneRendering* scenes) noexcept
    : Element(allocator), target_(scenes) {
}

void TryoutGameView::NoteDrawn() noexcept {
    image_ = true;
    target_.NoteDrawn();
    InvalidatePaint();
}

void TryoutGameView::DropImage() noexcept {
    image_ = false;
    InvalidatePaint();
}

Vec2 TryoutGameView::ComputeDesiredSize(float) const noexcept {
    // 받은 자리를 다 쓴다(원하는 크기가 없다).
    return Vec2();
}

Result<void> TryoutGameView::Arrange(const ui::Geometry& geometry) noexcept {
    if (auto arranged = Super::Arrange(geometry); !arranged) {
        return arranged;
    }

    pixelSize_ = SceneViewPixelSize(geometry.size, SceneViewLayoutScale(geometry));
    if (target_.Fit(pixelSize_)) {
        InvalidatePaint();
    }

    return Result<void>::Success();
}

Result<void> TryoutGameView::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    const ui::PaintBox background{GetGeometry(), GameViewBackgroundColor, layer};
    if (auto painted = list.TryAddBox(background); !painted) {
        return painted;
    }

    if (!image_ || !target_.Fits(pixelSize_)) {
        return Result<void>::Success();
    }

    ui::PaintBox image{GetGeometry(), GameViewImageTint, layer};
    image.resource = target_.Texture();
    return list.TryAddBox(image);
}

} // namespace rocks::editor

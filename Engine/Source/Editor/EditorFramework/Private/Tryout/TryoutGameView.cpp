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

void TryoutGameView::SetGameUi(ui::UiTextureId texture) noexcept {
    if (gameUi_ == texture) {
        return;
    }

    gameUi_ = texture;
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

    pixelScale_ = SceneViewLayoutScale(geometry);
    pixelSize_ = SceneViewPixelSize(geometry.size, pixelScale_);
    if (target_.Fit(pixelSize_)) {
        InvalidatePaint();
    }

    if (input_ != nullptr) {
        input_->OnViewArranged();
    }

    return Result<void>::Success();
}

Vec2 TryoutGameView::WindowPointOf(Vec2 pixel) const noexcept {
    return pixelScale_ > 0.0f ? GetGeometry().render.Apply(pixel / pixelScale_) : Vec2();
}

Box2<float> TryoutGameView::WindowBoxOf(const Box2<float>& pixels) const noexcept {
    const Vec2 from = WindowPointOf(pixels.min);
    const Box2<float> corner(from, from);
    return corner.ExpandedToInclude(WindowPointOf(pixels.max))
        .ExpandedToInclude(WindowPointOf(Vec2(pixels.max.x, pixels.min.y)))
        .ExpandedToInclude(WindowPointOf(Vec2(pixels.min.x, pixels.max.y)));
}

Optional<Vec2> TryoutGameView::PixelPointOf(Vec2 window) const noexcept {
    ui::AffineTransform2D toLocal;
    if (!GetGeometry().render.TryInverse(toLocal)) {
        return {};
    }

    return toLocal.Apply(window) * pixelScale_;
}

ui::PointerReply TryoutGameView::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    ui::AffineTransform2D toLocal;
    if (input_ == nullptr || !GetGeometry().render.TryInverse(toLocal)) {
        return Super::OnPointerEvent(event);
    }

    const Vec2 pixel = toLocal.Apply(event.position) * pixelScale_;
    // 이동량에는 원점을 뺀 변환만 건다.
    const Vec2 delta = (toLocal.Apply(event.delta) - toLocal.Apply(Vec2())) * pixelScale_;
    return input_->OnViewPointer(event, pixel, delta);
}

void TryoutGameView::OnPointerCaptureLost(ui::PointerSource source, uint32,
                                          uint32 pointer) noexcept {
    if (input_ != nullptr) {
        input_->OnViewPointerCaptureLost(source, pointer);
    }
}

ui::KeyReply TryoutGameView::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    return input_ != nullptr && input_->OnViewKey(key) ? ui::KeyReply::Handled()
                                                       : Super::OnKeyEvent(key);
}

void TryoutGameView::OnFocusReceived(uint32 user) noexcept {
    Super::OnFocusReceived(user);
    if (input_ != nullptr) {
        input_->OnViewFocusChanged(true);
    }
}

void TryoutGameView::OnFocusLost(uint32 user) noexcept {
    Super::OnFocusLost(user);
    if (input_ != nullptr) {
        input_->OnViewFocusChanged(false);
    }
}

bool TryoutGameView::OnTextInputRecord(uint32, uint32 record) noexcept {
    return input_ != nullptr && input_->OnViewTextInput(record);
}

void TryoutGameView::OnMouseEnter(uint32 user) noexcept {
    Super::OnMouseEnter(user);
    if (input_ != nullptr) {
        input_->OnViewHoverChanged(true);
    }
}

void TryoutGameView::OnMouseLeave(uint32 user) noexcept {
    Super::OnMouseLeave(user);
    if (input_ != nullptr) {
        input_->OnViewHoverChanged(false);
    }
}

Result<void> TryoutGameView::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    const ui::PaintBox background{GetGeometry(), GameViewBackgroundColor, layer};
    if (auto painted = list.TryAddBox(background); !painted) {
        return painted;
    }

    if (image_ && target_.Fits(pixelSize_)) {
        ui::PaintBox image{GetGeometry(), GameViewImageTint, layer};
        image.resource = target_.Texture();
        if (auto painted = list.TryAddBox(image); !painted) {
            return painted;
        }
    }

    // 장면이 없는 동안에도 게임 UI(불러오기 화면 등)는 보인다.
    if (gameUi_.IsNull()) {
        return Result<void>::Success();
    }

    ui::PaintBox overlay{GetGeometry(), GameViewImageTint, layer};
    overlay.resource = gameUi_;
    return list.TryAddBox(overlay);
}

} // namespace rocks::editor

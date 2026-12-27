#include "SkyCarrierHudText.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rect.h>
#include <Core/Move.h>

namespace sandbox {

namespace {

// 흐린 글자의 불투명도다.
constexpr float Dimmed = 0.55f;

} // namespace

rocks::ui::Brush SkyCarrierPieceBrush(const SkyCarrierLetter& piece, float height,
                                      const rocks::LinearColor& tint) noexcept {
    rocks::ui::Brush brush;
    brush.imageSize = rocks::Vec2(piece.width, height);
    brush.uv = rocks::Box2<float>{{piece.x / SkyCarrierSheetWidth, piece.y / SkyCarrierSheetHeight},
                                  {(piece.x + piece.width) / SkyCarrierSheetWidth,
                                   (piece.y + height) / SkyCarrierSheetHeight}};
    brush.tint = tint;
    return brush;
}

rocks::Result<void> SkyCarrierHudLine::Build(rocks::Allocator& allocator,
                                             rocks::ui::AnchorCanvas& canvas,
                                             rocks::AssetId letters, rocks::usize count,
                                             const rocks::Vec2& anchor, float align) noexcept {
    Clear();
    canvas_ = &canvas;
    anchor_ = anchor;
    align_ = align;
    for (rocks::usize index = 0; index < rocks::math::Min(count, MaxLetters); ++index) {
        Letter& letter = letters_[index];
        auto image = rocks::SharedPtr<rocks::ui::Image>::TryMake(allocator, allocator);
        if (!image) {
            return rocks::Result<void>::Failure(image.Error());
        }

        letter.image = rocks::Move(image.Value());
        letter.image->SetAssetBrush(rocks::ui::UiAssetKey{letters.value});
        letter.image->SetVisibility(rocks::ui::Visibility::Hidden);
        if (auto added = canvas.TryAddSlot(letter.image, letter.slot); !added) {
            return added;
        }

        count_ = index + 1;
    }

    return rocks::Result<void>::Success();
}

void SkyCarrierHudLine::Clear() noexcept {
    for (Letter& letter : letters_) {
        letter = Letter{};
    }

    canvas_ = nullptr;
    count_ = 0;
}

void SkyCarrierHudLine::Write(rocks::StringView text, const rocks::Vec2& at,
                              const SkyCarrierHudLook& look, rocks::usize dimFrom) noexcept {
    const rocks::usize count = rocks::math::Min(count_, text.ByteCount());
    const auto pieceOf = [&look, text](rocks::usize index) noexcept {
        const char letter = text.Data()[index];
        const bool known = letter >= SkyCarrierFirstLetter && letter <= SkyCarrierLastLetter;
        return look.face->letters + (known ? letter - SkyCarrierFirstLetter : 0);
    };
    float width = -look.spacing;
    for (rocks::usize index = 0; index < count; ++index) {
        width += pieceOf(index)->advance * look.scale + look.spacing;
    }

    float pen = at.x - width * align_;
    for (rocks::usize index = 0; index < count_; ++index) {
        Letter& letter = letters_[index];
        const SkyCarrierLetter* piece = index < count ? pieceOf(index) : nullptr;
        // 빈칸은 그릴 것이 없다.
        const bool shown = piece != nullptr && piece->width > 0.0f && look.color.a > 0.0f;
        letter.image->SetVisibility(shown ? rocks::ui::Visibility::HitTestInvisible
                                          : rocks::ui::Visibility::Hidden);
        if (shown) {
            rocks::ui::CanvasSlot slot;
            slot.anchorMin = anchor_;
            slot.anchorMax = anchor_;
            slot.alignment = rocks::Vec2(0.0f, 0.5f);
            slot.offset = rocks::Vec4(pen + piece->left * look.scale, at.y,
                                      piece->width * look.scale, look.face->height * look.scale);
            if (!(slot == letter.slot)) {
                letter.slot = slot;
                // 붙어 있는 요소라 실패하지 않는다.
                (void)canvas_->SetSlot(*letter.image, slot);
            }

            rocks::LinearColor color = look.color;
            color.a *= index < dimFrom ? 1.0f : Dimmed;
            if (letter.piece != piece || !(letter.color == color)) {
                letter.piece = piece;
                letter.color = color;
                // 상수 조각이라 실패하지 않는다.
                (void)letter.image->SetBrush(
                    SkyCarrierPieceBrush(*piece, look.face->height, color));
            }
        }

        if (piece != nullptr) {
            pen += piece->advance * look.scale + look.spacing;
        }
    }
}

} // namespace sandbox

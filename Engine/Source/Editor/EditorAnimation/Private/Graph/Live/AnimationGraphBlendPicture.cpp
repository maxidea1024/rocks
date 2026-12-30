#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphBlendPicture.h"

#include "../../Blend/AnimationBlendGridView.h"

#include <UiCore/Styles/StyleBrush.h>

namespace rocks::editor {

AnimationGraphBlendPicture::AnimationGraphBlendPicture(Allocator& allocator) noexcept
    : ui::Frame(allocator), allocator_(allocator) {
}

AnimationGraphBlendPicture::~AnimationGraphBlendPicture() noexcept {
    // 격자를 다른 곳이 더 쥐고 있어도 사라질 블렌드를 보지 않는다.
    if (grid_) {
        grid_->SetSource(nullptr);
    }
}

Result<void>
AnimationGraphBlendPicture::Initialize(const SharedPtr<ui::TextShaper>& shaper) noexcept {
    if (grid_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto grid = SharedPtr<AnimationBlendGridView>::TryMake(allocator_, allocator_, shaper);
    if (!grid) {
        return Result<void>::Failure(grid.Error());
    }

    Result<void> made = grid.Value()->Initialize({.readOnly = true, .showsAxes = false});
    if (made) {
        made = SetStyleBrush(ui::StyleBrush::None());
    }

    if (made) {
        made = TryAddChild(grid.Value());
    }

    if (!made) {
        return made;
    }

    grid_ = grid.Value();
    grid_->SetVisibility(ui::Visibility::HitTestInvisible);
    return Result<void>::Success();
}

void AnimationGraphBlendPicture::Show(const SharedPtr<AnimationGraphLiveBlend>& blend) noexcept {
    if (!grid_ || blend == blend_) {
        return;
    }

    grid_->SetSource(blend.Get());
    blend_ = blend;
}

void AnimationGraphBlendPicture::ShowInput(const Optional<Vec2d>& input,
                                           const Optional<Vec2d>& smoothed) noexcept {
    if (grid_) {
        grid_->SetPreview(input, smoothed);
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

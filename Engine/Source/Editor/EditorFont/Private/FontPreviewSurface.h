#pragma once

#include <Core/Delegate.h>
#include <Core/Math/Color.h>
#include <Core/Result.h>
#include <UiCore/ColorRef.h>
#include <UiCore/ElementAttribute.h>
#include <UiCore/InvalidationReason.h>
#include <UiFramework/Layout/Grid.h>

namespace rocks::editor {

// 글꼴 미리보기의 바탕이다(Docs/Design/Font 17.8절). 사용자가 고른 배경색을 칠하고, 고른 글자색을
// 자식에게 전경색으로 물려준다. 자식은 모두 첫 칸에 겹쳐 놓는다.
//
// 사용 예:
//   surface->BindColors(Delegate<LinearColor()>::CreateLambda([p]() noexcept { return …; }),
//                       Delegate<LinearColor()>::CreateLambda([p]() noexcept { return …; }));
//   ...
//   surface->ReleaseColors();                // 색을 가진 쪽이 사라지기 전
//
// UI 스레드 전용이다.
class FontPreviewSurface final : public ui::Grid {
    ROCKS_UI_ELEMENT(FontPreviewSurface, ui::Grid)

public:
    explicit FontPreviewSurface(Allocator& allocator) noexcept;

    // 두 색을 묶는다. 값이 바뀌면 다음 프레임에 다시 그린다.
    void BindColors(Delegate<LinearColor()>&& background,
                    Delegate<LinearColor()>&& foreground) noexcept;
    // 묶음을 풀고 지금 색을 둔다.
    void ReleaseColors() noexcept;

    LinearColor Background() const noexcept {
        return background_.Get();
    }

    LinearColor Foreground() const noexcept {
        return foreground_.Get();
    }

    ui::ColorRef GetForegroundColor() const noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    ui::ElementAttribute<LinearColor, ui::InvalidateReason::Paint> background_;
    ui::ElementAttribute<LinearColor, ui::InvalidateReason::Paint> foreground_;
};

} // namespace rocks::editor

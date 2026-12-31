#pragma once

#include "AnimationGraphLiveBlend.h"

#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <UiCore/Element.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationBlendGridView;

// 블렌드를 쓰는 노드 안의 그림이다(Docs/Design/AnimationGraph 26.4절): 표본과 삼각형, 입력과
// 완화한 입력의 점. 누르면 노드가 받는다. UI 스레드 전용이다.
//
// 사용 예:
//   (void)picture->Initialize(shaper);
//   picture->Show(live.FindBlend(node));
//   picture->ShowInput(input, smoothed);   // 자료가 바뀔 때마다
class AnimationGraphBlendPicture final : public ui::Frame {
    ROCKS_UI_ELEMENT(AnimationGraphBlendPicture, ui::Frame)

public:
    // allocator는 이 요소보다 오래 산다.
    explicit AnimationGraphBlendPicture(Allocator& allocator) noexcept;
    ~AnimationGraphBlendPicture() noexcept override;

    // 한 번만 부른다. 오류: 두 번 AlreadyExists, null shaper InvalidArgument, 할당 실패.
    Result<void> Initialize(const SharedPtr<ui::TextShaper>& shaper) noexcept;

    // 그릴 블렌드다. null이면 빈 그림이다.
    void Show(const SharedPtr<AnimationGraphLiveBlend>& blend) noexcept;
    // 도는 노드의 입력과 완화한 입력(축 값)이다. input이 비면 점이 없다.
    void ShowInput(const Optional<Vec2d>& input, const Optional<Vec2d>& smoothed) noexcept;

    // 안의 격자다(시험·진단). Initialize 전에는 null이다.
    AnimationBlendGridView* Grid() const noexcept {
        return grid_.Get();
    }

private:
    Allocator& allocator_;
    SharedPtr<AnimationBlendGridView> grid_;
    // 격자가 빌려 쓴다.
    SharedPtr<AnimationGraphLiveBlend> blend_;
};

} // namespace rocks::editor

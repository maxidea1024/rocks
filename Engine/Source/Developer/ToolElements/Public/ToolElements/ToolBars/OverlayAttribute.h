#pragma once

#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <ToolElements/ToolBars/ToolBarOverlay.h>
#include <UiCore/ElementAttribute.h>

namespace rocks::ui {

class Frame;

// 툴바 단추의 겹침 그림을 상태에 묶는 속성이다(IconAttribute와 같은 규칙). 소유 Element의 멤버로
// 둔다. 속성 갱신 단계마다 source를 묻고, 바뀌었을 때만 칸의 그림을 바꾼다. source가 빈 그림을
// 돌려주는 동안과 약하게 묶은 대상이 사라진 뒤에는 겹침이 보이지 않는다.
//
// 사용 예:
//   overlay_.Bind(overlayFrame, {16, 16}, Delegate<ToolBarOverlay()>::CreateLambda(
//       [state]() noexcept { return state->Badge(); }));
//
// source는 UI 트리를 고치지 않는다. UI 스레드 전용이다.
class ROCKS_TOOLELEMENTS_API OverlayAttribute final : public AttributeBinding {
public:
    explicit OverlayAttribute(Element& owner) noexcept;

    // overlay 칸을 source의 그림에 묶고 지금 그림을 바로 보인다. 앞선 묶음은 풀린다. overlay나
    // source가 비면 묶음만 푼다.
    void Bind(SharedPtr<Frame> overlay, Vec2 size, Delegate<ToolBarOverlay()>&& source) noexcept;

private:
    void EvaluateValue() noexcept override;
    void Show(const ToolBarOverlay& next) noexcept;

    SharedPtr<Frame> overlay_;
    Vec2 size_{};
    ToolBarOverlay shown_{};
    Delegate<ToolBarOverlay()> source_;
};

} // namespace rocks::ui

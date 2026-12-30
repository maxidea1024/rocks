#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <UiCore/ElementAttribute.h>
#include <UiCore/Styles/FontStyle.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;

// 요소 안 레이블의 글을 상태에 묶는 속성이다(Docs/Design/UiToolkit 32장 개정 5 — UE
// STextBlock의 TAttribute<FText>). 소유 Element의 멤버로 둔다. 보이는 트리의 속성 갱신
// 단계마다 source를 묻고, 글이 바뀌었을 때만 레이블을 다시 묶는다.
//
// 사용 예(켜고 끄는 단추의 글):
//   class PaintButton : public Button {
//       LabelAttribute text_{*this};
//   };
//   text_.Bind(label, shaper, fontSize, Delegate<Text()>::CreateLambda(
//       [state]() noexcept { return Text(state->on ? StopText : StartText); }));
//
// source는 UI 트리를 고치지 않는다. UI 스레드 전용이다.
class ROCKS_UIFRAMEWORK_API LabelAttribute final : public AttributeBinding {
public:
    explicit LabelAttribute(Element& owner) noexcept;

    // label을 source의 글에 묶는다. 앞선 묶음은 풀린다. 글은 다음 속성 갱신에서 바뀐다. 빈 글을
    // 돌려주는 동안은 앞 글이 남는다. label·shaper·source가 비면 묶음만 푼다.
    void Bind(SharedPtr<TextLabel> label, SharedPtr<TextShaper> shaper, float fontSize,
              Delegate<Text()>&& source) noexcept;
    // 같다. 글을 font로 셰이핑한다(굵은 글 등).
    void Bind(SharedPtr<TextLabel> label, SharedPtr<TextShaper> shaper, const FontStyle& font,
              Delegate<Text()>&& source) noexcept;

private:
    void EvaluateValue() noexcept override;

    SharedPtr<TextLabel> label_;
    SharedPtr<TextShaper> shaper_;
    FontStyle font_;
    Delegate<Text()> source_;
    // 마지막으로 묶은(또는 묶지 못한) 글이다.
    Text shown_;
};

} // namespace rocks::ui

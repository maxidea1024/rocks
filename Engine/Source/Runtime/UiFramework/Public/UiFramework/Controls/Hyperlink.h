#pragma once

#include <Core/Text/String.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Text/LabelUnderline.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;

// 링크 밑줄 값이다(UE "Hyperlink" — StarshipCoreStyle.cpp 527–538행: 평소
// 점선(Old/HyperlinkDotted), 올림 실선(Old/HyperlinkUnderline), 눌림 없음, 여백 0). 점선은 1 px 점
// · 1 px 틈이다.
inline constexpr float HyperlinkUnderlineThickness = 1;
inline constexpr float HyperlinkDotLength = 1;
inline constexpr float HyperlinkDotStep = 2;

// 링크다(Docs/Design/UiToolkit 31.3절 — UE SHyperlink): 글자 하나와 밑줄(평소 점선·올림 실선·눌림
// 없음), Hand 커서, 접근성 역할 Link. 누르기·Space·Enter는 Button 규칙이다. 누르면 OnNavigate를
// 부르고, 콜백이 없고 url이 있으면 UiHostServices의 LinkService로 연다(27장 — 서비스가 없거나
// 거부하면 원인 경고 로그). 둘 다 없으면 경고 로그만 남긴다.
//
// 사용 예:
//   auto link = SharedPtr<Hyperlink>::TryMake(allocator, allocator, shaper);
//   (void)link.Value()->Initialize({.text = "Documentation", .url = "https://example.com"});
class ROCKS_UIFRAMEWORK_API Hyperlink final : public Button {
    ROCKS_UI_ELEMENT(Hyperlink, Button)

public:
    struct Args {
        StringView text{};
        StringView url{};
        // 0이면 NormalFontSize다.
        float fontSize = 0;
        Delegate<void()> onNavigate{};
    };

    Hyperlink(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;
    ~Hyperlink() noexcept override;

    // 한 번만 부른다(AlreadyExists). 셰이퍼가 없거나 글꼴 크기가 음수·비유한이면 InvalidArgument,
    // 셰이핑·할당 실패는 그 오류다.
    Result<void> Initialize(Args&& args) noexcept;
    Result<void> SetText(StringView text) noexcept;
    StringView GetText() const noexcept;
    Result<void> SetUrl(StringView url) noexcept;
    StringView Url() const noexcept;
    void SetOnNavigate(Delegate<void()>&& callback) noexcept;
    // 지금 그릴 밑줄이다(눌림 None·올림 Solid·평소 Dotted — 시험·진단).
    LabelUnderline CurrentUnderline() const noexcept;
    TextLabel* Label() const noexcept;

    AccessibleRole GetAccessibleRole() const noexcept override;
    StringView DefaultAccessibleText() const noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

protected:
    void OnActivated() noexcept override;

private:
    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    SharedPtr<TextLabel> label_;
    String url_;
    float fontSize_ = 0;
    Delegate<void()> onNavigate_;
};

} // namespace rocks::ui

#pragma once

#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <UiFramework/Controls/Button.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiCore/Styles/HyperlinkStyle.h>
#include <UiCore/Styles/LabelUnderline.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;

// 링크다(Docs/Design/UiToolkit 31.3절 — UE SHyperlink): 글자 하나와 밑줄(평소 점선·올림 실선·눌림
// 없음), Hand 커서, 접근성 역할 Link. 누르기·Space·Enter는 Button 규칙이다. 누르면 OnNavigate를
// 부르고, 콜백이 없고 url이 있으면 UiHostServices의 LinkService로 연다(27장 — 서비스가 없거나
// 거부하면 원인 경고 로그). 둘 다 없으면 경고 로그만 남긴다. 모양은 HyperlinkStyle(31.10절)이다 —
// SetStyle로 주지 않으면 활성 앱 스타일 "Hyperlink"(없으면 DefaultHyperlinkStyle)다.
//
// 사용 예:
//   auto link = SharedPtr<Hyperlink>::TryMake(allocator, allocator, shaper);
//   (void)link.Value()->Initialize(
//       {.text = Loc("Help.Documentation", "Documentation"), .url = "https://example.com"});
class ROCKS_UIFRAMEWORK_API Hyperlink final : public Button {
    ROCKS_UI_ELEMENT(Hyperlink, Button)

public:
    struct Args {
        // 보일 문구다(묶인 레이블 — 언어가 바뀌면 다시 푼다, Docs/Design/Localization 9.2b절
        // LZ2b4a). 빈 문구(Text::IsEmpty)는 InvalidArgument다.
        Text text{};
        StringView url{};
        // 0이면 NormalFontSize다.
        float fontSize = 0;
        // 글꼴 지정이다(UE SHyperlink TextStyle). 있으면 fontSize 대신 쓴다.
        Optional<FontStyle> font{};
        Delegate<void()> onNavigate{};
    };

    Hyperlink(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;
    ~Hyperlink() noexcept override;

    // 한 번만 부른다(AlreadyExists). 셰이퍼가 없거나 빈 문구거나 글꼴 크기가 음수·비유한이면
    // InvalidArgument, 셰이핑·할당 실패는 그 오류다.
    Result<void> Initialize(Args&& args) noexcept;
    // 문구를 바꿔 묶는다. Initialize 전이면 NotReady, 빈 문구(Text::IsEmpty)는 InvalidArgument,
    // 셰이핑 실패는 그 오류다(앞 문구를 둔다).
    Result<void> SetText(const Text& text) noexcept;
    // 지금 보이는 글자다(푼 결과 — 시험·진단).
    StringView GetText() const noexcept;
    Result<void> SetUrl(StringView url) noexcept;
    StringView Url() const noexcept;
    void SetOnNavigate(Delegate<void()>&& callback) noexcept;
    // 지금 그릴 밑줄이다(스타일의 눌림·올림·평소 — 기본 None·Solid·Dotted, 시험·진단).
    LabelUnderline CurrentUnderline() const noexcept;
    // 명시 스타일이다(앱 스타일보다 앞선다). 버튼 스타일이 잘못되면 InvalidArgument다.
    Result<void> SetHyperlinkStyle(const HyperlinkStyle& style) noexcept;
    const HyperlinkStyle& GetHyperlinkStyle() const noexcept;
    TextLabel* Label() const noexcept;

    AccessibleRole GetAccessibleRole() const noexcept override;
    Text DefaultAccessibleText() const noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

protected:
    void OnActivated() noexcept override;
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    SharedPtr<TextLabel> label_;
    String url_;
    FontStyle font_{};
    Delegate<void()> onNavigate_;
    // 멤버 기본값이 기본 스타일이다(DefaultHyperlinkStyle과 같다).
    HyperlinkStyle style_{};
    bool styleExplicit_ = false;
    // 스타일을 바꾼다(명시 표시는 건드리지 않는다).
    Result<void> ApplyHyperlinkStyle(const HyperlinkStyle& style) noexcept;
};

} // namespace rocks::ui

#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::ui {

class Button;
class CheckBox;
class Frame;
class Hyperlink;
class NotificationList;
class StackPanel;
class TextLabel;
class TextShaper;
class UiTimer;

// 알림 시간 값이다(UE SNotificationItemImpl::Fadein·SetCompletionState — 41.2절).
// 나타날 때 자리를 여는 시간이다(UE 세로 배율 곡선 0.2초). 그 뒤에 알림이 보이기 시작한다.
inline constexpr float NotificationIntroOpenDuration = 0.2f;
inline constexpr float NotificationIntroGlowStart = 0.5f;
inline constexpr float NotificationIntroGlowDuration = 0.55f;
inline constexpr float NotificationGlowDuration = 0.75f;
inline constexpr float NotificationThrobberPeriod = 1.0f;

// 알림 상자 하나다(Docs/Design/UiToolkit 41.2절 — UE SNotificationItem·SNotificationItemImpl).
// NotificationList::AddNotification이 만든다. 바탕(둥근 Notifications 상자·로고 워터마크) 안에
// 아이콘 칸(throbber 고리·상태 아이콘)과 글자 열(글자·복사·보조 글자·하이퍼링크·체크 상자·단추
// 줄)을 둔다. 나타날 때는 투명한 채로 자리(세로)를 먼저 열고, 다 열리면 온전한 크기로 서서히
// 보인다. 그래서 잘린 글자가 보이는 때가 없다(UE는 가로로 펼치며 내용을 잘라 드러낸다 — 41.6절
// 5번).
//
// 시간: 움직일 것(나타남·지속·사라짐·throbber·glow)이 있는 동안만 Application 프레임 타이머를
// 쥔다. 사라짐이 끝나면 목록에서 빠지고 onFadedOut을 알린다.
//
// 수명: 목록이 알림을 쥔다. 돌려받은 SharedPtr를 쥐어도 되지만 오래 쥘 때는 WeakPtr를 권한다(UE
// TWeakPtr<SNotificationItem> 관례). 목록이 먼저 사라지면 알림은 목록에서 끊기고(움직임 멈춤) 이
// 뒤의 호출은 상태만 바꾼다.
//
// 사용 예:
//   auto item = list->AddNotification(Move(info));
//   item.Value()->SetCompletionState(NotificationCompletionState::Success);
//   item.Value()->ExpireAndFadeout();
class ROCKS_UIFRAMEWORK_API NotificationItem final : public Element {
    ROCKS_UI_ELEMENT(NotificationItem, Element)

public:
    NotificationItem(Allocator& allocator, SharedPtr<TextShaper> shaper,
                     Platform platform) noexcept;
    ~NotificationItem() noexcept override;

    // 내용을 만든다(목록이 부른다 — 한 번만, AlreadyExists). 시간이 음수·비유한이거나 폭이 음수·
    // 비유한이면 InvalidArgument, shaper가 없으면 NotReady, 셰이핑·할당 실패는 그 오류다.
    Result<void> Construct(NotificationInfo&& info) noexcept;

    // 글자·보조 글자를 바꾼다(빈 보조 글자는 접힌다). Construct 전이면 NotReady, Text 풀기·셰이핑
    // 실패는 그 오류다.
    Result<void> SetText(const Text& text) noexcept;
    Result<void> SetSubText(const Text& text) noexcept;
    // 하이퍼링크를 바꾼다. text가 빈 문구(Text::IsEmpty)면 글자는 그대로다(UE
    // SetHyperlink). 콜백이 비면 숨는다. Construct 전이면 NotReady다.
    Result<void> SetHyperlink(Delegate<void()>&& onHyperlink, const Text& text = {}) noexcept;
    // 음수·비유한은 InvalidArgument다.
    Result<void> SetExpireDuration(float seconds) noexcept;
    // 지금 사라짐 시간(초)이다(NotificationInfo::expireDuration·SetExpireDuration).
    float ExpireDuration() const noexcept {
        return expireDuration_;
    }

    Result<void> SetFadeInDuration(float seconds) noexcept;
    Result<void> SetFadeOutDuration(float seconds) noexcept;
    NotificationCompletionState GetCompletionState() const noexcept;
    // 상태를 바꾼다(Success·Fail은 glow — 41.2절). 단추 보임·사용 가능을 다시 맞춘다.
    void SetCompletionState(NotificationCompletionState state) noexcept;
    // 단추 보임·사용 가능 delegate를 다시 묻는다. 상태가 바뀔 때와 움직이는 프레임마다 저절로
    // 묻는다(UE attribute는 매 프레임 — 멈춘 알림의 외부 조건이 바뀌면 이것을 부른다).
    void RefreshButtons() noexcept;
    // 나타난 뒤 fadeIn + expire가 지나면 사라진다(UE ExpireAndFadeout — 부른 때부터 센다).
    void ExpireAndFadeout() noexcept;
    // 나타남(자리 열기·불투명도 fadeIn·glow)을 바로 끝낸다 — 그만큼 시간이 지난 것과 같다(자동
    // 사라짐 시간도 함께 센다). 시간을 기다리지 않는 self-test·시험이 링크·단추를 제자리에서 누를
    // 때 쓴다(셸 서랍 FinishAnimations와 같은 결정적 gate). 나타나기 전·끝난 알림은 아무것도 하지
    // 않는다.
    void FinishIntro() noexcept;
    // 사라짐을 처음부터 시작한다(UE Fadeout). 다 나타난 알림은 불투명도 1에서, 나타나는 중이면 그때
    // 보이던 만큼에서 시작한다. fadeOut이 0이면 이 호출 안에서 목록에서 빠진다(onFadedOut).
    void Fadeout() noexcept;
    // color로 0.75초 glow다(UE Pulse).
    void Pulse(LinearColor color) noexcept;
    void SetOnFadedOut(Delegate<void()>&& callback) noexcept;

    // 시험·진단: 지금 불투명도, 연 자리의 비율(0–1), glow 알파와 색(바탕 외곽선 = 색 × 알파),
    // 사라지는 중, 타이머를 쥐었는지, throbber 각도.
    float Opacity() const noexcept;
    float OpenRatio() const noexcept;
    float GlowAlpha() const noexcept;
    LinearColor GlowColor() const noexcept;
    bool IsFadingOut() const noexcept;
    bool IsTicking() const noexcept;
    float ThrobberAngle() const noexcept;
    // 시험: 단추(정보 순서), 하이퍼링크·체크 상자·복사 단추·상태 아이콘·throbber·글자(없으면
    // nullptr).
    Button* ButtonAt(usize index) const noexcept;
    Hyperlink* HyperlinkElement() const noexcept;
    CheckBox* CheckBoxElement() const noexcept;
    Button* CopyButton() const noexcept;
    Frame* IconElement() const noexcept;
    Frame* ThrobberElement() const noexcept;
    TextLabel* TextElement() const noexcept;
    TextLabel* SubTextLabel() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

protected:
    // 칸 테마 값("Notification.*")과 복사 단추 스타일("SimpleButton")을 다시 넣는다.
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    friend class NotificationList;

    // 칸 테마 값이다(Docs/Design/UiToolkit 42.7절 UWS2b — 붙기 전은 기본 단계 값).
    struct Spacing {
        Vec4 padding = DefaultMetricValue(NotificationPaddingMetric);
        float cornerRadius = DefaultMetricValue(NotificationCornerRadiusMetric);
        float columnGap = DefaultMetricValue(NotificationColumnGapMetric);
        float rowGap = DefaultMetricValue(NotificationRowGapMetric);
        float rowBottom = DefaultMetricValue(NotificationRowBottomPaddingMetric);
        float buttonRowGap = DefaultMetricValue(NotificationButtonRowGapMetric);
        float buttonGap = DefaultMetricValue(NotificationButtonGapMetric);
        bool operator==(const Spacing&) const noexcept = default;
    };

    struct ButtonEntry {
        SharedPtr<Button> button;
        Optional<NotificationCompletionState> visibleIn;
        Delegate<bool(NotificationCompletionState)> isVisible;
        Delegate<bool(NotificationCompletionState)> isEnabled;
    };

    // 목록이 붙인 뒤 부른다(나타남 시작 — UE Fadein).
    void FadeIn(NotificationList& owner) noexcept;
    // 목록이 사라질 때 부른다(목록 포인터·타이머를 끊는다).
    void Detach() noexcept;
    Result<SharedPtr<Element>> BuildContent(NotificationInfo& info) noexcept;
    // 글자를 레이블에 묶는다(언어가 바뀌면 다시 푼다). kept가 있으면 문구를 남기고(복사 단추·
    // 툴팁), wrap이면 줄바꿈 폭을 건다.
    Result<SharedPtr<TextLabel>> MakeLabel(const Text& text, bool bold, bool wrap,
                                           Text* kept = nullptr) noexcept;
    Result<void> ShapeLabel(TextLabel& label, const Text& text, bool bold, bool wrap,
                            Text* kept = nullptr) noexcept;
    Result<void> CopyToClipboard() noexcept;
    void ApplyState() noexcept;
    void Step(double delta) noexcept;
    bool NeedsTicking() const noexcept;
    // 자리를 여는 시간이다(fadeIn이 더 짧으면 fadeIn).
    double OpenDuration() const noexcept;
    void UpdateTicking() noexcept;
    void FinishFadeOut() noexcept;
    SharedPtr<Element> Self() const noexcept;
    // spacing_을 칸 배치에 다시 넣는다(만든 뒤 테마가 바뀌었을 때).
    void ApplySpacing() noexcept;
    // throbber가 보이는지다. 보이면 아이콘 칸이 40이고 왼쪽으로 6 나간다.
    bool IsSpinning() const noexcept;
    float ColumnGap() const noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    NotificationList* owner_ = nullptr;
    SharedPtr<Element> content_;
    SharedPtr<TextLabel> text_;
    SharedPtr<TextLabel> subText_;
    SharedPtr<Hyperlink> hyperlink_;
    SharedPtr<CheckBox> checkBox_;
    SharedPtr<Button> copy_;
    SharedPtr<Frame> icon_;
    SharedPtr<Frame> throbber_;
    // 아이콘과 throbber를 겹친 칸과 아이콘 둘레 여백 틀이다.
    SharedPtr<Element> iconArea_;
    SharedPtr<Frame> iconHolder_;
    // 칸 여백을 다시 넣을 묶음이다(content_ 트리가 소유 — 알림과 수명이 같다).
    StackPanel* row_ = nullptr;
    StackPanel* column_ = nullptr;
    StackPanel* buttonRow_ = nullptr;
    Spacing spacing_;
    Array<ButtonEntry> buttons_;
    SharedPtr<UiTimer> timer_;
    Delegate<void()> hyperlinkAction_;
    Delegate<void()> fadedOut_;
    // 복사 단추가 쓰는 문구다(복사할 때 그 창의 언어로 푼다 — UE OnCopyTextToClipboard).
    Text textValue_;
    Text subTextValue_;
    VectorImageKey baseImage_{};
    LinearColor pulseColor_{1, 1, 1, 1};
    NotificationCompletionState state_ = NotificationCompletionState::None;
    float fadeInDuration_ = NotificationDefaultFadeIn;
    float fadeOutDuration_ = NotificationDefaultFadeOut;
    float expireDuration_ = NotificationDefaultExpire;
    float wrapWidth_ = 0;
    float widthOverride_ = 0;
    // 시간(초)이다: 나타난 뒤, 자동 사라짐 계산, 사라짐, glow, throbber.
    double introTime_ = 0;
    double expireTime_ = 0;
    double fadeTime_ = 0;
    double glowTime_ = 0;
    double throbberTime_ = 0;
    bool useThrobber_ = true;
    bool useSuccessFailIcons_ = true;
    bool shown_ = false;
    bool autoExpire_ = false;
    bool fadingOut_ = false;
    bool glowing_ = false;
    // 완료 상태·Pulse glow가 나타남 glow를 영구히 대신했다(UE GlowCurve 핸들 교체).
    bool introGlowReplaced_ = false;
    bool finished_ = false;
};

} // namespace rocks::ui

#include "RichTextTestSupport.h"
#include "TextContextTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/StyleSet.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/Hyperlink.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <UiFramework/Text/TextLabel.h>

// 알림 시험이다(Docs/Design/UiToolkit 41.2절 — UE SNotificationList·FSlateNotificationManager):
// 쌓임 순서·자리(창 크기 바뀜 포함), 나타남·지속·사라짐 시간과 불투명도·자리 열기, 상태 아이콘·
// throbber·glow, 단추 보임·사용 가능·콜백, 하이퍼링크·체크 상자·복사, Fadeout·Pulse, 사라진 뒤
// 목록에서 빠짐·onFadedOut, 움직일 것이 없으면 타이머 없음, Find, 잘못된 정보, 글자·링크·복사가
// 창의 언어를 따름(Docs/Design/Localization 9.2b절 LZ2b4a).
namespace rocks::ui {

namespace {

constexpr double NotificationTestFrame = 0.05;
constexpr float NotificationTestTolerance = 0.06f;

// 복사 단추가 쓴 글자다(Platform 함수 포인터 — 시험 전용).
String* notificationTestClipboard = nullptr;

// 언어 전환 시험의 문구다(원문·독일어).
constexpr uint64 NotificationTextRevision = 1;
constexpr TextId NotificationTitleId{0x4C5A3242344E5431ULL, 1};
constexpr TextId NotificationSubId{0x4C5A3242344E5431ULL, 2};
constexpr TextId NotificationLinkId{0x4C5A3242344E5431ULL, 3};
constexpr char NotificationTitleSource[] = "Import finished";
constexpr char NotificationTitleGerman[] = "Import fertig";
constexpr char NotificationSubSource[] = "12 assets";
constexpr char NotificationSubGerman[] = "12 Assets";
constexpr char NotificationLinkSource[] = "Open";
constexpr char NotificationLinkGerman[] = "Oeffnen";

Text NotificationText(TextId id, const char* source) noexcept {
    return MakeTestLocalizedText(id, NotificationTextRevision, source);
}

// 받은 문구를 줄바꿈으로 이어 두는 알림 서비스다.
class NotificationAnnouncements final : public AnnouncementService {
public:
    explicit NotificationAnnouncements(Allocator& allocator) noexcept : heard(allocator) {
    }

    void Announce(StringView text) noexcept override {
        CHECK(heard.TryAppend(text) && heard.TryAppend("\n"));
    }

    String heard;
};

// 독일어 번역 셋을 가진 문맥이다.
TextContextSnapshot NotificationGermanContext() noexcept {
    const CatalogEntry entries[] = {
        {NotificationTitleId, NotificationTextRevision, NotificationTitleGerman},
        {NotificationSubId, NotificationTextRevision, NotificationSubGerman},
        {NotificationLinkId, NotificationTextRevision, NotificationLinkGerman}};
    return MakeTestTextContext("de", Span<const CatalogEntry>(entries));
}

Result<void> WriteNotificationTestClipboard(StringView text) noexcept {
    return notificationTestClipboard ? notificationTestClipboard->TryAssign(text)
                                     : Result<void>::Failure(ErrorCode::NotReady);
}

struct NotificationBench {
    SystemAllocator allocator;
    ManualClock clock;
    Application app{allocator};
    SharedPtr<RichTestShaper> shaper;
    SharedPtr<Overlay> root;
    SharedPtr<NotificationList> list;
    String clipboard{allocator};
    Vec2 area{800, 600};

    bool Build() noexcept {
        auto made = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
        auto overlay = SharedPtr<Overlay>::TryMake(allocator, allocator);
        if (!made || !overlay) {
            return false;
        }

        shaper = made.Value();
        root = overlay.Value();
        auto notifications = SharedPtr<NotificationList>::TryMake(
            allocator, allocator, shaper,
            Platform{.writeClipboardText = &WriteNotificationTestClipboard});
        if (!notifications || !root->TryAddSlot(notifications.Value(), 0)) {
            return false;
        }

        list = notifications.Value();
        notificationTestClipboard = &clipboard;
        app.SetClock(clock.Function());
        app.SetRoot(root);
        app.SetNotificationList(list);
        return Frame(0);
    }

    // seconds만큼 시계를 올리고 프레임 하나를 돈다.
    bool Frame(double seconds) noexcept {
        clock.Advance(seconds);
        app.BeginFrame();
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root(area, {}), 1));
    }

    bool Run(double seconds) noexcept {
        for (double done = 0; done < seconds - 1e-9; done += NotificationTestFrame) {
            if (!Frame(NotificationTestFrame)) {
                return false;
            }
        }

        return true;
    }

    NotificationInfo Info(StringView text) noexcept {
        NotificationInfo info(allocator);
        info.text = Text::FromValue(text);
        return info;
    }

    static Vec2 Center(const Element& element) noexcept {
        auto bounds = element.GetGeometry().WindowBounds();
        return bounds ? (bounds.Value().min + bounds.Value().max) * 0.5f : Vec2{};
    }

    bool Click(const Element& element) noexcept {
        const Vec2 point = Center(element);
        return app.RoutePointer({PointerEventType::Down, point}) &&
               app.RoutePointer({PointerEventType::Up, point});
    }

    static Box2<float> Bounds(const Element& element) noexcept {
        auto bounds = element.GetGeometry().WindowBounds();
        return bounds ? bounds.Value() : Box2<float>{};
    }

    ~NotificationBench() noexcept {
        notificationTestClipboard = nullptr;
        app.SetRoot({});
    }
};

bool NearlyEqual(float a, float b) noexcept {
    return a > b - NotificationTestTolerance && a < b + NotificationTestTolerance;
}

} // namespace

TEST(UiFramework_NotificationListStacksNewestAtBottomRight) {
    NotificationBench bench;
    REQUIRE(bench.Build());
    NotificationList& list = *bench.list;
    CHECK(NotificationList::Find(*bench.root) == &list);
    NotificationInfo first = bench.Info("First");
    first.fireAndForget = false;
    auto a = list.AddNotification(Move(first));
    REQUIRE(a);
    CHECK(NotificationList::Find(*a.Value()) == &list);
    // 나타남이 끝나면 오른쪽 아래(15, 20 떨어져)에 놓인다.
    REQUIRE(bench.Run(1.2));
    Box2<float> box = NotificationBench::Bounds(*a.Value());
    CHECK(NearlyEqual(box.max.x, 800 - NotificationListRightOffset) &&
          NearlyEqual(box.max.y, 600 - NotificationListBottomOffset));
    // 폭은 widthOverride + 안 여백(16 × 2)이다.
    CHECK(NearlyEqual(box.max.x - box.min.x, NotificationDefaultWidth + 32));
    // 새 알림이 맨 아래이고 앞의 것은 그 위 20 떨어진다.
    NotificationInfo second = bench.Info("Second");
    second.fireAndForget = false;
    auto b = list.AddNotification(Move(second));
    REQUIRE(b);
    REQUIRE(bench.Run(1.2));
    CHECK(list.Count() == 2 && list.Item(0) == a.Value().Get() && list.Item(1) == b.Value().Get());
    const Box2<float> lower = NotificationBench::Bounds(*b.Value());
    box = NotificationBench::Bounds(*a.Value());
    CHECK(NearlyEqual(lower.max.y, 600 - NotificationListBottomOffset));
    CHECK(NearlyEqual(box.max.y, lower.min.y - NotificationListBottomOffset));
    // 창 크기가 바뀌면 다시 놓인다.
    bench.area = {1000, 700};
    REQUIRE(bench.Frame(NotificationTestFrame));
    const Box2<float> moved = NotificationBench::Bounds(*b.Value());
    CHECK(NearlyEqual(moved.max.x, 1000 - NotificationListRightOffset) &&
          NearlyEqual(moved.max.y, 700 - NotificationListBottomOffset));
    // 잘못된 시간·폭은 InvalidArgument다.
    NotificationInfo bad = bench.Info("Bad");
    bad.fadeInDuration = -1;
    CHECK(list.AddNotification(Move(bad)).Error() == ErrorCode::InvalidArgument);
    CHECK(list.Count() == 2);
}

// 새 알림은 초점이 가지 않으므로 문구와 덧붙은 문구를 판독기에 알린다(53.14.5절).
TEST(UiFramework_NotificationIsAnnounced) {
    NotificationBench bench;
    REQUIRE(bench.Build());
    auto service = SharedPtr<NotificationAnnouncements>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(service && bench.app.SetAnnouncementService(service.Value()));
    REQUIRE(bench.list->AddNotification(bench.Info("Build finished")));
    NotificationInfo info = bench.Info("Saved");
    info.subText = Text::FromValue("12 assets");
    REQUIRE(bench.list->AddNotification(Move(info)));
    CHECK(service.Value()->heard.View() == "Build finished\nSaved\n12 assets\n");
}

TEST(UiFramework_NotificationFadesInExpiresAndFadesOut) {
    NotificationBench bench;
    REQUIRE(bench.Build());
    int32 faded = 0;
    auto item = bench.list->AddNotification(bench.Info("Saved"));
    REQUIRE(item);
    NotificationItem& note = *item.Value();
    note.SetOnFadedOut(Delegate<void()>::CreateLambda([&faded]() noexcept { ++faded; }));
    CHECK(note.IsTicking() && note.Opacity() == 0.0f && note.OpenRatio() == 0.0f);
    // 0.1초: 자리를 반쯤 열었고 아직 보이지 않는다(0.2초부터).
    REQUIRE(bench.Run(0.1));
    CHECK(NearlyEqual(note.OpenRatio(), 0.5f) && note.Opacity() == 0.0f);
    // 0.35초: 자리는 다 열렸고 반쯤 보인다.
    REQUIRE(bench.Run(0.25));
    CHECK(note.OpenRatio() == 1.0f && note.Opacity() > 0.3f && note.Opacity() < 0.7f);
    // 0.5초면 나타남이 끝난다.
    REQUIRE(bench.Run(0.2));
    CHECK(note.Opacity() == 1.0f && note.OpenRatio() == 1.0f && !note.IsFadingOut());
    // fadeIn + expire(1.5초)가 지나면 사라지기 시작한다(2초에 걸쳐 1 → 0).
    REQUIRE(bench.Run(1.0));
    CHECK(note.IsFadingOut());
    REQUIRE(bench.Run(1.0));
    CHECK(note.Opacity() < 0.6f && note.Opacity() > 0.4f && bench.list->Count() == 1);
    REQUIRE(bench.Run(1.2));
    // 다 사라지면 목록에서 빠지고 알린다. 타이머도 없다.
    CHECK(faded == 1 && bench.list->Count() == 0 && !note.IsTicking());
    CHECK(note.GetCompletionState() == NotificationCompletionState::None);
}

TEST(UiFramework_NotificationStatesDriveIconsButtonsAndGlow) {
    NotificationBench bench;
    REQUIRE(bench.Build());
    NotificationInfo info = bench.Info("Building lighting");
    info.fireAndForget = false;
    info.defaultState = NotificationCompletionState::Pending;
    int32 cancels = 0;
    int32 retries = 0;
    REQUIRE(info.buttons.TryPushBack(
        {.text = Text::FromValue("Cancel"),
         .onClicked = Delegate<void()>::CreateLambda([&cancels]() noexcept { ++cancels; })}));
    REQUIRE(info.buttons.TryPushBack(
        {.text = Text::FromValue("Retry"),
         .onClicked = Delegate<void()>::CreateLambda([&retries]() noexcept { ++retries; }),
         .isVisible = Delegate<bool(NotificationCompletionState)>::CreateLambda(
             [](NotificationCompletionState state) noexcept {
                 return state == NotificationCompletionState::Fail;
             }),
         .isEnabled = Delegate<bool(NotificationCompletionState)>::CreateLambda(
             [](NotificationCompletionState) noexcept { return true; })}));
    auto item = bench.list->AddNotification(Move(info));
    REQUIRE(item);
    NotificationItem& note = *item.Value();
    REQUIRE(bench.Run(1.2));
    // Pending: throbber가 돌고(타이머 유지), Cancel만 보인다.
    CHECK(note.GetCompletionState() == NotificationCompletionState::Pending);
    REQUIRE(note.ThrobberElement() && note.IconElement());
    CHECK(note.ThrobberElement()->GetVisibility() != Visibility::Collapsed && note.IsTicking());
    const float angle = note.ThrobberAngle();
    REQUIRE(bench.Frame(0.25));
    CHECK(note.ThrobberAngle() != angle);
    CHECK(note.ButtonAt(0)->GetVisibility() == Visibility::Visible &&
          note.ButtonAt(1)->GetVisibility() == Visibility::Collapsed);
    REQUIRE(bench.Click(*note.ButtonAt(0)));
    CHECK(cancels == 1);
    REQUIRE(note.IconElement()->GetStyleBrush());
    const StyleBrush pendingIcon = *note.IconElement()->GetStyleBrush();
    // Fail: 빨간 X 아이콘, throbber 숨김, Retry만 보임, glow 0.75초.
    note.SetCompletionState(NotificationCompletionState::Fail);
    REQUIRE(bench.Frame(0.1));
    CHECK(note.ThrobberElement()->GetVisibility() == Visibility::Collapsed);
    CHECK(!(*note.IconElement()->GetStyleBrush() == pendingIcon));
    CHECK(note.ButtonAt(0)->GetVisibility() == Visibility::Collapsed &&
          note.ButtonAt(1)->GetVisibility() == Visibility::Visible);
    CHECK(note.GlowAlpha() > 0.8f && note.GlowAlpha() < 1.0f);
    CHECK(note.GlowColor() == LinearColor(1, 0, 0, 1));
    REQUIRE(bench.Frame(0.1));
    REQUIRE(bench.Click(*note.ButtonAt(1)));
    CHECK(retries == 1);
    // glow가 끝나면 움직일 것이 없어 타이머를 놓는다.
    REQUIRE(bench.Run(0.8));
    CHECK(note.GlowAlpha() == 0.0f && !note.IsTicking());
    // Pulse는 다시 glow와 타이머다.
    note.Pulse(LinearColor{0, 0, 1, 1});
    REQUIRE(bench.Frame(0.1));
    CHECK(note.GlowAlpha() > 0.0f && note.IsTicking());
    // Pulse 색은 상태가 None·Pending일 때 외곽선 색이다(Fail이면 빨강이 이긴다 — UE GetGlowColor).
    note.SetCompletionState(NotificationCompletionState::Pending);
    CHECK(note.GlowColor() == LinearColor(0, 0, 1, 1));
    // Fadeout은 바로 사라지기 시작한다.
    note.Fadeout();
    REQUIRE(bench.Run(2.2));
    CHECK(bench.list->Count() == 0 && !note.IsTicking());
}

// 나타나는 동안 조금이라도 보이면 상자가 온전한 크기다 — 잘린 글자가 보이는 프레임이 없다. 나타나는
// 중에 Fadeout해도 불투명도가 튀지 않는다.
TEST(UiFramework_NotificationNeverShowsCutTextWhileAppearing) {
    NotificationBench bench;
    REQUIRE(bench.Build());
    NotificationInfo info = bench.Info("Keyboard shortcuts could not be saved to the user file");
    info.subText = Text::FromValue("IoError");
    info.fireAndForget = false;
    auto item = bench.list->AddNotification(Move(info));
    REQUIRE(item);
    NotificationItem& note = *item.Value();
    REQUIRE(note.TextElement() && note.SubTextLabel());
    constexpr double Step = 0.025;
    constexpr uint32 Steps = 24;
    uint32 partly = 0;
    for (uint32 i = 0; i < Steps; ++i) {
        REQUIRE(bench.Frame(Step));
        if (note.Opacity() <= 0.0f) {
            continue;
        }

        partly += note.Opacity() < 1.0f ? 1 : 0;
        const Box2<float> box = NotificationBench::Bounds(note);
        const Box2<float> text = NotificationBench::Bounds(*note.TextElement());
        const Box2<float> sub = NotificationBench::Bounds(*note.SubTextLabel());
        CHECK(text.max.x > text.min.x && text.min.x >= box.min.x && text.max.x <= box.max.x);
        CHECK(sub.max.y > sub.min.y && text.min.y >= box.min.y && sub.max.y <= box.max.y);
    }

    CHECK(partly > 2 && note.Opacity() == 1.0f);
    NotificationInfo second = bench.Info("Second");
    second.fireAndForget = false;
    auto early = bench.list->AddNotification(Move(second));
    REQUIRE(early);
    NotificationItem& dismissed = *early.Value();
    REQUIRE(bench.Run(0.3));
    const float shown = dismissed.Opacity();
    CHECK(shown > 0.0f && shown < 1.0f);
    dismissed.Fadeout();
    CHECK(dismissed.Opacity() == shown);
}

// FinishIntro: 시계를 올리지 않아도 나타남이 끝나 제 크기·불투명이 되고 링크를 누를 수 있다(시간을
// 기다리지 않는 self-test의 결정적 gate). 자동 사라짐 시간도 그만큼 센다.
TEST(UiFramework_NotificationFinishIntroShowsAtOnce) {
    NotificationBench bench;
    REQUIRE(bench.Build());
    NotificationInfo info = bench.Info("Saved");
    info.fireAndForget = false;
    int32 links = 0;
    info.onHyperlink = Delegate<void()>::CreateLambda([&links]() noexcept { ++links; });
    auto item = bench.list->AddNotification(Move(info));
    REQUIRE(item);
    NotificationItem& note = *item.Value();
    REQUIRE(bench.Frame(0));
    CHECK(note.Opacity() < 1.0f);
    note.FinishIntro();
    REQUIRE(bench.Frame(0));
    CHECK(note.Opacity() == 1.0f);
    REQUIRE(note.HyperlinkElement());
    const Box2<float> list = NotificationBench::Bounds(*bench.list);
    const Box2<float> link = NotificationBench::Bounds(*note.HyperlinkElement());
    CHECK(link.min.x >= list.min.x && link.max.x <= list.max.x && link.max.y <= list.max.y);
    REQUIRE(bench.Click(*note.HyperlinkElement()));
    CHECK(links == 1);
    // 두 번 불러도 같다(이미 끝났다).
    note.FinishIntro();
    CHECK(note.Opacity() == 1.0f);
}

TEST(UiFramework_NotificationHyperlinkCheckBoxAndCopy) {
    NotificationBench bench;
    REQUIRE(bench.Build());
    NotificationInfo info = bench.Info("Import finished");
    info.subText = Text::FromValue("12 assets");
    info.fireAndForget = false;
    info.useCopyToClipboard = true;
    int32 links = 0;
    CheckState checked = CheckState::Unchecked;
    info.onHyperlink = Delegate<void()>::CreateLambda([&links]() noexcept { ++links; });
    info.checkBoxText = Text::FromValue("Don't show again");
    info.onCheckBoxChanged = Delegate<void(CheckState)>::CreateLambda(
        [&checked](CheckState state) noexcept { checked = state; });
    auto item = bench.list->AddNotification(Move(info));
    REQUIRE(item);
    NotificationItem& note = *item.Value();
    REQUIRE(bench.Run(1.2));
    // 하이퍼링크 기본 글자는 "Show Log"다.
    REQUIRE(note.HyperlinkElement() && note.CheckBoxElement() && note.CopyButton());
    CHECK(note.HyperlinkElement()->GetVisibility() == Visibility::Visible &&
          note.HyperlinkElement()->GetText() == "Show Log");
    REQUIRE(bench.Click(*note.HyperlinkElement()));
    CHECK(links == 1);
    REQUIRE(bench.Click(*note.CheckBoxElement()));
    CHECK(checked == CheckState::Checked);
    // 복사는 글자와 보조 글자를 줄바꿈으로 잇는다.
    REQUIRE(bench.Click(*note.CopyButton()));
    CHECK(bench.clipboard.View() == "Import finished\n12 assets");
    // 보조 글자를 비우면 접히고, 하이퍼링크 콜백을 떼면 숨는다.
    REQUIRE(note.SetSubText({}));
    CHECK(note.SubTextLabel()->GetVisibility() == Visibility::Collapsed);
    REQUIRE(note.SetHyperlink({}, Text::FromValue("Open")));
    CHECK(note.HyperlinkElement()->GetVisibility() == Visibility::Collapsed &&
          note.HyperlinkElement()->GetText() == "Open");
    // 하이퍼링크·체크 상자가 없는 알림은 둘 다 숨거나 없다.
    auto plain = bench.list->AddNotification(bench.Info("Plain"));
    REQUIRE(plain);
    CHECK(plain.Value()->HyperlinkElement()->GetVisibility() == Visibility::Collapsed &&
          plain.Value()->CheckBoxElement() == nullptr && plain.Value()->CopyButton() == nullptr);
    CHECK(plain.Value()->SetExpireDuration(-1).Error() == ErrorCode::InvalidArgument);
}

TEST(UiFramework_NotificationEdgeTimingIconsAndButtons) {
    NotificationBench bench;
    REQUIRE(bench.Build());
    NotificationList& list = *bench.list;
    // 시간 0: fadeIn 0은 바로 보이고, fadeOut 0은 Fadeout 안에서 빠진다(raw 포인터만 쥐어도 된다).
    NotificationInfo instant = bench.Info("Instant");
    instant.fadeInDuration = 0;
    instant.fadeOutDuration = 0;
    instant.fireAndForget = false;
    REQUIRE(list.AddNotification(Move(instant)));
    NotificationItem* raw = list.Item(0);
    REQUIRE(raw);
    CHECK(raw->Opacity() == 1.0f);
    int32 faded = 0;
    raw->SetOnFadedOut(Delegate<void()>::CreateLambda([&faded]() noexcept { ++faded; }));
    raw->Fadeout();
    CHECK(faded == 1 && list.Count() == 0);
    // 나중에 부른 ExpireAndFadeout은 부른 때부터 fadeIn + expire(1.5초)다.
    NotificationInfo later = bench.Info("Later");
    later.fireAndForget = false;
    auto item = list.AddNotification(Move(later));
    REQUIRE(item);
    NotificationItem& note = *item.Value();
    REQUIRE(bench.Run(2.0));
    CHECK(!note.IsFadingOut());
    note.ExpireAndFadeout();
    REQUIRE(bench.Run(1.4));
    CHECK(!note.IsFadingOut());
    REQUIRE(bench.Run(0.2));
    CHECK(note.IsFadingOut());
    // 사라지는 중에 Fadeout은 불투명도 1에서 다시 시작한다.
    REQUIRE(bench.Run(1.0));
    CHECK(note.Opacity() < 0.8f);
    note.Fadeout();
    CHECK(note.Opacity() == 1.0f && note.IsFadingOut());
    REQUIRE(bench.Run(2.2));
    CHECK(list.Count() == 0);
    // 아이콘: Success·Fail·기본이 서로 다르고, 아이콘을 끄면 기본 그대로, throbber를 끄면 숨는다.
    NotificationInfo iconInfo = bench.Info("Icons");
    iconInfo.fireAndForget = false;
    auto icons = list.AddNotification(Move(iconInfo));
    NotificationInfo plainInfo = bench.Info("Plain icons");
    plainInfo.fireAndForget = false;
    plainInfo.useSuccessFailIcons = false;
    plainInfo.useThrobber = false;
    plainInfo.defaultState = NotificationCompletionState::Pending;
    auto plain = list.AddNotification(Move(plainInfo));
    REQUIRE(icons && plain);
    const StyleBrush base = *icons.Value()->IconElement()->GetStyleBrush();
    icons.Value()->SetCompletionState(NotificationCompletionState::Success);
    const StyleBrush success = *icons.Value()->IconElement()->GetStyleBrush();
    CHECK(icons.Value()->GlowColor() == LinearColor(0, 1, 0, 1));
    icons.Value()->SetCompletionState(NotificationCompletionState::Fail);
    const StyleBrush fail = *icons.Value()->IconElement()->GetStyleBrush();
    CHECK(!(base == success) && !(success == fail) && !(base == fail));
    CHECK(plain.Value()->ThrobberElement()->GetVisibility() == Visibility::Collapsed);
    plain.Value()->SetCompletionState(NotificationCompletionState::Success);
    CHECK(*plain.Value()->IconElement()->GetStyleBrush() == base);
    // 단추: visibleIn None·Success, 늘 보임(빈 visibleIn), isEnabled(외부 조건 — RefreshButtons).
    bool allowed = false;
    NotificationInfo buttonsInfo = bench.Info("Buttons");
    buttonsInfo.fireAndForget = false;
    REQUIRE(buttonsInfo.buttons.TryPushBack(
        {.text = Text::FromValue("None"), .visibleIn = NotificationCompletionState::None}));
    REQUIRE(buttonsInfo.buttons.TryPushBack(
        {.text = Text::FromValue("Done"), .visibleIn = NotificationCompletionState::Success}));
    REQUIRE(buttonsInfo.buttons.TryPushBack(
        {.text = Text::FromValue("Always"),
         .visibleIn = {},
         .isEnabled = Delegate<bool(NotificationCompletionState)>::CreateLambda(
             [&allowed](NotificationCompletionState) noexcept { return allowed; })}));
    auto buttons = list.AddNotification(Move(buttonsInfo));
    REQUIRE(buttons);
    NotificationItem& b = *buttons.Value();
    CHECK(b.ButtonAt(0)->GetVisibility() == Visibility::Visible &&
          b.ButtonAt(1)->GetVisibility() == Visibility::Collapsed &&
          b.ButtonAt(2)->GetVisibility() == Visibility::Visible && !b.ButtonAt(2)->IsEnabled());
    allowed = true;
    b.RefreshButtons();
    CHECK(b.ButtonAt(2)->IsEnabled());
    b.SetCompletionState(NotificationCompletionState::Success);
    CHECK(b.ButtonAt(0)->GetVisibility() == Visibility::Collapsed &&
          b.ButtonAt(1)->GetVisibility() == Visibility::Visible);
}

TEST(UiFramework_NotificationTextsFollowTheHostLanguage) {
    // 공급자는 bench의 Application보다 오래 산다(먼저 선언).
    SystemAllocator providerAllocator;
    SwitchingTextContextProvider provider(providerAllocator);
    NotificationBench bench;
    REQUIRE(bench.Build());
    bench.app.SetTextContextProvider(&provider);
    NotificationInfo info(bench.allocator);
    info.text = NotificationText(NotificationTitleId, NotificationTitleSource);
    info.subText = NotificationText(NotificationSubId, NotificationSubSource);
    info.hyperlinkText = NotificationText(NotificationLinkId, NotificationLinkSource);
    info.onHyperlink = Delegate<void()>::CreateLambda([]() noexcept {});
    info.useCopyToClipboard = true;
    info.fireAndForget = false;
    auto added = bench.list->AddNotification(Move(info));
    REQUIRE(added);
    NotificationItem& note = *added.Value();
    REQUIRE(bench.Run(1.2));
    CHECK(note.TextElement()->GetText() == StringView(NotificationTitleSource));

    // 언어가 바뀌면 다시 짓지 않아도 글자·보조 글자·링크가 새 언어로 풀리고, 복사는 복사할 때 그
    // 창의 언어로 푼다.
    provider.Set(NotificationGermanContext());
    REQUIRE(bench.Frame(NotificationTestFrame));
    CHECK(note.TextElement()->GetText() == StringView(NotificationTitleGerman));
    CHECK(note.SubTextLabel()->GetText() == StringView(NotificationSubGerman));
    CHECK(note.HyperlinkElement()->GetText() == StringView(NotificationLinkGerman));
    REQUIRE(bench.Click(*note.CopyButton()));
    CHECK(bench.clipboard.View() == "Import fertig\n12 Assets");

    // 빈 보조 글자는 접히고 복사에서 빠진다.
    REQUIRE(note.SetSubText(Text()));
    REQUIRE(bench.Frame(NotificationTestFrame));
    CHECK(note.SubTextLabel()->GetVisibility() == Visibility::Collapsed);
    REQUIRE(bench.Click(*note.CopyButton()));
    CHECK(bench.clipboard.View() == StringView(NotificationTitleGerman));
}

TEST(UiFramework_NotificationWidthWrapCopyAndLifetime) {
    NotificationBench bench;
    REQUIRE(bench.Build());
    NotificationList& list = *bench.list;
    // 폭 0은 내용 폭(짧은 글자 — 352보다 좁다), 270은 긴 글자를 줄바꿈한다.
    NotificationInfo narrow = bench.Info("Hi");
    narrow.fireAndForget = false;
    narrow.widthOverride = 0;
    NotificationInfo wrapped =
        bench.Info("A notification text that is long enough to wrap onto more than one line");
    wrapped.fireAndForget = false;
    wrapped.widthOverride = 270;
    wrapped.useCopyToClipboard = true;
    auto a = list.AddNotification(Move(narrow));
    auto b = list.AddNotification(Move(wrapped));
    REQUIRE(a && b);
    REQUIRE(bench.Run(1.2));
    const Box2<float> box = NotificationBench::Bounds(*a.Value());
    CHECK(box.max.x - box.min.x < NotificationDefaultWidth);
    const float line = a.Value()->TextElement()->GetDesiredSize().y;
    CHECK(b.Value()->TextElement()->GetDesiredSize().y > line * 1.5f);
    // SetText 뒤 복사는 새 글자다.
    REQUIRE(b.Value()->SetText(Text::FromValue("Renamed")));
    REQUIRE(bench.Frame(NotificationTestFrame));
    REQUIRE(bench.Click(*b.Value()->CopyButton()));
    CHECK(bench.clipboard.View() == "Renamed");
    // 창 위로 넘친 알림은 숨는다.
    bench.area = {800, 120};
    REQUIRE(bench.Frame(NotificationTestFrame));
    CHECK(a.Value()->GetVisibility() == Visibility::Hidden &&
          b.Value()->GetVisibility() == Visibility::Visible);
    // 목록이 사라져도 쥔 알림은 안전하다(끊겨 움직이지 않는다).
    SharedPtr<NotificationItem> kept = b.Value();
    bench.app.SetNotificationList({});
    CHECK(NotificationList::Find(*bench.root) == nullptr);
    REQUIRE(bench.root->RemoveChild(*bench.list));
    bench.list.Reset();
    a.Value().Reset();
    b.Value().Reset();
    kept->SetCompletionState(NotificationCompletionState::Success);
    kept->Fadeout();
    CHECK(!kept->IsTicking());
    // 창 Application에 붙지 않은 목록은 알림을 받지 않는다. 구성 오류.
    auto lone = SharedPtr<NotificationList>::TryMake(bench.allocator, bench.allocator, bench.shaper,
                                                     Platform{});
    REQUIRE(lone);
    CHECK(lone.Value()->AddNotification(bench.Info("Lost")).Error() == ErrorCode::NotReady);
    CHECK(lone.Value()->Count() == 0 && NotificationList::Find(*lone.Value()) == nullptr);
    auto direct = SharedPtr<NotificationItem>::TryMake(bench.allocator, bench.allocator,
                                                       SharedPtr<TextShaper>{}, Platform{});
    REQUIRE(direct);
    CHECK(direct.Value()->Construct(bench.Info("No shaper")).Error() == ErrorCode::NotReady);
    auto twice = SharedPtr<NotificationItem>::TryMake(bench.allocator, bench.allocator,
                                                      bench.shaper, Platform{});
    REQUIRE(twice && twice.Value()->Construct(bench.Info("Once")));
    CHECK(twice.Value()->Construct(bench.Info("Twice")).Error() == ErrorCode::AlreadyExists);
}

// 칸 테마 값(Docs/Design/UiToolkit 42.7절 UWS2b): "Notification.*" 키를 바꾸면 바탕 여백·칸 간격·
// 단추 간격이, "NotificationList.*"는 쌓기 자리가, "SimpleButton"은 복사 단추 스타일이 따른다.
TEST(UiFramework_NotificationSpacingFollowsTheme) {
    NotificationBench bench;
    REQUIRE(bench.Build());
    auto registry = CreateStandardStyleRegistry(bench.allocator);
    REQUIRE(registry);
    bench.app.SetStyleRegistry(registry.Value());
    StyleSet* core = registry.Value()->FindSet(CoreStyleName).Get();
    REQUIRE(core);
    NotificationInfo info = bench.Info("Building lighting");
    info.subText = Text::FromValue("Step 2");
    info.fireAndForget = false;
    // 상태 단추(visibleIn 없음)는 Pending에서 보인다.
    info.defaultState = NotificationCompletionState::Pending;
    info.useCopyToClipboard = true;
    REQUIRE(info.buttons.TryPushBack({.text = Text::FromValue("Cancel")}));
    REQUIRE(info.buttons.TryPushBack({.text = Text::FromValue("Retry")}));
    auto item = bench.list->AddNotification(Move(info));
    REQUIRE(item);
    NotificationItem& note = *item.Value();
    REQUIRE(bench.Run(0.6));
    const auto measure = [&]() noexcept {
        const Box2<float> box = NotificationBench::Bounds(note);
        return Vec4{NotificationBench::Bounds(*note.TextElement()).min.x - box.min.x,
                    NotificationBench::Bounds(*note.SubTextLabel()).min.y -
                        NotificationBench::Bounds(*note.TextElement()).min.y,
                    NotificationBench::Bounds(*note.ButtonAt(1)).min.x -
                        NotificationBench::Bounds(*note.ButtonAt(0)).min.x,
                    box.max.x};
    };
    // 세로 값: 바탕 위 → 글자, 보조 글자 아래 → 단추 줄, 바탕 아래 끝이다.
    const auto measureRows = [&]() noexcept {
        const Box2<float> box = NotificationBench::Bounds(note);
        return Vec3{NotificationBench::Bounds(*note.TextElement()).min.y - box.min.y,
                    NotificationBench::Bounds(*note.ButtonAt(0)).min.y -
                        NotificationBench::Bounds(*note.SubTextLabel()).max.y,
                    box.max.y};
    };
    // 그린 바탕 상자 중 반경이 radius인 것이 있는지 본다.
    const auto paintsRadius = [&](float radius) noexcept {
        auto cache = bench.app.UpdatePaintCache(Geometry::Root(bench.area, {}), 1);
        if (!cache) {
            return false;
        }

        for (const PaintBox& box : cache.Value()->List().Boxes()) {
            if (box.roundedBox && box.cornerRadius == Vec4(radius, radius, radius, radius)) {
                return true;
            }
        }

        return false;
    };
    const Vec4 before = measure();
    const Vec3 rowsBefore = measureRows();
    CHECK(NearlyEqual(before.w, 800 - NotificationListRightOffset) && before.z > 0);
    CHECK(paintsRadius(NotificationCornerRadius));
    CHECK(note.CopyButton()->GetStyle() == SimpleButtonStyle());
    const Vec4 padding = DefaultMetricValue(NotificationPaddingMetric);
    REQUIRE(core->Set<Vec4>(NotificationPaddingMetric.name,
                            Vec4(padding.x + 4, padding.y + 1, padding.z + 4, padding.w + 1)));
    REQUIRE(core->Set<float>(NotificationColumnGapMetric.name, NotificationColumnGap + 3));
    REQUIRE(core->Set<float>(NotificationRowGapMetric.name, NotificationRowGap + 2));
    REQUIRE(core->Set<float>(NotificationButtonGapMetric.name,
                             DefaultMetricValue(NotificationButtonGapMetric) + 2));
    REQUIRE(core->Set<float>(NotificationListRightOffsetMetric.name, 25.0f));
    REQUIRE(core->Set<float>(NotificationRowBottomPaddingMetric.name,
                             DefaultMetricValue(NotificationRowBottomPaddingMetric) + 1));
    REQUIRE(core->Set<float>(NotificationButtonRowGapMetric.name, NotificationButtonRowGap + 2));
    REQUIRE(core->Set<float>(NotificationListBottomOffsetMetric.name,
                             NotificationListBottomOffset + 10));
    REQUIRE(core->Set<float>(NotificationCornerRadiusMetric.name, 9.0f));
    REQUIRE(bench.Frame(0));
    const Vec4 after = measure();
    const Vec3 rowsAfter = measureRows();
    // 바탕 위 여백 +1, 보조 글자 아래 여백 +1·단추 줄 앞 간격 +2, 목록 아래 띄움 +10이다.
    CHECK(NearlyEqual(rowsAfter.x, rowsBefore.x + 1));
    CHECK(NearlyEqual(rowsAfter.y, rowsBefore.y + 3));
    CHECK(NearlyEqual(rowsAfter.z, rowsBefore.z - 10));
    CHECK(paintsRadius(9.0f));
    // 글자 칸 = 바탕 왼쪽 여백 + 아이콘 칸 + 칸 간격이라 +4 +3이다.
    CHECK(NearlyEqual(after.x, before.x + 7));
    CHECK(NearlyEqual(after.y, before.y + 2));
    CHECK(NearlyEqual(after.z, before.z + 2));
    CHECK(NearlyEqual(after.w, 800 - 25.0f));
    // 복사 단추는 활성 "SimpleButton"을 따른다(제목 줄 높이가 바뀌므로 따로 본다).
    ButtonStyle simple = SimpleButtonStyle();
    simple.normalPadding = {7, 7, 7, 7};
    REQUIRE(core->Set<ButtonStyle>(SimpleButtonStyleName, simple));
    REQUIRE(bench.Frame(0));
    CHECK(note.CopyButton()->GetStyle().normalPadding == Vec4(7, 7, 7, 7));
}

} // namespace rocks::ui

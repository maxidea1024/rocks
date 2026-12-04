#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Localization/Text.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Controls/CheckState.h>
#include <UiFramework/Notifications/NotificationButtonInfo.h>
#include <UiFramework/Notifications/NotificationCompletionState.h>

namespace rocks::ui {

// UE FNotificationInfo 기본값이다(SNotificationList.h — 41.2절).
inline constexpr float NotificationDefaultFadeIn = 0.5f;
inline constexpr float NotificationDefaultFadeOut = 2.0f;
inline constexpr float NotificationDefaultExpire = 1.0f;
inline constexpr float NotificationDefaultWidth = 320.0f;

// 알림 하나의 내용과 동작이다(Docs/Design/UiToolkit 41.2절 — UE FNotificationInfo). 값은 목록이
// 가져간다(Move).
//
// 사용 예:
//   NotificationInfo info(allocator);
//   info.text = Loc("Build.Started", "Building lighting...");
//   info.fireAndForget = false;
//   info.defaultState = NotificationCompletionState::Pending;
//   auto item = list->AddNotification(Move(info));
struct NotificationInfo {
    explicit NotificationInfo(Allocator& allocator) noexcept : buttons(allocator) {
    }

    // 굵은 글자다(UE NotificationList.FontBold — Bold 12).
    Text text{};
    // 보조 글자다(비면 접힌다).
    Text subText{};
    // 32×32 아이콘이다(비우면 Rocks 로고 — UE UnrealCircle.Thick).
    VectorImageKey image{};
    float fadeInDuration = NotificationDefaultFadeIn;
    float fadeOutDuration = NotificationDefaultFadeOut;
    float expireDuration = NotificationDefaultExpire;
    bool useThrobber = true;
    bool useSuccessFailIcons = true;
    bool useCopyToClipboard = false;
    // 아이콘 + 글자 열의 폭이다(0이면 내용 폭 — 글자 줄바꿈 없음).
    float widthOverride = NotificationDefaultWidth;
    // 참이면 더하자마자 ExpireAndFadeout이다.
    bool fireAndForget = true;
    NotificationCompletionState defaultState = NotificationCompletionState::None;
    Array<NotificationButtonInfo> buttons;
    // onCheckBoxChanged가 묶였을 때만 체크 상자가 보인다.
    Text checkBoxText{};
    CheckState checkBoxState = CheckState::Unchecked;
    Delegate<void(CheckState)> onCheckBoxChanged{};
    // onHyperlink가 묶였을 때만 하이퍼링크가 보인다. 글자가 비면 "Show Log"다(UE 기본).
    Text hyperlinkText{};
    Delegate<void()> onHyperlink{};
};

} // namespace rocks::ui

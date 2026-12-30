#pragma once

#include <Core/Containers/Array.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::ui {

class NotificationItem;
class TextShaper;

// 창 하나의 알림 목록이다(Docs/Design/UiToolkit 41.2절 — UE FSlateNotificationManager·
// SNotificationList). 앱이 창 루트 Overlay 맨 위에 두고 Application::SetNotificationList로 단다.
// 알림은 창 오른쪽 아래에서 위로 쌓이고 새 알림이 맨 아래다. 목록 자신은 입력을 받지 않는다(알림
// 상자만 받는다).
//
// 사용 예:
//   auto list = SharedPtr<NotificationList>::TryMake(allocator, allocator, shaper, platform);
//   auto placed = root->TryAddSlot(list.Value(), 1);   // 창 내용 위(맨 위 z)
//   app.SetNotificationList(list.Value());
//   ...
//   if (NotificationList* notifications = NotificationList::Find(*this)) {
//       NotificationInfo info(allocator);
//       info.text = Loc("Asset.Saved", "Asset saved");
//       auto item = notifications->AddNotification(Move(info));
//   }
//
// 수명: allocator·shaper는 목록보다 오래 산다. 알림 콜백은 알림이 살아 있는 동안 불린다. 목록이
// 사라지면 남은 알림은 목록에서 끊긴다(NotificationItem 수명).
class ROCKS_UIFRAMEWORK_API NotificationList final : public Element {
    ROCKS_UI_ELEMENT(NotificationList, Element)

public:
    NotificationList(Allocator& allocator, SharedPtr<TextShaper> shaper,
                     Platform platform) noexcept;
    ~NotificationList() noexcept override;

    // 알림을 만들어 맨 아래에 더하고 나타나기 시작한다(fireAndForget이면 ExpireAndFadeout,
    // defaultState가 None이 아니면 그 상태). 목록이 창 Application 트리에 붙지 않았으면 NotReady,
    // 내용 오류는 NotificationItem::Construct의 오류다.
    Result<SharedPtr<NotificationItem>> AddNotification(NotificationInfo&& info) noexcept;
    usize Count() const noexcept;
    // index번째(위에서부터 — 오래된 것이 0) 알림이다(범위 밖이면 nullptr).
    NotificationItem* Item(usize index) const noexcept;
    // element가 붙은 창의 Application에 단 목록이다(없으면 nullptr — UE
    // FSlateNotificationManager::Get).
    static NotificationList* Find(const Element& element) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

protected:
    // 쌓기 여백(테마 키 "NotificationList.RightOffset"·"NotificationList.BottomOffset" — UE
    // NotificationManagerConstants::NotificationOffset 오른쪽 15, 아래·알림 사이 20)을 받는다.
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    friend class NotificationItem;
    // 사라짐이 끝난 알림을 뺀다(알림이 부른다).
    void Remove(NotificationItem& item) noexcept;

    Allocator& allocator_;
    float rightOffset_ = DefaultMetricValue(NotificationListRightOffsetMetric);
    float bottomOffset_ = DefaultMetricValue(NotificationListBottomOffsetMetric);
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    Array<SharedPtr<NotificationItem>> items_;
};

} // namespace rocks::ui

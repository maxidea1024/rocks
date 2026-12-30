#include <UiFramework/Notifications/NotificationList.h>

#include <Core/Diagnostics/Log.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Notifications/NotificationItem.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogNotificationList{"UiFramework.NotificationList"};

} // namespace

NotificationList::NotificationList(Allocator& allocator, SharedPtr<TextShaper> shaper,
                                   Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      items_(allocator) {
    // 목록 자신은 입력을 받지 않는다 — 알림 상자만 받는다.
    SetVisibility(Visibility::SelfHitTestInvisible);
}

NotificationList::~NotificationList() noexcept {
    // 쥐고 있던 쪽이 남은 알림은 목록에서 끊는다(목록 포인터·타이머 — UE MyList는 TWeakPtr).
    for (const SharedPtr<NotificationItem>& item : items_) {
        item->Detach();
    }
}

Result<SharedPtr<NotificationItem>>
NotificationList::AddNotification(NotificationInfo&& info) noexcept {
    // 창 Application에 붙은 목록만 알림을 움직일 수 있다(아니면 보이지도 사라지지도 않는다).
    const Application* app = Application::Find(*this);
    if (!app) {
        return Result<SharedPtr<NotificationItem>>::Failure(ErrorCode::NotReady);
    }

    const bool fireAndForget = info.fireAndForget;
    const Text text = info.text.Clone();
    const Text subText = info.subText.Clone();
    const NotificationCompletionState state = info.defaultState;
    auto item = SharedPtr<NotificationItem>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!item) {
        return Result<SharedPtr<NotificationItem>>::Failure(item.Error());
    }

    auto built = item.Value()->Construct(Move(info));
    if (built) {
        built = items_.TryPushBack(item.Value());
    }

    if (built) {
        built = TryAddChild(item.Value());
        if (!built) {
            if (auto popped = items_.TryPopBack(); !popped) {
                Log::Error(LogNotificationList, "A notification could not be taken back");
            }
        }
    }

    if (!built) {
        return Result<SharedPtr<NotificationItem>>::Failure(built.Error());
    }

    // 나타남을 시작하고(UE Fadein), fireAndForget이면 자동으로 사라지며, 기본 상태를 준다.
    item.Value()->FadeIn(*this);
    if (fireAndForget) {
        item.Value()->ExpireAndFadeout();
    }

    if (state != NotificationCompletionState::None) {
        item.Value()->SetCompletionState(state);
    }

    InvalidateLayout();
    // 초점이 가지 않으므로 화면 판독기에는 따로 알린다(53.14.5절).
    app->Announce(text);
    app->Announce(subText);
    return Result<SharedPtr<NotificationItem>>::Success(item.Value());
}

void NotificationList::Remove(NotificationItem& item) noexcept {
    for (usize i = 0; i < items_.Size(); ++i) {
        if (items_[i].Get() == &item) {
            if (!RemoveChild(item)) {
                Log::Error(LogNotificationList, "A faded notification could not leave the list");
            }

            if (auto removed = items_.TryRemoveAt(i); !removed) {
                Log::Error(LogNotificationList, "A faded notification could not be dropped");
            }

            InvalidateLayout();
            return;
        }
    }

    Log::Error(LogNotificationList, "A faded notification was not in its list");
}

usize NotificationList::Count() const noexcept {
    return items_.Size();
}

NotificationItem* NotificationList::Item(usize index) const noexcept {
    return index < items_.Size() ? items_[index].Get() : nullptr;
}

NotificationList* NotificationList::Find(const Element& element) noexcept {
    const Application* app = Application::Find(element);
    return app ? app->GetNotificationList() : nullptr;
}

void NotificationList::ApplyStyles(const UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    const float right = host.Metric(NotificationListRightOffsetMetric);
    const float bottom = host.Metric(NotificationListBottomOffsetMetric);
    if (right != rightOffset_ || bottom != bottomOffset_) {
        rightOffset_ = right;
        bottomOffset_ = bottom;
        InvalidateArrangement();
    }
}

Vec2 NotificationList::ComputeDesiredSize(float) const noexcept {
    // 창을 채우는 층이다(원하는 크기 없음 — 부모 Overlay가 창 크기를 준다).
    return {};
}

Result<void> NotificationList::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    // 오른쪽 아래 모서리에서 위로 쌓는다. 새 알림(끝)이 맨 아래이고 알림 사이는 20이다(UE
    // FRegionalNotificationList::Arrange — StackOffset은 크기와 상관없이 알림마다 20). 창 위로
    // 넘친 알림은 숨긴다(UE: 자리가 작업 영역 밖이면 HideWindow).
    Vec2 anchor{geometry.size.x - rightOffset_, geometry.size.y - bottomOffset_};
    for (usize i = items_.Size(); i > 0; --i) {
        NotificationItem& item = *items_[i - 1];
        const Vec2 size = item.GetDesiredSize();
        const Vec2 position{anchor.x - size.x, anchor.y - size.y};
        item.SetVisibility(position.y < 0 ? Visibility::Hidden : Visibility::Visible);
        auto arranged = item.ArrangeIfNeeded(
            geometry.MakeChild(size, {1, 0, 0, 1, position.x, position.y}, {}, {}));
        if (!arranged) {
            return arranged;
        }

        anchor.y -= size.y + bottomOffset_;
    }

    return Result<void>::Success();
}

} // namespace rocks::ui

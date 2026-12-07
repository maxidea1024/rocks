#pragma once

#include "../GalleryGrid.h"
#include "../GalleryParts.h"

#include <Core/Memory/SharedPtr.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Text/TextLabel.h>

// 갤러리 Editor Parts 탭 "Notifications" 묶음이다(Docs/Design/UiToolkit 41.2절 5번). 단추로 창
// 알림을 띄운다:
// - Info: 1초 뒤 사라지는 알림(UE 기본값).
// - Pending: throbber 알림 — 안의 Complete(Success 뒤 사라짐)·Fail, 실패 뒤 Retry(다시 Pending)·
//   Dismiss.
// - Details: 보조 글자·하이퍼링크(Show Log)·체크 상자(Don't show again)·복사 단추.
// - Manual: 사라지지 않는 알림 — Dismiss로 Fadeout.
// 아래 상태 글자에 마지막 사건을 남긴다. 알림은 창 Application에 단 목록에 뜬다(없으면 경고).
namespace rocks::ui::gallery {

// 견본 알림 단추가 하는 일이다.
enum class NotificationAction : uint8 {
    Complete,
    Fail,
    Retry,
    Dismiss
};

class NotificationsSample {
public:
    NotificationsSample(GalleryContext& context, SharedPtr<TextShaper> shaper) noexcept;
    NotificationsSample(const NotificationsSample&) = delete;
    NotificationsSample& operator=(const NotificationsSample&) = delete;

    // 행 하나를 grid에 더한다(한 번만).
    Result<void> Build(GalleryGrid& grid) noexcept;
    // 스냅샷용으로 Details·Pending·Info를 차례로 띄운다(--snapshot — 41.2절).
    void ShowSnapshotSet() noexcept;
    // 시험: 띄우기 단추, 마지막으로 띄운 Pending·Manual 알림(없으면 nullptr), 상태 글자.
    Button* InfoButton() const noexcept;
    Button* PendingButton() const noexcept;
    Button* DetailsButton() const noexcept;
    Button* ManualButton() const noexcept;
    NotificationItem* PendingItem() const noexcept;
    NotificationItem* ManualItem() const noexcept;
    StringView Status() const noexcept;

private:
    Result<SharedPtr<NotificationItem>> Show(const Element& source,
                                             NotificationInfo&& info) noexcept;
    void ShowInfo() noexcept;
    void ShowPending() noexcept;
    void ShowDetails() noexcept;
    void ShowManual() noexcept;
    void SetStatus(StringView text) noexcept;
    void Act(const WeakPtr<NotificationItem>& target, NotificationAction action,
             StringView event) noexcept;
    Delegate<void()> MakeAction(const SharedPtr<WeakPtr<NotificationItem>>& target,
                                NotificationAction action, StringView event) noexcept;

    GalleryContext& context_;
    SharedPtr<TextShaper> shaper_;
    SharedPtr<Button> info_;
    SharedPtr<Button> pending_;
    SharedPtr<Button> details_;
    SharedPtr<Button> manual_;
    SharedPtr<TextLabel> status_;
    String statusText_;
    WeakPtr<NotificationItem> pendingItem_;
    WeakPtr<NotificationItem> manualItem_;
};

} // namespace rocks::ui::gallery

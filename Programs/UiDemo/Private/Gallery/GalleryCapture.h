#pragma once

#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Text/FontText.h>

// 갤러리 탭 캡처다(Docs/Design/UiToolkit 16.8절 `--snapshot`). tabs의 탭을 하나씩 앞에 띄워 그리고
// Saved/UiDemo/Gallery-<탭>.ppm으로 쓴다. 사람이 UE 갤러리와 나란히 비교하는 자료다.
namespace rocks::ui::gallery {

// renderer로 오프스크린 렌더 타깃에 그리고 화면 읽기로 받는다(Docs/Design/UiToolkit 18.5절). font는
// 배율 층(확대 견본)이 다시 래스터한 글리프를 그리기 전에 올린다.
Result<void> CaptureGallery(Allocator& allocator, UiRenderer& renderer,
                            const SharedPtr<DockManager>& area, VectorImageAtlas& icons,
                            FontText& font, Span<const StringView> tabs, uint32 width,
                            uint32 height) noexcept;

// 알림 장면을 찍는다(Docs/Design/UiToolkit 41.2절 — Saved/UiDemo/Gallery-Notifications.ppm). tab을
// 앞에 띄우고 창처럼 notifications를 맨 위에 둔 뒤 show(견본 알림 띄우기)를 부르고, 나타남이 끝날
// 때까지(NotificationCaptureSeconds) 수동 시계로 프레임을 돌려 그린다.
inline constexpr double NotificationCaptureSeconds = 0.8;
Result<void> CaptureNotifications(Allocator& allocator, UiRenderer& renderer,
                                  const SharedPtr<DockManager>& area, VectorImageAtlas& icons,
                                  FontText& font, StringView tab,
                                  const SharedPtr<NotificationList>& notifications,
                                  Delegate<void()>&& show, uint32 width, uint32 height) noexcept;

} // namespace rocks::ui::gallery

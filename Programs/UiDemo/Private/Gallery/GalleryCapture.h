#pragma once

#include <ToolElements/Docking/DockManager.h>
#include <UiCore/StyleRegistry.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Text/FontText.h>

namespace rocks::ui {

class Application;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

// 갤러리 탭 캡처다(Docs/Design/UiToolkit 16.8절 `--snapshot`). tabs의 탭을 하나씩 앞에 띄워 그리고
// Saved/UiDemo/Gallery-<탭>.ppm으로 쓴다. 사람이 UE 갤러리와 나란히 비교하는 자료다.
namespace rocks::ui::gallery {

class GalleryMaterials;

// renderer로 오프스크린 렌더 타깃에 그리고 화면 읽기로 받는다(Docs/Design/UiToolkit 18.5절). font는
// 배율 층(확대 견본)이 다시 래스터한 글리프를 그리기 전에 올린다. styles가 있으면 캡처 앱에 붙인다
// (`--density=` — 42.7절 UWS5, 없으면 부품 내장 기본값). materials가 읽혔으면 그 에셋 brush
// 해석기를 캡처 앱에 달고, 탭마다 배치 → SettleAssets → 다시 배치 뒤 찍는다(41.16절 10항 — 읽기가
// 상한 안에 끝나지 않으면 그 오류다).
Result<void> CaptureGallery(Allocator& allocator, UiRenderer& renderer,
                            const SharedPtr<DockManager>& area, VectorImageAtlas& icons,
                            FontText& font, Span<const StringView> tabs, uint32 width,
                            uint32 height, const SharedPtr<StyleRegistry>& styles = {},
                            GalleryMaterials* materials = nullptr) noexcept;

// 알림 장면을 찍는다(Docs/Design/UiToolkit 41.2절 — Saved/UiDemo/Gallery-Notifications.ppm). tab을
// 앞에 띄우고 창처럼 notifications를 맨 위에 둔 뒤 show(견본 알림 띄우기)를 부르고, 나타남이 끝날
// 때까지(NotificationCaptureSeconds) 수동 시계로 프레임을 돌려 그린다.
inline constexpr double NotificationCaptureSeconds = 0.8;
Result<void> CaptureNotifications(Allocator& allocator, UiRenderer& renderer,
                                  const SharedPtr<DockManager>& area, VectorImageAtlas& icons,
                                  FontText& font, StringView tab,
                                  const SharedPtr<NotificationList>& notifications,
                                  Delegate<void()>&& show, uint32 width, uint32 height) noexcept;

// 요소 하나를 제 원하는 크기로 찍는다(Docs/Design/UiToolkit 41.3절 — 내용에 맞춘 모달 창 내용,
// Saved/UiDemo/<name>). 넓은 한도(ElementCaptureMeasureExtent)로 한 번 재고 그 크기(올림)로 그린다.
// 원하는 크기가 0이거나 한도를 넘으면 InvalidArgument다.
inline constexpr float ElementCaptureMeasureExtent = 2048.0f;
Result<void> CaptureElement(Allocator& allocator, UiRenderer& renderer,
                            const SharedPtr<Element>& element, VectorImageAtlas& icons,
                            FontText& font, StringView name) noexcept;

// 키 보기 견본이다(Docs/Design/Localization 7.8절): root 아래에서 중심이 viewport 안에 보이는 첫
// 코드 문구 레이블(Loc 하나로 묶인 TextLabel — BoundText의 키가 있다)이다. 없으면 null이다.
TextLabel* FindKeyViewSample(Element& root, Vec2 viewport) noexcept;

// tabs를 차례로 area 앞에 띄우고(app 루트 아래, viewport 크기로 배치) 처음 보이는
// FindKeyViewSample 레이블을 돌려준다. 그 탭이 앞에 남는다. 탭을 띄우거나 배치하지 못하면 그
// 오류, 어느 탭에도 견본이 없으면 NotFound다.
Result<TextLabel*> ShowKeyViewSample(Application& app, DockManager& area,
                                     Span<const StringView> tabs, Vec2 viewport) noexcept;

// 사용자 0의 포인터를 point로 옮기고 Ctrl+Alt+K를 눌렀다 뗀다. K를 누군가 소비했으면 참이다.
bool PressTextKeyViewer(Application& app, Vec2 point) noexcept;

// 키 보기 장면을 찍는다(Docs/Design/Localization 7.8절 — Saved/UiDemo/Gallery-TextKeyViewer.ppm).
// ShowKeyViewSample로 tabs 중 견본이 보이는 탭을 띄우고 shaper로 TextKeyViewer를 단 뒤 그 레이블
// 위에서 단축키를 눌러 연 툴팁을 그린다. 견본이 없거나 툴팁이 열리지 않으면 NotFound다.
Result<void> CaptureTextKeyViewer(Allocator& allocator, UiRenderer& renderer,
                                  const SharedPtr<DockManager>& area, VectorImageAtlas& icons,
                                  FontText& font, Span<const StringView> tabs,
                                  const SharedPtr<TextShaper>& shaper, uint32 width,
                                  uint32 height) noexcept;

} // namespace rocks::ui::gallery

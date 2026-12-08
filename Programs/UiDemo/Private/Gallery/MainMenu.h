#pragma once

#include "GalleryParts.h"

#include <PlatformWindow/Window.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Menus/MenuBar.h>

namespace rocks::ui::gallery {

// 갤러리 창 주 메뉴를 만든다(Docs/Design/UiToolkit 9.1절 UW7c). File·Edit·View·Help를 제목 막대
// 왼쪽에 둔다. 명령은 갤러리 명령 목록에 정의·연결되어 단축키(Ctrl+S 등)로도 실행된다. 데모 명령은
// 실행을 로그로 남기고, Exit·Enable Fullscreen은 실제 창 동작을 한다. View의 탭 항목은 그 탭을
// 앞으로 가져온다(라디오 — 지금 앞에 있는 탭). layoutDock은 View 메뉴가 Layout 탭 안쪽 탭을 열
// 영역이다. openProjectSettings가 가리키는 delegate가 View > Project Settings...에서 불리며(비어
// 있으면 아무것도 안 한다) 메뉴 막대보다 오래 살아야 한다.
// definitions·commands(바인딩은 commands가 가리킨다)·window·area는 메뉴 막대보다 오래 살아야 한다.
// 할당·명령 등록 실패는 그 오류다.
Result<SharedPtr<MenuBar>> BuildMainMenu(GalleryContext& context, Application& app,
                                         CommandSet& definitions, CommandList& commands,
                                         platform::Window& window,
                                         const SharedPtr<DockManager>& area,
                                         const SharedPtr<DockManager>& layoutDock,
                                         Delegate<void()>* openProjectSettings) noexcept;

// 갤러리 밀도를 바꾼다(Docs/Design/UiToolkit 42.7절 UWS5 — View > Density). app의 스타일 등록부를
// density 프리셋으로 다시 만들고(RebuildStandardStyles — 등록부를 함께 쓰는 모든 창이 따른다)
// context.density에 남긴다. 등록부가 없으면 NotReady, 다시 만들기 오류는 그 오류이고 밀도는
// 그대로다.
Result<void> ApplyGalleryDensity(GalleryContext& context, Application& app,
                                 StyleDensity density) noexcept;

} // namespace rocks::ui::gallery

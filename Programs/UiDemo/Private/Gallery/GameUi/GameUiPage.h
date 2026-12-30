#pragma once

#include "GalleryWidgetHost.h"

#include "../GalleryGrid.h"
#include "../GalleryParts.h"

#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/Slider.h>
#include <UiScreens/ScreenContainer.h>
#include <UiScreens/ScreenDeviceState.h>
#include <UiWidget/Animation/UserWidgetAnimation.h>
#include <UiWidget/Animation/WidgetAnimation.h>
#include <UiWidget/Binding/WidgetFieldBindings.h>
#include <UiWidget/Core/WidgetTemplate.h>

namespace rocks::ui::gallery {

// Game UI 탭 견본 상태다(Docs/Design/UiToolkit 39.3절 — Widget 층 전용 부품). self-test가 이 상태로
// 동작을 본다. host는 탭보다 오래 산다(GalleryWindow 소유).
struct GameUiSample {
    explicit GameUiSample(GalleryWidgetHost& owner) noexcept
        : host(owner), screenTemplate(owner.GetAllocator()) {
    }

    // 두 화면 컨테이너를 비우고(열린 화면의 OnDeactivated) 호스트가 붙잡은 위젯을 모두 놓는다
    // (OnDestruct). 탭을 그린 Application이 먼저 부서져도 된다. 두 번 불러도 된다.
    void ReleaseWidgets() noexcept;

    GalleryWidgetHost& host;
    // 화면 견본 템플릿이다(controller Screen, 루트 제목 레이블).
    WidgetTemplate screenTemplate;
    Guid screenTitleId{};
    SharedPtr<ScreenStack> stack;
    SharedPtr<ScreenQueue> queue;
    SharedPtr<TextLabel> stackStatus;
    SharedPtr<TextLabel> queueStatus;
    SharedPtr<Button> push;
    SharedPtr<Button> back;
    SharedPtr<Button> enqueue;
    SharedPtr<Button> dismiss;
    uint32 pushed = 0;
    uint32 enqueued = 0;
    ObjectHandle carousel{};
    SharedPtr<Button> previousPage;
    SharedPtr<Button> nextPage;
    SharedPtr<CheckBox> autoScroll;
    ObjectHandle entryBox{};
    SharedPtr<Button> addEntry;
    SharedPtr<Button> clearEntries;
    // 보이는 항목 수와, 항목 레이블 이름 번호(Clear 뒤에도 늘기만 한다)다.
    uint32 entries = 0;
    uint32 entrySerial = 0;
    SharedPtr<ComboBox> entryLayout;
    ObjectHandle safeZone{};
    SharedPtr<Element> safeZoneElement;
    SharedPtr<Element> safeContent;
    // GL1d(39.7절) — 입력 장치별 보이기·객체 목록·값 바인딩·UserWidget 애니메이션이다.
    SharedPtr<ScreenDeviceState> deviceState;
    SharedPtr<Button> deviceButtons[ScreenInputDeviceCount];
    SharedPtr<Element> deviceHints[ScreenInputDeviceCount];
    ObjectHandle objectList{};
    SharedPtr<Button> addItem;
    SharedPtr<Button> removeItem;
    SharedPtr<CheckBox> listBar;
    uint32 itemSerial = 0;
    UniquePtr<WidgetFieldBindings> bindings;
    ObjectHandle model{};
    ObjectHandle boundProgress{};
    SharedPtr<Slider> modelSlider;
    ObjectHandle animated{};
    ObjectHandle animatedLabel{};
    RootRef<WidgetAnimation> animation;
    SharedPtr<UserWidgetAnimation> player;
    SharedPtr<Button> playForward;
    SharedPtr<Button> playReverse;
    SharedPtr<Button> playPingPong;
    ObjectHandle tabList{};
    SharedPtr<Element> tabElement;
    ObjectHandle tabPages{};
};

// 견본 상태는 root보다 먼저 선언해 나중에 부서진다(행 Element·델리게이트가 견본을 가리킨다).
struct GameUiPage {
    SharedPtr<GameUiSample> sample;
    UniquePtr<GalleryGrid> grid;
    SharedPtr<Element> root;
};

// host는 Initialize가 끝나 있어야 한다.
Result<GameUiPage> BuildGameUiPage(GalleryContext& context, GalleryWidgetHost& host) noexcept;

} // namespace rocks::ui::gallery

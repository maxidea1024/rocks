#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <GraphView/GraphHistory.h>
#include <GraphView/GraphNavigator.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiCore/FocusCause.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

class Breadcrumb;
class Button;
class Frame;
class MenuAnchor;
class MenuPanel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 그래프 위의 이동 줄이다(Docs/Design/NodeGraph 11.4.20절 GD-V156 — UE SGraphTitleBar). 뒤로와
// 앞으로 단추, 구분선, 주 그래프부터 지금 그래프까지의 경로를 보인다. 조각을 누르면 그 그래프로
// 간다. 뒤로와 앞으로를 오른쪽 버튼으로 누르거나, 초점을 두고 Shift+F10을 누르면 그 방향의 지나온
// 길을 목록으로 연다. 옮긴 뒤에는 초점을 캔버스에 준다.
//
// 사용 예:
//   auto bar = SharedPtr<GraphTitleBar>::TryMake(allocator, allocator, shaper);
//   if (!bar || !bar.Value()->Initialize()) { ... }
//   bar.Value()->SetNavigator(&navigator);
//   bar.Value()->SetDocumentName(Text::FromValue(assetName));   // 첫 조각
//   bar.Value()->Update();                                      // 프레임마다
//   bar.Value()->SetNavigator(nullptr);                         // navigator를 부수기 전
//
// 스레드: UI 스레드 전용이다.
class ROCKS_GRAPHVIEW_API GraphTitleBar final : public ui::Element {
    ROCKS_UI_ELEMENT(GraphTitleBar, Element)

public:
    GraphTitleBar(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~GraphTitleBar() noexcept override;

    GraphTitleBar(const GraphTitleBar&) = delete;
    GraphTitleBar& operator=(const GraphTitleBar&) = delete;

    // 부품을 만든다. 다른 함수보다 먼저 부른다. 오류: 두 번 부르면 AlreadyExists, 빈 shaper
    // InvalidArgument, 할당 실패.
    Result<void> Initialize() noexcept;
    // 보일 이동이다(null이면 뗀다 — 경로를 비우고 단추를 끈다). 이 요소보다 먼저 사라지면 먼저
    // null을 준다.
    void SetNavigator(GraphNavigator* navigator) noexcept;
    // 첫 조각의 이름이다(문서의 이름 — 주 그래프와 같은 말이다). 비면 "Graph"다.
    void SetDocumentName(const Text& name) noexcept;
    // 문서의 이름 다음에 주 그래프의 이름을 조각으로 따로 쓴다(UE 머티리얼 편집기의
    // "M_Rock > Material Graph"). 비면 쓰지 않는다(기본). 두 조각 모두 주 그래프로 간다.
    //
    // 사용 예:
    //   bar->SetMainGraphName(Text(MaterialGraphNameText));
    void SetMainGraphName(const Text& name) noexcept;
    // 경로, 이름, 갈 수 있는지가 바뀌었으면 다시 보인다. 프레임마다 부른다. 바뀌지 않았으면 하는
    // 일이 없다.
    void Update() noexcept;

    // direction 쪽의 지나온 길을 그 단추 아래에 연다. 오류: 연결 전 NotReady, 갈 곳이 없음
    // NotFound, 열기 오류.
    // cause는 연 입력이다(키면 Navigation).
    Result<void> OpenHistoryMenu(GraphHistoryDirection direction, uint32 user = 0,
                                 ui::FocusCause cause = ui::FocusCause::Pointer) noexcept;

    // 부품이다(Initialize 전이면 null).
    ui::Button* BackButton() const noexcept;
    ui::Button* ForwardButton() const noexcept;
    ui::Breadcrumb* Trail() const noexcept;
    // 열린 지나온 길 목록이다(닫혀 있으면 null).
    ui::MenuPanel* OpenedHistoryMenu() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;

protected:
    void ApplyTextContext(const ui::UiHostServices& host) noexcept override;

private:
    Result<SharedPtr<ui::Button>> MakeButton(ui::VectorImageKey icon, const Text& name,
                                             const Text& toolTip,
                                             Delegate<void()>&& clicked) noexcept;
    Result<SharedPtr<ui::Element>> MakeHistoryMenu() noexcept;
    // direction 쪽의 단추다.
    ui::Button* ButtonFor(GraphHistoryDirection direction) const noexcept;
    void Step(GraphHistoryDirection direction) noexcept;
    void OpenPlace(uint64 index) noexcept;
    void GoToEntry(usize entry, Guid graph) noexcept;
    // 옮긴 뒤의 키가 캔버스로 가게 한다.
    void FocusCanvas() const noexcept;
    // 경로를 다시 만든다. 보이는 것이 같으면 그대로 둔다.
    Result<void> RefreshTrail() noexcept;
    Result<void> ReadDocumentName(String& out) const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    GraphNavigator* navigator_ = nullptr;
    Text documentName_;
    Text mainGraphName_;
    SharedPtr<ui::Frame> frame_;
    SharedPtr<ui::Button> back_;
    SharedPtr<ui::Button> forward_;
    // 지금 그래프가 주 그래프인지 하위 그래프인지 보이는 그림이다.
    SharedPtr<ui::Frame> glyph_;
    SharedPtr<ui::Breadcrumb> trail_;
    SharedPtr<ui::MenuAnchor> menu_;
    GraphHistoryDirection menuDirection_ = GraphHistoryDirection::Back;
    // 지금 보이는 경로다. 조각의 값은 이 목록의 번호다.
    Array<GraphPlace> places_;
    // 마지막으로 본 GraphNavigator::Revision이다(0이면 다시 본다).
    uint64 seen_ = 0;
    // 조각의 글을 다시 풀어야 한다(문서의 이름이나 언어가 바뀌었다).
    bool isTrailStale_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor

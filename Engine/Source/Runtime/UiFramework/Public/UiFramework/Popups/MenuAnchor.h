#pragma once

#include <UiFramework/Controls/Button.h>
#include <Core/Optional.h>

namespace rocks::ui {

class Application;
class MenuPopupLayer;
enum class MenuPlacement : uint8 {
    Below,
    CenteredBelow,
    BelowRight,
    ComboBox,
    ComboBoxRight,
    Right,
    Above,
    CenteredAbove,
    AboveRight,
    Left,
    Center,
    RightCenter,
    MatchBottomLeft
};

// 버튼에 붙여 둔 내용을 기준으로 메뉴를 연다. 메뉴는 가장 바깥 Overlay에서 그리므로
// 스크롤·패널 클리핑을 벗어날 수 있다. 아래쪽 공간이 좁으면 위쪽을 사용한다.
// 메뉴 밖의 누름이나 Escape로 닫으며, Close는 닫힌 상태에서도 호출할 수 있다. 메뉴 밖 누름은
// 아래 요소에 그대로 간 뒤 닫는다(Docs/Design/UiToolkit 20.15절). 활성 방식은 Button 기본(누르고
// 뗌)이다. 콤보처럼 누르면 여는 버튼은 OpenOnMousePress로 마우스 누를 때 연다.
class ROCKS_UIFRAMEWORK_API MenuAnchor : public Button {
    ROCKS_UI_ELEMENT(MenuAnchor, Button)

public:
    explicit MenuAnchor(Allocator& allocator) noexcept;
    ~MenuAnchor() noexcept override;

    using MenuFactory = Delegate<Result<SharedPtr<Element>>()>;
    struct Args {
        ElementChild content{};
        MenuFactory makeMenu{};
        Delegate<void()> onOpening{};
        MenuPlacement placement = MenuPlacement::Below;
        bool fitInWindow = true;
        ElementArgs common{};
    };

    Result<void> Construct(Args&& args) noexcept;
    // 메뉴를 만들기 직전에 호출한다. 콤보 상자에서는 이 시점에 항목을 갱신할 수 있다.
    void SetOnOpening(Delegate<void()>&& callback) noexcept;
    void SetMenuFactory(MenuFactory&& factory) noexcept;
    // 소유 모델을 해제할 때 생성기를 끊고 열린 메뉴도 제거한다.
    void DisconnectMenu() noexcept;
    Result<void> Open() noexcept;
    // 메뉴 안의 첫 포커스 가능 요소로 이동한다. 메뉴가 닫힐 때 그 안에 포커스가 남아 있으면
    // 열기 직전의 요소로 복귀한다. 사용자가 다른 곳으로 옮긴 포커스는 유지한다.
    // cause는 메뉴를 연 입력이다(Enter·Space·게임패드면 Navigation — 첫 항목에 외곽선). 비우면 직전
    // 초점의 원인을 쓴다.
    // 트리에 붙지 않았거나 Application이 없으면 NotReady다(Docs/Design/UiToolkit 26.3절).
    Result<void> OpenFocused(uint32 user = 0, Optional<FocusCause> cause = {}) noexcept;
    // anchor 로컬 지점에 메뉴를 연다(UE FSlateApplication::PushMenu의 SummonLocation — 오른쪽 클릭
    // 문맥 메뉴, Docs/Design/UiToolkit 26.9절). 배치는 그 지점을 크기 0 anchor로 본 지금 배치
    // 규칙이다(기본 Below면 메뉴 왼쪽 위가 지점이고, 창·작업 영역 밖이면 위로 뒤집거나 밀어
    // 넣는다). 초점은 OpenFocused와 같이 메뉴로 옮기고 닫히면 되돌린다. 열려 있으면 닫고 다시 연다.
    // 닫히면 지점을 잊는다. 실패는 OpenFocused와 같다.
    //
    // 사용 예(요소 안 문맥 메뉴 — MakeContextAnchor로 만든 자식 anchor를 원점에 배치해 둔다):
    //   (void)contextAnchor_->OpenAt(localPoint, event.userId, FocusCause::Pointer);
    Result<void> OpenAt(Vec2 local, uint32 user = 0, Optional<FocusCause> cause = {}) noexcept;
    // 보이지 않는 문맥 메뉴 자리 anchor를 만든다(바탕 없음·초점 없음·HitTestInvisible·Below —
    // 26.9절). 부모가 자식으로 들고 원점에 크기 0으로 배치한 뒤 OpenAt을 부른다. 메뉴 생성기는
    // 부모가 정한다.
    static Result<SharedPtr<MenuAnchor>> MakeContextAnchor(Allocator& allocator) noexcept;
    void SetPlacement(MenuPlacement placement) noexcept;
    // 메뉴 밖 누름으로 닫을지다(기본 켬 — 20.15절). 켜면 열린 동안 Application 누름 관찰자를
    // 붙여, 누름이 아래 요소에 간 뒤 누름 경로에 anchor도 메뉴 층도 없으면(메뉴 stack 밖 — 거기서
    // 연 하위 메뉴 안 누름은 안이다) 닫는다. 메뉴 막대 버튼은 끈다(막대가 닫는다). 초점을 받지
    // 않는 팝업(편집 상자 오류 표지·제안 목록)도 끈다. 다음 Open부터 쓴다.
    void SetCloseOnOutsidePress(bool close) noexcept;
    // anchor가 숨어도(고르지 않은 탭 등) 닫지 않고 층만 접는다(기본 끔 — 숨으면 닫는다). 초점을
    // 받지 않는 팝업(편집 상자 오류 팝업)만 켠다(Docs/Design/UiToolkit 22.6절).
    void SetKeepOpenWhileHidden(bool keep) noexcept;
    // 눌러서(마우스·Enter·Space) 열 때도 초점을 메뉴 안 첫 초점 요소로 옮길지다(기본 끔 — UE
    // SComboButton SetMenuContentWidgetToFocus). 검색 상자를 머리로 둔 콤보가 켠다(41.1절).
    void SetFocusMenuOnOpen(bool focus) noexcept;
    void SetFitInWindow(bool fit) noexcept;
    Optional<Vec2> MenuPosition() const noexcept;
    // 열린 메뉴 내용(factory가 만든 요소)이다. 닫혀 있으면 null이다.
    Element* MenuContent() const noexcept;
    // MenuContent의 소유 참조다(초점을 옮길 때). 닫혀 있으면 빈 포인터다.
    SharedPtr<Element> MenuContentRef() const noexcept;
    // 배치한 메뉴 위치에 더할 어긋남이다(밀어 넣기 전). 하위 메뉴는 첫 항목이 부모 항목과 같은
    // 높이가 되게 패널 여백·외곽선만큼 위로 올린다.
    void SetMenuOffset(Vec2 offset) noexcept;
    void SetOnOpenChanged(Delegate<void(bool)>&& callback) noexcept;
    void Close() noexcept;
    bool IsOpen() const noexcept;

    // 메뉴를 만들 수 있으면(생성기가 있으면) 펼침 상태와 Expand·Collapse를 내주고, 없으면 버튼처럼
    // Invoke다. 파생이 GetAccessibleActions에서 Expand를 빼면 펼침 상태도 빠진다.
    AccessibleState GetAccessibleState() const noexcept override;
    AccessibleActions GetAccessibleActions() const noexcept override;
    bool PerformAccessibleAction(AccessibleAction action,
                                 const AccessibleArgument& argument) noexcept override;

    Result<void> Arrange(const Geometry& geometry) noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;

protected:
    // 여는 버튼(콤보·툴바 콤보·메뉴 막대 버튼)이 생성자에서 부른다: 마우스는 누를 때 열고
    // 닫는다(UE SComboButton ClickMethod MouseDown — 20.15절). 터치는 끌어 스크롤과 겹치지 않게
    // 뗄 때다.
    void OpenOnMousePress() noexcept;
    void OnActivated() noexcept override;

private:
    Allocator& allocator_;
    MenuFactory factory_;
    Delegate<void()> openingEvent_;
    SharedPtr<MenuPopupLayer> layer_;
    friend class MenuPopupLayer;
    MenuPlacement placement_ = MenuPlacement::Below;
    bool fit_ = true;
    bool closeOnOutside_ = true;
    // 바깥 누름 관찰자다(열린 동안, closeOnOutside_일 때 — 20.15절).
    WeakPtr<Application*> pressApp_;
    uint64 pressObserver_ = 0;
    // 초점 밖 Esc 전처리기다(열린 동안, closeOnOutside_일 때 — 20.15절 초점 밖 Esc).
    uint64 escapePreprocessor_ = 0;
    // 누름 경로에 anchor나 메뉴 층이 있는지다(메뉴 stack 안 — 20.15절).
    bool IsInPressPath(Span<const SharedPtr<Element>> path) const noexcept;
    // element에서 위로(팝업 층은 연 요소로 건너) anchor나 메뉴 층을 지나는지다(하위 메뉴 포함).
    bool IsInMenuStack(const Element& element) const noexcept;
    bool keepWhileHidden_ = false;
    bool focusOnOpen_ = false;
    Vec2 menuOffset_{};
    // OpenAt 지점(anchor 로컬)이다. 열린 동안만 있다.
    Optional<Vec2> summonPoint_{};
    WeakPtr<Application*> app_;
    WeakPtr<Element> restoreFocus_;
    uint32 focusUser_ = 0;

    Delegate<void(bool)> openChanged_;
    bool opening_ = false;

    void WatchOutsidePresses() noexcept;
    void StopWatchingPresses() noexcept;
};

} // namespace rocks::ui

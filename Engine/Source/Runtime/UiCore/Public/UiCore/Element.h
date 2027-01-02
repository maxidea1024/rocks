#pragma once

#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Input/InputEvent.h>
#include <UiCore/Accessibility/AccessibleArgument.h>
#include <UiCore/Accessibility/AccessibleBehavior.h>
#include <UiCore/Accessibility/AccessibleItem.h>
#include <UiCore/Accessibility/AccessibleTextContent.h>
#include <UiCore/Accessibility/AccessibleValue.h>
#include <UiCore/Geometry.h>
#include <UiCore/KeyChord.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/KeyReply.h>
#include <UiCore/NavigationRule.h>
#include <Core/Text/String.h>
#include <Core/Optional.h>
#include <UiCore/ColorRef.h>
#include <UiCore/DragOperation.h>
#include <UiCore/DragOverReply.h>
#include <UiCore/DropHintState.h>
#include <UiCore/ElementType.h>
#include <UiCore/FlowDirection.h>
#include <UiCore/FocusCause.h>
#include <UiCore/PaintList.h>
#include <UiCore/PixelSnapping.h>
#include <UiCore/SlotPlacement.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/UiHostServices.h>

namespace rocks::ui {

class Element;

struct PopupRequest {
    SharedPtr<Element> layer;
    SharedPtr<Element> anchor;
    void (*close)(Element&) noexcept = nullptr;
    // anchor가 숨어도(고르지 않은 탭 등) 닫지 않고 층만 접는다(Docs/Design/UiToolkit 22.6절 —
    // 초점을 받지 않는 오류 팝업). 거짓이면 호스트가 닫는다.
    bool keepWhileHidden = false;
    // 호스트의 팝업 모두 닫기(DismissHostedPopups — 창 테두리 누름 등)가 이 층을 닫는지다. 끌기
    // 장식 층은 닫지 않는다(Docs/Design/UiToolkit 29.4절 — 닫으면 끌기가 장식 없이 남는다).
    bool dismissible = true;
    // 열린 메뉴로 세는지다(Application::HasOpenPopups — UE MenuStack에 드는 팝업: 메뉴·콤보·하위
    // 메뉴·오류 표지). 툴팁·끌기 장식·진단 강조는 거짓이다(Docs/Design/UiToolkit 44.6절).
    bool countsAsMenu = true;
};

// 요소가 커서를 정하지 않았다는 표지다(cursorOverride_ — 부모나 기본 커서를 쓴다).
inline constexpr uint8 NoCursorOverride = 255;

// 요소가 아직 해석 문맥을 받지 않았다는 표지다(textRevision_ — 문맥 revision은 0 또는 1부터
// 늘어나는 값이라 겹치지 않는다).
inline constexpr uint64 NotAppliedTextRevision = NumericLimits<uint64>::Max();

class ElementSemantics;
class WidgetSurface;
class CacheRoot;
struct DragEvent;
class AttributeBinding;

enum class Visibility : uint8 {
    Visible,
    Collapsed,
    Hidden,
    HitTestInvisible,
    SelfHitTestInvisible
};

// 요소가 자기와 자손의 그리기·입력을 자르는 방식이다(Docs/Design/UiToolkit 48.2절 — UE
// EWidgetClipping과 같은 값). "장벽"은 가장 가까운 ClipToBoundsAlways 조상의 clip이다.
//   - Inherit: 자르지 않는다(마지막으로 자른 조상의 clip을 따른다).
//   - ClipToBounds: ClipGeometry()로 자르고 앞 clip과 교차한다.
//   - ClipToBoundsWithoutIntersecting: 앞 clip 대신 장벽과만 교차한다(장벽이 없으면 자기 clip만).
//     조상 clip 밖으로 나가는 펼침 표시 등에 쓴다.
//   - ClipToBoundsAlways: ClipToBounds처럼 자르고, 그 결과가 자손의 장벽이 된다(교차 없는 자손도
//     이 밖으로 나가지 못한다).
//   - OnDemand: 원하는 크기가 할당 크기보다 어느 축이든 1 넘게 크면 ClipToBounds, 아니면 Inherit다.
enum class ElementClipping : uint8 {
    Inherit,
    ClipToBounds,
    ClipToBoundsWithoutIntersecting,
    ClipToBoundsAlways,
    OnDemand
};

// 요소 하위 트리를 창 그리기 끝으로 미루는 단계다(Docs/Design/UiToolkit 48.3절 두 단계 — UE
// SPopup·창 안 메뉴). 풀기는 Content 항목을 먼저 다 풀고, 비었을 때만 다음 Popup 항목 하나를
// 푼다. 그래서 팝업 층은 늘 창 내용의 지연 장식 위이고, 팝업 안의 장식은 그 팝업 바로 뒤에 풀린다.
//   - None: 제자리에 그린다(기본).
//   - Content: 부모 clip·layer를 벗어나 창 내용 위에 그리는 장식(DeferredBox).
//   - Popup: 팝업 층(Overlay가 받은 메뉴·툴팁 층에 켠다).
enum class PaintDeferral : uint8 {
    None,
    Content,
    Popup
};

enum class PointerEventType : uint8 {
    Down,
    Up,
    Move,
    Wheel,
    Cancel
};

enum class PointerSource : uint8 {
    Mouse,
    Touch
};

struct PointerEvent {
    PointerEventType type;
    Vec2 position;
    uint32 pointerId = 0;
    uint32 userId = 0;
    PointerSource source = PointerSource::Mouse;
    input::MouseButton button = input::MouseButton::Left;
    float wheel = 0;
    // 누름의 연속 횟수다(두 번 누르기면 2). Down에만 뜻이 있다.
    uint8 clickCount = 1;
    // 잠근 capture(PointerReply::lockCursor)의 Move 이동량(창 좌표)이다(Docs/Design/UiToolkit
    // 23.5절). 창이 잰 값(relative)이거나, 서비스가 없으면 직전 위치와의 차이다. 잠근 동안
    // position은 잠금 자리에 머문다. 잠그지 않은 이벤트는 hasDelta가 거짓이다.
    bool hasDelta = false;
    Vec2 delta{};
};

// 이벤트 소비와 포인터 capture 변경 요청이다.
struct PointerReply {
    bool handled = false;
    // capture를 잡는다. 누른 버튼의 Up은 capture를 풀지만, 그 Up의 reply가 capture를 요청하면(풀기
    // 없이) 쥔 채 둔다(UE 놓음 reply의 CaptureMouse — 스포이드, Docs/Design/UiToolkit 25.8절).
    bool capture = false;
    bool releaseCapture = false;
    // 터치 탭을 감시하는 캡처다. 실제 팬이 시작되면 조상 스크롤 영역이 넘겨받을 수 있다.
    bool allowTouchPan = false;
    // 끄는 동안 커서를 숨기고 잠금 자리에 붙여 둔다(마우스만 — Docs/Design/UiToolkit 23.5절, UE
    // UseHighPrecisionMouseMovement). capture를 잡는 reply나 capture 중인 요소의 reply에 둔다. 그
    // 뒤 Move는 delta를 싣는다. capture가 풀리면 커서를 releaseCursorAt(없으면 잠금 자리)에 둔다.
    bool lockCursor = false;
    // capture가 풀릴 때 커서를 둘 창 좌표다(UE FReply::SetMousePos). capture 중 어느 reply든 정하면
    // 기억한다.
    Optional<Vec2> releaseCursorAt{};
    // 누른 버튼으로 끌기 감지를 원한다(Docs/Design/UiToolkit 29.3절 — UE FReply::DetectDrag).
    // 처리한 누름(Down) reply에만 뜻이 있다. 문턱을 넘게 움직이면 이 요소의 OnDragDetected가
    // 불린다.
    bool detectDrag = false;
    // 끌기를 시작한다(UE FReply::BeginDragDrop). 처리한 OnDragDetected reply에만 뜻이 있다 — 다른
    // reply의 연산은 버리고 경고 로그를 남긴다.
    SharedPtr<DragOperation> beginDrag{};
};

// Game lane에서만 사용하는 트리다. 부모가 자식을 소유하며 부모 포인터는 소유하지 않는다.
// Geometry는 배치 호출자가 창 좌표 기준으로 설정한다.
class ROCKS_UICORE_API Element {
public:
    using ThisClass = Element;
    // 형식 정보다(Docs/Design/UiToolkit 20.10절 CB2). 파생 클래스는 ROCKS_UI_ELEMENT로 재정의한다.
    static const ElementType& StaticType() noexcept;
    virtual const ElementType& GetType() const noexcept;
    // T(ROCKS_UI_ELEMENT를 쓴 형식)이거나 그 파생인지다.
    template <typename T>
    bool IsA() const noexcept;

    explicit Element(Allocator& allocator) noexcept;

    Element(const Element&) = delete;
    Element& operator=(const Element&) = delete;

    virtual ~Element() noexcept;

    // 자식을 소유한다. 이미 부모가 있거나 순환을 만드는 자식은 거부한다.
    virtual Result<void> TryAddChild(const SharedPtr<Element>& child) noexcept;

    // 화면의 팝업 호스트를 찾아 전면 레이어를 붙인다. 호스트가 없으면 NotFound를 반환한다.
    virtual Result<void> AttachPopupLayer(const PopupRequest& popup) noexcept;
    // 화면이 비활성화될 때 이 호스트에서 열린 메뉴를 닫는다.
    virtual void DismissHostedPopups() noexcept;
    // child가 이 요소가 품은 팝업 층인지다(팝업 호스트 Overlay가 답한다). 창 영역 판정이 팝업 위
    // 지점을 크기 조절 가장자리보다 앞세울 때 쓴다(input::WindowRegion::Popup).
    virtual bool IsHostedPopupLayer(const Element& child) const noexcept;
    // child가 이 요소가 품은 팝업 층이면 그 층을 연 요소(PopupRequest::anchor)다. 아니거나 연
    // 요소가 이미 해제됐으면 빈 포인터다. 누름 경로가 팝업 층에서 연 요소로 건너갈 때 쓴다
    // (Application 누름 관찰자 — Docs/Design/UiToolkit 20.15절). 팝업 층을 품는 호스트는
    // 재정의한다.
    virtual SharedPtr<Element> HostedPopupOwner(const Element& child) const noexcept;
    // 이 요소가 품은 팝업 층 중 메뉴로 세는 층(PopupRequest::countsAsMenu)이 열려 있는지다.
    // Application::HasOpenPopups가 쓴다. 팝업 층을 품는 호스트(AttachPopupLayer로 층을 받는 요소 —
    // 지금은 Overlay)는 반드시 재정의한다.
    virtual bool HasOpenMenuLayers() const noexcept;
    // 팝업 층이 허용 영역(모니터 작업 영역)을 고를 기준 창 좌표 지점이다. 비우면 호스트가 앵커의
    // 왼쪽 위를 쓴다(UE CalculatePopupWindowPosition — 앵커 왼쪽 위 1 px로 가장 가까운 모니터).
    // 커서에 붙는 툴팁 층은 커서 지점을 준다(UE CalculateTooltipWindowPosition). 여러 모니터에
    // 걸친 창에서 팝업이 어느 모니터 안에 놓일지를 정한다.
    virtual Optional<Vec2> PopupWorkAreaPoint() const noexcept;
    // 팝업 호스트가 이 팝업 층에 배치 경계(층 로컬 사각형 — 화면 안 허용 영역)를 알린다. 층 자신은
    // 호스트 전체를 덮어 바깥 누름을 놓치지 않고, 내용만 이 경계 안에 놓는다(뒤집기·밀어 넣기·맞춤
    // 높이). 비우면 층 전체다. 기본은 아무것도 하지 않는다(팝업 층이 아닌 요소).
    virtual void SetPopupArea(const Optional<Box2<float>>& area) noexcept;

    // 자식을 분리한다. 해당 자식이 없으면 false를 돌려준다.
    virtual bool RemoveChild(Element& child) noexcept;

    // 동일 애셋의 두 인스턴스는 소유 트리 식별자로 구분한다.
    void SetNavigationIdentity(Guid domain, Guid identity) noexcept;
    Guid NavigationIdentity() const noexcept;
    Guid NavigationDomain() const noexcept;
    Result<void> SetNavigationRule(FocusDirection direction, NavigationBoundary boundary) noexcept;
    NavigationBoundary GetNavigationRule(FocusDirection direction) const noexcept;
    Result<void> SetNavigationHandler(NavigationHandler&& handler) noexcept;
    Guid ResolveCustomNavigation(uint32 user, FocusDirection direction) noexcept;

    // 화면 판독기에 제공할 이름·요약 문구를 쥔다(Docs/Design/Localization 9.2b절 — Text를 쥐고
    // 질의 때 그 창의 언어로 푼다). 기본 텍스트는 요소가 직접 제공할 수
    // 있다(DefaultAccessibleText). 빈 Text는 "없음"이다. behavior가 범위 밖이면 InvalidArgument다.
    //
    // 사용 예:
    //   (void)button.SetAccessibility(Loc("Hud.Pause", "Pause"), {}, AccessibleBehavior::Custom,
    //                                 AccessibleBehavior::Auto, false);
    Result<void> SetAccessibility(const Text& name, const Text& summary,
                                  AccessibleBehavior behavior, AccessibleBehavior summaryBehavior,
                                  bool allowChildren) noexcept;
    // 화면 판독기 글자를 output에 쓴다. 쥔 문구와 기본 텍스트는 ResolveDisplayText로 그 창의 언어로
    // 푼다. 해석 실패(한도 초과)는 Error 로그와 원문 패턴이고 질의는 성공이다(요소 하나가 접근성
    // 트리 전체를 끊지 않게). 할당 실패는 OutOfMemory다. 공급자 없는 호스트에 붙은 요소가 문구를
    // 풀면 Fatal이다(ResolveDisplayText).
    Result<void> GetAccessibleText(String& output, bool summary = false) const noexcept;
    bool IsAccessible() const noexcept;
    bool AllowsAccessibleChildren() const noexcept;
    virtual AccessibleRole GetAccessibleRole() const noexcept;
    // 직접 정한 글자가 있는지다: SetAccessibility로 준 문구·툴팁 문구·자식 모으기(Summary), 또는
    // 요소가 스스로 주는 글자(DefaultAccessibleText). 거짓이면 GetAccessibleText는 자식 글자를 이은
    // 것이다. 접근성 트리가 배치용 틀을 가릴 때 쓴다.
    bool HasOwnAccessibleText(bool summary = false) const noexcept;
    // 툴팁 설명 문구를 푼다. 없으면 빈 글자다. 오류는 GetAccessibleText와 같다.
    Result<void> GetToolTipText(String& output) const noexcept;
    // 펼침·체크·선택 상태다(기본은 모두 없음). 상태가 바뀌면 요소가 다시 그리기를 요청한다.
    virtual AccessibleState GetAccessibleState() const noexcept;
    // 값이다(편집 칸의 글자, 슬라이더의 수 — Docs/Design/UiToolkit 53.14.3절). 기본은 값 없음으로
    // 둔다. 비밀번호 칸은 글자를 내주지 않는다. 할당 실패만 오류다.
    virtual Result<void> GetAccessibleValue(AccessibleValue& value) const noexcept;
    // 판독기가 글자·단어·줄 단위로 읽을 글이다(53.14.6절). 초점이 있는 요소에만 묻는다. 줄 글이
    // 있으면 content를 채우고 참을, 없으면(비밀번호 칸, 아직 배치하지 않음) 거짓을 준다. 할당
    // 실패만 오류다. 기본은 거짓이다. 재정의는 AccessibleTextRevision과 짝으로 한다.
    virtual Result<bool> GetAccessibleTextContent(AccessibleTextContent& content) const noexcept;
    // 그 글이나 선택이 바뀌면 달라지는 값이다. 바뀐 프레임에 판독기에 바로 알리는 데 쓴다. 자리만
    // 바뀐 것(스크롤)은 넣지 않아도 된다. 기본은 0이다.
    virtual uint64 AccessibleTextRevision() const noexcept;
    // 판독기가 부탁할 수 있는 동작이다. 초점과 보이게 옮기기(Focus·ScrollIntoView)는 Application이
    // 맡으므로 넣지 않는다. 꺼짐은 보지 않아도 된다(Application이 확인한다). 기본은 없음이다.
    virtual AccessibleActions GetAccessibleActions() const noexcept;
    // 부탁받은 동작을 한다. 사람이 조작한 것과 같은 알림을 낸다. 했으면 참이고, 이미 그 상태인
    // 펼침·접힘·고르기도 참이다. 직접 부르지 말고 Application::PerformAccessibleAction을 쓴다(붙어
    // 있고 보이고 켜졌는지를 거기서 확인한다). 재정의는 GetAccessibleActions와 짝으로 한다.
    virtual bool PerformAccessibleAction(AccessibleAction action,
                                         const AccessibleArgument& argument) noexcept;
    // 묶음이 자식 항목의 역할·상태·동작을 채운다(목록이 행을, 도킹 화면이 탭을 설명한다). item에는
    // 자식이 스스로 답한 값이 들어 있다. 기본은 그대로 둔다.
    virtual void DescribeAccessibleChild(const Element& child, AccessibleItem& item) const noexcept;
    // DescribeAccessibleChild가 넣은 동작을 child에 한다. 했으면 참이다. 기본은 거짓이다.
    virtual bool PerformAccessibleChildAction(Element& child, AccessibleAction action,
                                              const AccessibleArgument& argument) noexcept;
    // 스크롤하는 요소가 자손 child를 보이는 자리로 옮긴다. 옮겼거나 옮기기로 했으면 참이다. 기본은
    // 거짓이다(스크롤하지 않는 요소).
    virtual bool RevealDescendant(const SharedPtr<Element>& child) noexcept;
    // 내용이 영역보다 길고 direction이 스크롤 축이면 참이다. 참이면 방향 탐색이 이 요소 안의
    // 초점 대상을 가려진 것까지 먼저 찾는다(Docs/Design/UiToolkit 53.20절). 이 요소와 그 조상의
    // OnNavigation보다 앞선다. 기본은 거짓이다(스크롤하지 않는 요소). 재정의는 RevealDescendant와
    // 짝으로 한다. OnNavigation에서 방향을 스스로 처리하는 요소(목록·메뉴)는 재정의하지 않는다.
    virtual bool ScrollsAlong(FocusDirection direction) const noexcept;
    // 요소가 스스로 주는 화면 판독기 글자다(behavior가 Auto일 때). 보이는 글자를 주는 요소는 이미
    // 푼 글자를 Text::FromValue로 감싸 주고, 고정 문구는 Loc을 준다. 빈 Text·빈 글자면 자식 글자를
    // 잇는다.
    virtual Text DefaultAccessibleText() const noexcept;

    // 창 호스트 서비스 묶음이다(Docs/Design/UiToolkit 20.2절 — 팝업 허용 영역·텍스트 입력·프레임
    // 시각). Application이 루트에 단다(빈 포인터면 뗀다). Element는 아래 Find 함수로 루트까지
    // 올라가 찾는다.
    //
    // 사용 예:
    //   if (auto service = FindTextInputService(user)) { service->Activate(*this); }
    //   const double now = FindFrameTime().current;
    using PopupWorkArea = UiHostServices::PopupWorkArea;
    Result<void> SetUiHostServices(const SharedPtr<UiHostServices>& services) noexcept;
    // 이 요소에 직접 단 묶음이다(조상 것은 보지 않는다). 없으면 nullptr이다.
    const UiHostServices* GetUiHostServices() const noexcept;
    // 자신부터 조상으로 올라가 가장 가까운 묶음이다. 없으면 nullptr이다(트리에 붙기 전·헤드리스).
    // 돌려준 주소는 그 묶음을 단 Element가 살아 있는 동안 유효하다.
    const UiHostServices* FindUiHostServices() const noexcept;
    // 같은 묶음의 소유 참조다(소멸자에서 쓸 수 있게 약한 참조로 남겨 둘 때 — 21.4절).
    SharedPtr<UiHostServices> FindUiHostServicesRef() const noexcept;
    // 팝업 허용 영역을 묻는다(9.1절 UW7d). 묶음이나 공급자가 없거나 모르면 false다.
    bool QueryPopupWorkArea(Vec2 window, Box2<float>& area) const noexcept;
    // 창의 텍스트 입력 서비스다(19.2절). 없으면 빈 포인터다.
    SharedPtr<TextInputService> FindTextInputService() const noexcept;
    // user의 초점으로 텍스트 입력을 켤 때 쓸 서비스다. 편집 요소는 이것으로 찾는다. 다른 사용자가
    // 텍스트 입력을 독점하는 동안(Application::SetTextInputOwner)은 빈 포인터다. 독점이 끝나면
    // OnTextInputOwnerChanged가 온다.
    SharedPtr<TextInputService> FindTextInputService(uint32 user) const noexcept;
    // 그 프레임의 UI 시각이다(20.3절). 묶음이 없으면 0이다.
    FrameTime FindFrameTime() const noexcept;
    // 이 요소가 속한 창의 테마다(45.7절 SH-F1). revision에 그 revision을 넣는다. 묶음이나 테마가
    // 없으면(트리에 붙기 전·헤드리스) DefaultThemeColors()와 0이다. 돌려준 참조는 이번 호출
    // 범위에서만 쓴다(창 Application이 소유한다).
    const ThemeColors& FindTheme(uint64& revision) const noexcept;
    // 표시 문구를 이 요소가 속한 창의 언어로 푼다(Docs/Design/Localization 9.2b절 — TextLabel이
    // 아닌 곳에 푼 글자가 필요할 때: 접근성 질의·툴팁 설명·StringView를 받는 하위 부품). 붙은
    // 호스트에 문맥이 있으면 그 문맥으로, 트리 밖이면 원문 문맥으로 푼다(트리 밖 요소는 언어가
    // 정해지지 않았다 — 질의 시점 값이다). 푼 글자로 하위 부품을 만든 요소는 ApplyTextContext를
    // 재정의해 다시 푼다. 호스트가 있는데 문맥이 없으면 Fatal이다(공급자 없는 호스트는 없다
    // — 8.3절). 오류: 빈 text InvalidArgument. 해석 실패(한도 초과)는 Error 로그와 그 오류이고
    // out에는 원문 패턴(Text::SourcePattern — 숫자 이력처럼 패턴이 없으면 빈 글자)이
    // 담긴다. out 할당 실패는 OutOfMemory다.
    //
    // 사용 예:
    //   String shown(allocator_);
    //   (void)ResolveDisplayText(hintText_, shown);
    Result<void> ResolveDisplayText(const Text& text, String& out) const noexcept;
    // metric 키 값이다(Docs/Design/UiToolkit 42.2절 — UiHostServices::Metric). 호스트를 못 찾으면
    // 기본 단계 값이다. 필요할 때 만드는 자식(팝업 목록 등)이 만들 때 읽는다 — 붙어 있는 부품은
    // ApplyStyles(host)에서 host.Metric으로 읽는다.
    template <typename T>
    T FindMetric(const MetricKey<T>& key) const noexcept {
        const UiHostServices* host = FindUiHostServices();
        return host ? host->Metric(key) : DefaultMetricValue(key);
    }

    // 활성 앱 스타일에서 name을 찾는다(20.11절 — 측정·배치·그리기 어디서나). 없으면 fallback이다.
    template <typename T>
    const T& FindStyle(StringView name, const T& fallback) const noexcept {
        const UiHostServices* host = FindUiHostServices();
        const T* found = host ? host->FindStyle<T>(name) : nullptr;
        return found ? *found : fallback;
    }

    // 툴팁을 만드는 factory와 접근성 설명 문구를 단다(설명은 AccessibleBehavior::ToolTip일 때 화면
    // 판독기 글자 — 질의 때 그 창의 언어로 푼다, Localization 9.2b절). 빈 factory·빈 설명이면
    // 툴팁을 뗀다. 할당 실패는 OutOfMemory다.
    using ToolTipFactory = Delegate<Result<SharedPtr<Element>>()>;
    Result<void> SetToolTipFactory(ToolTipFactory&& factory, const Text& description = Text(),
                                   bool interactive = false) noexcept;
    // 부품이 자기 내용으로 스스로 만드는 툴팁이다(링크 주소, 잘린 글자의 전체 글자). 쓰는 쪽이
    // SetToolTipFactory로 정한 툴팁이 있으면 그것이 먼저이고, 떼면 다시 이것이다. 다시 달면 열린
    // 툴팁이 새 내용으로 바뀐다. 할당 실패는 OutOfMemory다.
    //
    // 사용 예(글자 부품의 생성자·초기화):
    //   (void)SetOwnToolTipFactory(ToolTipFactory::CreateLambda([this]() noexcept {
    //       return MakeFullTextToolTip();
    //   }));
    Result<void> SetOwnToolTipFactory(ToolTipFactory&& factory) noexcept;
    bool HasToolTip() const noexcept;
    bool IsToolTipInteractive() const noexcept;
    Result<SharedPtr<Element>> MakeToolTip() noexcept;
    uint64 ToolTipRevision() const noexcept;
    Element* Parent() const noexcept;
    // 자신을 포함해 지정한 루트 아래에 붙어 있는지 검사한다.
    bool IsWithin(const Element& root) const noexcept;
    // root까지의 경로가 입력을 받을 수 있는지다(보이기·scope·활성). requireEnabled가 false면 활성은
    // 보지 않는다(hit 판정 — 비활성은 경로 자름으로 다룬다, Docs/Design/UiToolkit 20.5절).
    bool IsInputPathActive(const Element& root, bool pointer,
                           bool requireEnabled = true) const noexcept;

    usize ChildCount() const noexcept;

    // 측정·그리기·입력에 참여하는 자식이다. 트리를 변경하면 뷰가 무효화된다.
    virtual Span<const SharedPtr<Element>> ActiveChildren() const noexcept;

    Element* ChildAt(usize index) const noexcept;

    // 범위 밖이면 빈 참조다. 반환한 참조는 트리에서 제거된 뒤에도 자식을 유지한다.
    SharedPtr<Element> ChildRefAt(usize index) const noexcept;

    // 직접 소유한 자식이면 공유 참조를 돌려준다.
    SharedPtr<Element> FindChild(const Element* child) const noexcept;

    // 누름 이벤트를 루트에서 대상 방향으로 전달할 때 먼저 호출한다.
    // 자식이 누름을 캡처한 경우에도 해제·취소를 부모에서 관찰할 수 있다. 이벤트를 소비하지 않는다.
    // 시작점에서 움직임이 충분하면 해당 스크롤 영역이 캡처를 요청한다. 안쪽 영역부터 질의한다.
    virtual PointerReply OnTouchPan(const PointerEvent& move, Vec2 pressPosition) noexcept;
    virtual void OnPointerReleaseInPath(const PointerEvent& event) noexcept;
    virtual PointerReply OnPreviewPointerDown(const PointerEvent&) noexcept;
    // 사용자 정의 제목 표시줄은 Caption을 반환한다. 포커스를 받는 자식은 자체 입력을 유지한다.
    virtual input::WindowRegion GetWindowRegion() const noexcept;
    void SetCursorOverride(input::MouseCursor cursor) noexcept;
    void ResetCursorOverride() noexcept;
    input::MouseCursor ResolveMouseCursor(Vec2 position) const noexcept;
    virtual void OnMouseEnter(uint32 user) noexcept;
    virtual void OnMouseLeave(uint32 user) noexcept;
    // 자식 child의 올림이 바뀐 뒤 부모에 온다(child의 OnMouseEnter·OnMouseLeave 바로 뒤 —
    // Docs/Design/UiToolkit 53.16.4절). 자식의 올림 모양을 대신 그리는 부모(ListView의 행 바탕)가
    // 다시 그리기를 요청한다. 트리는 바꾸지 않는다. 기본은 아무것도 하지 않는다.
    virtual void OnChildHoverChanged(Element& child) noexcept;
    virtual input::MouseCursor QueryMouseCursor(Vec2 position) const noexcept;

    // 기본 구현은 이벤트를 소비하지 않는다.
    virtual PointerReply OnPointerEvent(const PointerEvent&) noexcept;

    // capture가 해제되거나 루트에서 분리된 뒤 다음 입력이 들어오면 호출한다.
    virtual void OnPointerCaptureLost(PointerSource, uint32, uint32) noexcept;

    // 끌어 놓기(Docs/Design/UiToolkit 29장 — UE SWidget과 같은 뜻). 기본은 아무것도 하지 않고
    // 처리하지 않는다. 누름 reply의 detectDrag 뒤 포인터가 문턱을 넘으면 부른다. reply의
    // beginDrag로 끌기를 시작한다.
    virtual PointerReply OnDragDetected(const PointerEvent& event) noexcept;
    // 끄는 포인터가 이 요소(또는 자손) 위로 들어왔다·나갔다. 바깥 요소부터 Enter, 안쪽부터 Leave다.
    // 놓은 뒤·취소 때도 Leave가 온다(강조를 지울 자리).
    virtual void OnDragEnter(const DragEvent& event) noexcept;
    virtual void OnDragLeave(const DragEvent& event) noexcept;
    // 끄는 포인터가 위에서 움직인다. 안쪽부터 bubble하고 Unhandled가 아닌 응답에서 멈춘다.
    virtual DragOverReply OnDragOver(const DragEvent& event) noexcept;
    // 여기에 놓았다. 처리하면 true(bubble이 멈추고 연산은 Dropped로 끝난다).
    virtual bool OnDrop(const DragEvent& event) noexcept;
    // 끄는 연산을 받을 수 있는 후보인지다(Docs/Design/UiToolkit 36장 — UE SDropTarget의 받을 수
    // 있는 대상 판정). Application::RegisterDragCandidate로 등록한 요소만 불리고, 끌기 시작·끝,
    // 등록, OS 파일 끌기 진입(창 호스트), RefreshDragCandidates 때 부른다. 위치와 무관한 판정이고
    // 부작용이 없어야 한다(UI·데이터를 바꾸거나 파일을 읽지 않는다). 기본은 거짓이다.
    //
    // 사용 예:
    //   bool CanAcceptDragCandidate(const DragOperation& op) const noexcept override {
    //       return op.IsA<OsFileDragOperation>() || op.IsA<AssetDragOperation>();
    //   }
    virtual bool CanAcceptDragCandidate(const DragOperation& operation) const noexcept;
    // 등록된 요소의 드롭 표시 상태가 바뀌었을 때만 부른다(같은 값은 다시 부르지 않는다 — 36.10절).
    // 상태는 모든 끌기 세션을 합친 것이다(활성 > 거부 > 후보). 표시를 그리고(PaintDropHint)
    // paint를 무효화하는 자리다. 이 안에서 등록·해제·RefreshDragCandidates를 불러도
    // 된다(Application이 갱신을 다시 돈다).
    virtual void OnDropHintChanged(DropHintState state) noexcept;

    // 포인터로 누르거나 끌어 쓰는 요소인지다(UE SWidget::IsInteractable — 버튼·슬라이더·입력 칸).
    // 월드 위젯 포인터가 커서 모양을 고를 때 묻는다. 기본은 거짓이다.
    virtual bool IsInteractable() const noexcept;
    // 키보드 focus를 받을 수 있는 Element만 재정의한다.
    virtual bool SupportsKeyboardFocus() const noexcept;
    // Tab·방향(키·게임패드) 탐색의 정지인지다(SupportsKeyboardFocus가 참일 때만 뜻이 있다 — 기본
    // 참). 거짓이면 누름·SetFocus로만 초점을 얻는다(예: 문단마다 선택을 켠 마크다운 뷰 — 문단 수백
    // 개가 Tab에 걸리지 않게, Docs/Design/UiToolkit 28.6절).
    virtual bool IsTabStop() const noexcept;
    // 초점을 직접 받지 않는 요소에 SetFocus하면 대신 초점을 받을 자손이다(UE SEditableTextBox가
    // OnFocusReceived에서 안쪽 편집기로 넘기는 것과 같은 결과 — Docs/Design/UiToolkit 22.2절). 이
    // 요소는 Tab·방향 탐색의 정지가 아니다(SupportsKeyboardFocus가 거짓 — 정지가 하나로 남는다).
    // 기본은 없음이다.
    virtual SharedPtr<Element> FocusDelegate() const noexcept;

    // 키 누름은 미리보기에서 루트부터, 본 이벤트에서 focus 대상부터 전달된다.
    // 보조 키가 필요한 입력 컨트롤은 이 경로에서 키를 선점한다. 기본 구현은 기존 미리보기로
    // 전달한다.
    virtual bool OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                                   KeyChord chord) noexcept;
    // 게임패드 스냅숏에서 새로 눌린 버튼을 포커스 위젯에 먼저 보낸다.
    virtual bool OnPreviewKeyDown(uint32, const input::InputEvent&) noexcept;

    // 키 이벤트다(Docs/Design/UiToolkit 20.7절 — UE SWidget::OnKeyDown). 기본 처리는 초점 받을 수
    // 있는 요소의 KeyDown이 navigation 방향을 가지면 navigation 응답이다. 키를 쓰는 override는
    // KeyReply::Handled를, 아니면 Super::OnKeyEvent(key)를 돌려준다.
    virtual KeyReply OnKeyEvent(const KeyEvent& key) noexcept;
    // 초점 경로를 초점 요소에서 루트로 올라가며 navigation 방향마다 부른다(UE OnNavigation).
    // Escape가 아니면 거기서 멈추고 그 규칙으로 탐색한다. 기본은 SetNavigationRule로 정한 규칙이다.
    // 방향을 스스로 처리한 요소(메뉴·목록)는 NavigationBoundary::Handled()를 돌려준다.
    virtual NavigationBoundary OnNavigation(uint32 user, FocusDirection direction) noexcept;
    // 기본 키 대응(NavigationConfig::Default)으로 KeyEvent를 만들어 이 요소의 OnKeyEvent에 보낸다
    // (시험·위젯 전달용 — 라우팅을 거치지 않는다).
    KeyReply SendKey(uint32 user, const input::InputEvent& event,
                     const KeyChord& chord = {}) noexcept;
    // 패드 버튼 누름(pressed) 또는 뗌을 기본 대응으로 KeyEvent(chord.gamepad)로 만들어 보낸다.
    KeyReply SendGamepadButton(uint32 user, input::GamepadButton button,
                               bool pressed = true) noexcept;

    // 장치 연결이 끊기면 누른 키를 활성화 없이 해제한다.
    virtual void OnKeyCancelled(uint32 userId, input::Key key) noexcept;

    virtual void OnFocusReceived(uint32) noexcept;

    virtual void OnFocusLost(uint32) noexcept;

    // user의 초점이 이 요소나 그 자손으로 들어왔거나(within 참) 그 밖으로 나갔다(거짓 —
    // Docs/Design/UiToolkit 53.16.4절, UE SWidget::OnFocusChanging이 경로에 알리는 것과 같은
    // 쓰임). 자손 사이에서 옮긴 초점은 알리지 않는다. OnFocusLost·OnFocusReceived 뒤에 오고, 알림
    // 안의 SetFocus는 Busy로 거절된다. 트리는 바꾸지 않는다. 기본은 아무것도 하지 않는다. 초점을
    // 쥔 요소를 떼거나 옮기거나 없애면 다음 배치가 초점을 정리할 때 온다(그때까지 살아 있는 앞
    // 경로의 조상 모두에게).
    //
    // 사용 예(목록 — 초점이 없으면 선택 바탕이 옅어진다):
    //   void OnFocusWithinChanged(uint32, bool) noexcept override { InvalidatePaint(); }
    virtual void OnFocusWithinChanged(uint32 user, bool within) noexcept;
    // user의 초점이 focused로 바뀌었고, 이 요소가 focused 자신이거나 그 조상이다(UE
    // SWidget::OnFocusChanging). OnFocusWithinChanged와 달리 자손 사이에서 옮긴 초점도 알린다.
    // 바깥 조상부터 안쪽 순서로, OnFocusWithinChanged 뒤에 온다. 같은 제약(초점·트리를 바꾸지
    // 않음)을 따른다. 기본은 아무것도 하지 않는다.
    //
    // 사용 예(독 영역 — 초점이 든 묶음의 앞 탭이 지금 쓰는 탭이 된다):
    //   void OnFocusMovedWithin(uint32, const Element& focused) noexcept override { ... }
    virtual void OnFocusMovedWithin(uint32 user, const Element& focused) noexcept;

    // 초점을 쥔 채 이 요소(또는 조상)가 비활성이 되었거나(enabled 거짓) 다시 활성이 되었다
    // (Docs/Design/UiToolkit 20.5절). 초점은 그대로라 OnFocusLost는 오지 않는다. 비활성인 동안
    // 키는 이 요소를 건너뛴다 — 키 밖에서 오는 입력(IME 확정 등)을 받는 요소는 여기서 멈춘다.
    // Application이 배치 전 정리에서 사용자마다 한 번씩 부른다. 기본은 아무것도 하지 않는다.
    //
    // 사용 예(EditableText — 비활성이 되면 조합을 버리고 IME를 끄며, 다시 활성이 되면 켠다):
    //   void OnFocusHolderEnabledChanged(uint32 user, bool enabled) noexcept override {
    //       if (!enabled) { CancelComposition(); service->Deactivate(*this); }
    //       else { service->Activate(*this); }
    //   }
    // user는 초점을 쥔 사용자다. 알림 안의 SetFocus는 Busy로 거절된다.
    virtual void OnFocusHolderEnabledChanged(uint32 user, bool enabled) noexcept;

    // 초점을 쥔 채 user가 텍스트 입력을 켤 수 없게 되었거나(allowed 거짓) 다시 켤 수 있게 되었다
    // (Docs/Design/UiToolkit 19.2절 — Application::SetTextInputOwner). 초점은 그대로다. 텍스트 입력
    // 서비스를 켜는 요소만 재정의한다: 거짓이면 조합하던 글자를 확정하고 서비스를 놓고, 참이면 다시
    // 찾아 켠다. 비활성이라 멈춘 요소에는 오지 않는다(다시 활성이 될 때 스스로 찾는다). 알림 안의
    // SetFocus는 Busy로 거절된다. 기본은 아무것도 하지 않는다.
    //
    // 사용 예(EditableText):
    //   void OnTextInputOwnerChanged(uint32 user, bool allowed) noexcept override {
    //       if (!allowed) { service->Deactivate(*this); }
    //       else { service = FindTextInputService(user); service->Activate(*this); }
    //   }
    virtual void OnTextInputOwnerChanged(uint32 user, bool allowed) noexcept;

    // 초점을 쥔 동안 창의 IME 기록 마커가 왔다(Docs/Design/UiToolkit 53.19절). 참이면 이 요소가
    // 기록을 처리하기로 한 것이라 Application은 창의 서비스를 부르지 않는다. 자기 안에 다른
    // Application을 돌리며 그 입력 차례에 맞춰 기록을 처리해야 하는 요소만 재정의한다. 편집 칸은
    // 재정의하지 않는다(서비스가 문맥으로 바로 준다). 기본은 거짓이다.
    //
    // 사용 예(Strata Tryout의 게임 화면):
    //   bool OnTextInputRecord(uint32, uint32 record) noexcept override {
    //       return input_ != nullptr && input_->OnViewTextInput(record);
    //   }
    virtual bool OnTextInputRecord(uint32 user, uint32 record) noexcept;

    // 키보드 초점 외곽선을 켜고 끈다(Docs/Design/UiToolkit 9.1절 UW4f1). Application이 키보드·
    // 게임패드 이동으로 옮긴 초점에만 켠다. 여러 사용자가 같은 요소에 켤 수 있어 켠 수를 센다.
    // 켜져 있으면 자식과 OnPaintOverlay 뒤에 FocusOutlineBrush()를 요소 크기로 그린다.
    void SetFocusOutlineVisible(bool visible) noexcept;
    bool IsFocusOutlineVisible() const noexcept;

    // 이 요소가 초점 잎이거나 그 조상일 때 외곽선을 보일지 정한다(UE SWidget::OnQueryShowFocus).
    // Application은 초점 잎부터 루트 방향으로 물어 처음 값이 있는 답을 쓰고, 모두 없으면 원인이
    // Navigation일 때만 보인다. 예: 키보드 이동에도 외곽선이 어울리지 않는 그리기 영역은 false,
    // 코드가 옮긴 초점에도 늘 보여야 하는 접근성 모드 화면은 true.
    virtual Optional<bool> OnQueryShowFocus(FocusCause cause) const noexcept;

    // 초점 외곽선 brush다. 기본은 FocusOutlineStyle()이다. 테두리 색으로 초점을 보이는 부품(편집
    // 텍스트)이나 외곽선이 어울리지 않는 부품(뷰포트)은 nullptr을 돌려 그리지 않는다.
    virtual const StyleBrush* FocusOutlineBrush() const noexcept;

    // 자기 자신을 그리기 목록에 기록한다. 기본 Element는 그리지 않는다.
    virtual Result<void> OnPaint(PaintList&, int32) const noexcept;

    // 자식을 그린 뒤 자기 전경을 기록한다.
    virtual Result<void> OnPaintOverlay(PaintList&, int32) const noexcept;

    // 창 그리기 진입이다. 부모를 먼저 기록하고 자식을 순서대로 기록한 뒤, 이 그리기 중 들어온 지연
    // 요소(SetPaintDeferral·PaintList::QueueDeferredPaint)를 두 단계 순서(PaintDeferral)로 그 위
    // layer에 진입 때 목록의 clip 상태로 그린다(Docs/Design/UiToolkit 48.3절 — UE
    // SWindow::PaintWindow의 PaintDeferred). 진입 전에 목록에 있던 지연 항목은 풀지 않는다. 실패
    // 시 이미 기록된 명령은 유지하고 지연 목록은 진입 때 길이로 되돌린다. 지연 요소가 이 요소의
    // 하위 트리가 아니면 InvalidArgument다.
    Result<void> Paint(PaintList& list, int32 layer) const noexcept;
    // 이 요소의 하위 트리째 창 그리기 끝으로 미룬다(Docs/Design/UiToolkit 48.3절 — UE SPopup).
    // DeferredBox가 생성 때 Content로 켠다. 그리기는 자리에서 PaintList::QueueDeferredPaint로
    // 넣고, 창 그리기 진입(Paint)·창 CacheRoot가 내용 위에 clip 없이 그린다. hit도 그린 자리·
    // 순서대로 맞는다. 실제 단계는 GetPaintDeferral이다(팝업 층 표시가 켜지면 Popup). 실제 단계가
    // 바뀌면 그리기 계획과 입력 경로를 무효화한다.
    //   DeferredBox::DeferredBox(Allocator& allocator) noexcept : SizeBox(allocator) {
    //       SetPaintDeferral(PaintDeferral::Content);
    //   }
    void SetPaintDeferral(PaintDeferral deferral) noexcept;
    // 팝업 층 호스트(Overlay::AttachPopupLayer)가 붙인 층에 켜는 표시다. 켜져 있으면 자기 값과
    // 관계없이 Popup 단계로 지연한다(48.3절 두 단계 — 팝업 층이 늘 내용 지연 장식 위). 자기 값은
    // 건드리지 않으므로 되돌릴 것이 없고, 부모에서 떼이면(RemoveChild·부모 소멸) 저절로 꺼진다.
    //   popup.layer->SetHostedPopupLayer(true);   // 호스트 Overlay가 층을 붙인 뒤
    void SetHostedPopupLayer(bool hosted) noexcept;
    // 실제 지연 단계다: 팝업 층 표시가 켜져 있으면 Popup, 아니면 SetPaintDeferral 값.
    PaintDeferral GetPaintDeferral() const noexcept;
    // 실제 지연 단계가 None이 아닌지다.
    bool IsPaintDeferred() const noexcept;

    // 활성 자식이나 배치가 바뀔 때만 렌더 호스트가 표면 소유자 목록을 다시 찾는다.
    uint64 PaintPlanRevision() const noexcept;
    // 이 요소나 자손의 그리기 무효화마다 오르는 revision이다(창 호스트가 OS 끌기 모달 루프에서 다시
    // 그릴지 정한다 — 36.10절).
    uint64 SubtreePaintRevision() const noexcept;
    virtual WidgetSurface* GetWidgetSurface() noexcept;

    void SetGeometry(const Geometry& geometry) noexcept;

    // 피벗은 로컬 크기에 대한 비율이다. 렌더 변환은 원하는 크기를 바꾸지 않는다.
    Result<void> SetRenderTransform(const AffineTransform2D& transform, Vec2 pivot) noexcept;
    void ClearRenderTransform() noexcept;

    // 부모가 할당한 Geometry를 적용한다. 패널은 자식 배치도 수행한다.
    virtual Result<void> Arrange(const Geometry& geometry) noexcept;
    Result<void> ArrangeIfNeeded(const Geometry& geometry) noexcept;

    // 자식부터 원하는 크기를 계산해 캐시한다. scale은 DPI 등을 반영한 양수 배율이다.
    Result<void> Prepass(float scale) noexcept;

    // 원하는 크기에 영향을 주는 파생 Element의 속성 setter에서도 호출해야 한다.
    // 부모는 자식의 원하는 크기가 실제로 달라졌을 때 다시 측정한다.
    void InvalidateLayout() noexcept;
    // 이 요소나 자손에 아직 처리하지 않은 측정 요청이 있는지다. Arrange 안에서 생긴 요청은 다음
    // Prepass가 처리하므로, 배치가 끝난 루트에서 참이면 한 프레임이 더 필요하다
    // (Application::HasPendingLayout).
    bool IsLayoutPending() const noexcept {
        return layoutDirty_ || measureChildren_;
    }

    // 원하는 크기는 유지하고 자식의 위치·크기만 다시 배치한다.
    void InvalidateArrangement() noexcept;
    // 다음 측정에서 ApplyStyles를 같은 host·revision이어도 다시 부르게 한다(스타일 이름처럼 찾는
    // 열쇠가 바뀐 파생 Element — 떼어 놓은 동안 바꾸고 다시 붙여도 맞는다). 글자 문맥
    // (ApplyTextContext)은 다시 부르지 않는다. 배치도 무효화한다.
    void InvalidateStyles() noexcept;
    void InvalidatePaint() noexcept;
    // 이 요소와 자손 가상 목록(ListView)에 붙은 행 수다. 접히거나 숨은 가지의 것도 든다(행이 살아
    // 있다 — UI 통계, Docs/Design/UiToolkit 53.10.4절).
    usize SubtreeListRows() const noexcept;
    // 이 요소와 표시 중인 자손은 캐시 안에서도 매 프레임 그린다.
    void SetVolatile(bool enabled) noexcept;
    Result<void> SetRenderOpacity(float opacity) noexcept;
    float GetRenderOpacity() const noexcept;

    // 자식에게 물려줄 전경색이다(UE SWidget::GetForegroundColor·FWidgetStyle, UiToolkit 9.1절
    // UW3c). 기본은 부모 전경색 상속(ColorSource::Foreground)이다. 텍스트·아이콘은 그릴 때
    // PaintList::ForegroundColor()로 상속 색을 푼다. 파생 클래스는 상태별 색(버튼 올림 등)을 돌려줄
    // 수 있고, 바꿀 때 InvalidatePaint를 부른다. 잘못된 ColorRef는 InvalidArgument다.
    Result<void> SetForegroundColor(ColorRef color) noexcept;
    virtual ColorRef GetForegroundColor() const noexcept;
    // 부모가 이 자식에게만 다른 전경색을 물려준다(목록이 선택한 행의 글자색을 줄 때 —
    // Docs/Design/UiToolkit 53.16.2절). 기본은 ColorSource::Foreground(부모 값 그대로)다. 이 요소
    // 자신의 GetForegroundColor는 이 값 위에서 풀리므로, 스스로 색을 정하는 요소(버튼)는 자기 색을
    // 지킨다. 부모가 정하는 값이라 자식 자신이나 사용자는 SetForegroundColor를 쓴다. 자식을 떼는
    // 부모는 기본값으로 돌려놓는다. 잘못된 ColorRef는 InvalidArgument다.
    //
    // 사용 예(부모 패널):
    //   (void)row.SetInheritedForeground(selected ? style.selectedText : style.text);
    Result<void> SetInheritedForeground(ColorRef color) noexcept;
    ColorRef GetInheritedForeground() const noexcept;

protected:
    // 그릴 때 자식에게 물려줄 전경색이다. disabled는 이 요소나 조상이 비활성인지다(UE는 비활성이면
    // DisabledForegroundColor). 기본은 GetForegroundColor()다.
    virtual ColorRef PaintForegroundColor(bool disabled) const noexcept;

public:
    bool IsVolatile() const noexcept;
    // 게임 위젯이 지정한 상시 갱신 요청이다. 네이티브 애니메이션의 자체 갱신 상태와 독립적이다.
    void SetForceVolatile(bool enabled) noexcept;

    // 표시 중인 트리에서 바인딩된 속성만 레이아웃 계산 전에 갱신한다.
    void UpdateBoundAttributes() noexcept;

    Vec2 GetDesiredSize() const noexcept;

    virtual Vec2 ComputeDesiredSize(float) const noexcept;

    // 폭 width 안에 놓을 때의 원하는 크기다(줄바꿈 글자가 좁은 칸에서 높아지는 것을 배치 전에 안다
    // — UE는 다음 프레임에 바로잡는다). x는 그 폭 안에서 내용이 원하는 폭이고, y는 그 x로 놓을 때의
    // 높이다. 기본은 GetDesiredSize()다. 글자·틀·세로 쌓기가 재정의한다. 재정의는 재기만 하고 지금
    // 배치(글의 줄, 자식의 자리)를 바꾸지 않는다. 같은 배치에서 다른 폭으로 여러 번 부를 수 있다.
    virtual Vec2 MeasureForWidth(float width) noexcept;
    // 원하는 폭과 상관없이 폭 width를 모두 받을 때의 크기다(y가 그 폭의 높이다). 기본은
    // MeasureForWidth와 같다. 스스로 정한 폭이 있어 둘이 다른 요소(SizeBox)만 재정의한다.
    virtual Vec2 MeasureFillingWidth(float width) noexcept;

    const Geometry& GetGeometry() const noexcept;

    // 보이기 값을 준다. 묶음(BindVisibility)이 있으면 푼다.
    void SetVisibility(Visibility visibility) noexcept;
    // 보이기를 묶는다(Docs/Design/UiToolkit 20.6절 — UE Visibility 속성, 사유 Layout). getter는
    // 속성 갱신 단계(UpdateBoundAttributes)에서 이 요소의 다른 묶음보다 먼저, Collapsed여도
    // 평가된다 — 접힌 요소가 묶음으로 다시 보일 수 있다. getter는 UI 트리를 바꾸면 안 된다. 빈
    // delegate면 푼다.
    //
    // 사용 예:
    //   (void)panel->BindVisibility(Delegate<Visibility()>::CreateLambda(
    //       [&model]() noexcept { return model.open ? Visibility::Visible : Visibility::Collapsed;
    //       }));
    // 이 요소의 묶음을 평가하는 중(getter 안)에 부르면 옛 묶음은 그 갱신이 끝난 뒤 해제된다.
    Result<void> BindVisibility(Delegate<Visibility()>&& getter) noexcept;

    Visibility GetVisibility() const noexcept;

    // 부모 slot 안에서의 여백·정렬이다(Docs/Design/UiToolkit 20.10절 — UE FSimpleSlot·패널 slot).
    // 단일 자식 호스트(Frame·SizeBox·ScaleLayer·Switcher·Overlay·StackPanel)가 이 요소를
    // 측정·배치할 때 쓴다(SlotDesiredSize·MeasureInSlot·ArrangeInSlot). 기본값이면 지운다. 바꾸면
    // 부모 배치를 다시 한다.
    Result<void> SetSlotPlacement(const SlotPlacement& placement) noexcept;
    // 기본값이면 nullptr이다.
    const SlotPlacement* GetSlotPlacement() const noexcept;
    // slot 여백을 더한 원하는 크기다.
    Vec2 SlotDesiredSize() const noexcept;
    // slot 여백을 뺀 폭으로 측정하고 여백을 더한다. fillsWidth는 부모가 이 폭을 모두 주는지다.
    // 부모가 정렬해 놓으면 false를 주고, 잰 x로 놓는다(Docs/Design/UiToolkit 20.19절).
    //
    // 사용 예(세로로 쌓는 부모):
    //   const Vec2 size = child->MeasureInSlot(geometry.size.x, alignment == StackAlignment::Fill);
    Vec2 MeasureInSlot(float width, bool fillsWidth = true) noexcept;
    // MeasureForWidth(fillsWidth면 MeasureFillingWidth)의 값을 기억해 준다. slot은 보지 않는다. 이
    // 하위 트리에 측정·배치 요청이 없었고 최근 두 폭 가운데 하나와 같으면 다시 재지 않는다.
    Vec2 MeasureToPlace(float width, bool fillsWidth) noexcept;
    // slot 여백·정렬을 적용해 area 안에 배치한다. 좌우 뒤집기는 부모 호스트의
    // SlotFlowDirection()을 따른다(Docs/Design/UiToolkit 47.3.2절).
    Result<void> ArrangeInSlot(const Geometry& area) noexcept;

    // 흐름 방향 선호다(UE SWidget::SetFlowDirectionPreference — Docs/Design/UiToolkit
    // 47.3.2절). 기본은 Inherit다. 바꾸면 이 Element를 다시 배치하고, 계산값이 바뀐 자손도 다시
    // 배치된다(ArrangeIfNeeded가 지난 배치의 흐름 방향과 비교한다).
    //   panel->SetFlowDirectionPreference(FlowDirectionPreference::RightToLeft);
    void SetFlowDirectionPreference(FlowDirectionPreference preference) noexcept;
    FlowDirectionPreference GetFlowDirectionPreference() const noexcept;
    // 이 Element의 흐름 방향이다(UE SWidget::ComputeFlowDirection). Inherit면 부모의 계산값,
    // 부모가 없으면 RootFlowDirection()이다. 계산값은 cache하고 흐름 방향을 바꿀 수 있는 일이
    // 생기면 다시 계산한다.
    FlowDirection ComputeFlowDirection() const noexcept;

protected:
    // 스타일이 바뀌었거나(등록부·활성 집합) 처음 측정된다(20.11절). 명시 스타일이 없는 부품은
    // host의 활성 집합에서 자기 키로 스타일을 받는다. 측정(Prepass) 앞에서 불린다.
    virtual void ApplyStyles(const UiHostServices& host) noexcept;
    // 호스트의 해석 문맥이 바뀌었거나(언어 전환·catalog 재게시) 글꼴 언어가 바뀌었거나(호스트
    // InvalidateTextShaping — 9.3절 LZ3f1) 처음 측정된다(Docs/Design/Localization 9.2a절). 문구를
    // 풀어 보관하는 요소(TextLabel 등)가 host.TextContext()로 다시 푼다. 문맥 없는 호스트(TextEpoch
    // 0)에서도 한 번 불린다. 측정(Prepass) 앞, ApplyStyles 뒤에
    // 불린다.
    virtual void ApplyTextContext(const UiHostServices& host) noexcept;
    // 이 요소가 호스트 문구 적용 표지(UiHostServices::TextEpoch) epoch에서 이미 풀었다고 기록한다
    // (측정 밖에서 스스로 푼 요소 — TextLabel BindText). NotAppliedTextRevision이면 다음 측정에서
    // ApplyTextContext를 다시 부른다.
    void SetAppliedTextRevision(uint64 epoch) noexcept {
        textRevision_ = epoch;
    }
    // 이 요소가 호스트 묶음이 있는 트리에 붙었다(묶음을 단 루트가 되거나, 묶음 있는 트리에 하위
    // 트리로 들어감 — 측정 여부와 무관하게 비활성 Switcher 페이지·안 고른 탭도 받는다). 소멸자에서
    // 미룬 해체 통지를 넣을 묶음을 기억하는 요소가 FindUiHostServicesRef로 받아 둔다(21.4절).
    virtual void OnUiHostServicesChanged() noexcept;

public:
    // 이 요소가 호스트 있는 트리에 붙을 때마다 그 호스트의 부착 처리기에 알리게 한다(20.3절 —
    // Application이 타이머를 걸 때 부른다). 한 번 켜면 요소가 사라질 때까지 남는다.
    void WatchHostAttachment() noexcept;

    // 활성 값을 준다. 묶음(BindEnabled)이 있으면 푼다.
    void SetEnabled(bool enabled) noexcept;
    // 활성을 묶는다(Docs/Design/UiToolkit 32.3절 — UE IsEnabled 속성). getter는 보이는 트리의 속성
    // 갱신 단계(UpdateBoundAttributes)에서 평가되고, 값이 바뀌면 다시 그린다. 툴바 버튼이 명령
    // 목록의 실행 가능 질의(CommandList::IsEnabled)를 묶는 데 쓴다 — 명령 목록에는 바뀜 알림이 없어
    // 프레임마다 묻는다. getter는 UI 트리를 바꾸면 안 된다. 빈 delegate면 푼다. 이 요소의 묶음을
    // 평가하는 중에 부르면 옛 묶음은 그 갱신이 끝난 뒤 해제된다. 할당 실패면 그 오류이고 옛 묶음은
    // 그대로다.
    //
    // 사용 예:
    //   (void)button->BindEnabled(Delegate<bool()>::CreateLambda(
    //       [&commands, id]() noexcept { return commands.IsEnabled(id); }));
    Result<void> BindEnabled(Delegate<bool()>&& getter) noexcept;
    // 활성 묶음이 있으면 true다.
    bool HasEnabledBinding() const noexcept;

    bool IsEnabled() const noexcept;

    // 자기와 자손의 그리기·입력을 자르는 방식을 정한다(Docs/Design/UiToolkit 48.2절 — UE
    // SWidget::SetClipping). 바꾸면 다시 그리고 입력 경로가 바뀌었다고 알린다. OnDemand로 바꾸거나
    // OnDemand에서 바꾸면 다시 배치한다(넘침 판정은 배치 때 정해진다). 기본은 Inherit다.
    //
    // 사용 예:
    //   // 스크롤 목록 안에서도 펼침 표시가 목록 clip 밖으로 나가게 한다.
    //   badge->SetClipping(ElementClipping::ClipToBoundsWithoutIntersecting);
    void SetClipping(ElementClipping clipping) noexcept;
    // SetClipping으로 정한 값이다(OnDemand는 OnDemand 그대로).
    ElementClipping GetClipping() const noexcept;
    // 이 프레임에 실제로 쓰는 방식이다. OnDemand를 지난 배치의 넘침 판정으로 ClipToBounds나
    // Inherit 중 하나로 푼다. 장벽 요소(SetClipBarrier — OffscreenLayer)는 설정과 관계없이
    // ClipToBoundsAlways다. 그리기·hit 판정·hit grid가 이 값을 쓴다.
    ElementClipping GetEffectiveClipping() const noexcept;
    // SetClipping의 줄임이다. 참이면 ClipToBounds, 거짓이면 Inherit다.
    void SetClipToBounds(bool enabled) noexcept;
    // 자르기의 영역이다(기본은 자기 영역 — 안쪽 여백 안만 그려야 하는 요소가 좁힌다, 편집 텍스트
    // 22장). 그리기와 자손의 입력 판정이 같은 영역을 쓴다(48.2.4절). 요소 자신의 입력 판정은 자기
    // 영역 그대로다.
    virtual Geometry ClipGeometry() const noexcept;

    // GetEffectiveClipping()이 Inherit가 아니면 참이다.
    bool ClipsToBounds() const noexcept;

    // 자기와 자손이 그린 꼭짓점을 픽셀에 맞추는지 정한다(Docs/Design/UiToolkit 52.2절 1 — UE
    // SWidget::SetPixelSnapping). Inherit(기본)면 부모 값을 따르고 창 뿌리는 SnapToPixel이다.
    // 바꾸면 그리기 계획을 다시 세운다(캐시가 기록을 다시 만든다). 배치·hit 판정·clip은 바뀌지
    // 않는다.
    //
    // 사용 예(애니메이션으로 움직이는 표시가 픽셀마다 뛰지 않게):
    //   marker->SetPixelSnapping(PixelSnapping::Disabled);
    void SetPixelSnapping(PixelSnapping snapping) noexcept;
    PixelSnapping GetPixelSnapping() const noexcept;

    // 이 요소와 자손 중 GetEffectiveClipping()이 ClipToBoundsWithoutIntersecting인 요소가 있으면
    // 참이다. hit 판정이 이 값이 거짓인 하위 트리만 조상 clip 밖에서 건너뛴다(48.2.4절 culling).
    // 자식 붙이기·떼기·SetClipping·SetClipBarrier 때 조상 사슬로 갱신된다.
    //   if (!panel->HasClipWithoutIntersectingInSubtree()) { /* 패널 clip 밖은 맞지 않는다 */ }
    bool HasClipWithoutIntersectingInSubtree() const noexcept;

    // 앞에 그려진 자식부터 검사하며, 경계 클리핑이 켜진 조상 밖의 점은 제외한다. 단 교차 없이
    // 자르는 요소(ClipToBoundsWithoutIntersecting)의 자손은 조상 clip 밖이어도 가장 가까운
    // ClipToBoundsAlways 조상 안이면 그려진 자리에서 맞는다(48.2.4절). 맞은 요소까지의
    // 경로를 이 요소에서 내려가며 첫 비활성 요소 앞에서 자른다(UE GetBubblePath — 20.5절).
    // ignoreEnabled면 자르지 않는다(툴팁·영역 지도).
    Element* HitTest(Vec2 position, bool ignoreEnabled = false) noexcept;

protected:
    // 이 요소가 붙은 호스트의 입력 경로 revision을 올린다(Docs/Design/UiToolkit 36.10절 DT2).
    // 보이기· 활성·자식 붙임·뗌은 Element가 부른다. ActiveChildren·HitTestChildren을 재정의해
    // 보이기를 바꾸지 않고 활성 자식 집합을 바꾸는 요소(전환기·도킹 탭·넘침 줄)는 바꿀 때 직접
    // 부른다. 호스트가 없는 떨어진 트리에서는 아무것도 하지 않는다.
    void NoteInputPathChanged() const noexcept;
    // 자손 clip의 장벽인지다(Docs/Design/UiToolkit 48.2.3절). 자식을 자기 표면에 그리는
    // 요소(OffscreenLayer)가 생성 때 켠다 — 표면 밖은 그려지지 않으므로 교차 없는 자손 clip도
    // 자기 경계를 넘지 못한다. 켜면 GetEffectiveClipping()이 SetClipping 값과 관계없이
    // ClipToBoundsAlways라 그리기와 hit 두 경로가 함께 따른다. GetClipping()은
    // 설정값을 그대로 돌려준다(20.12절 의도한 차이). 바꾸면 그리기 계획과 입력 경로를 무효화한다.
    //   OffscreenLayer::OffscreenLayer(Allocator& allocator) noexcept : SizeBox(allocator) {
    //       SetClipBarrier(true);
    //   }
    void SetClipBarrier(bool barrier) noexcept;
    // 자식 기록을 안쪽 cache(지역 cache·보관 표면)로 대신 그리는 요소가, 그 기록 대신 이 하위
    // 트리의 지연 요소를 받는 목록에 넣는다(48.3절). 숨거나 접히지 않은 DeferredPaintChildren을
    // 순서대로 걸어 지연 요소에서 멈춘다(그 안의 지연은 풀 때 들어간다). 지연 요소가 없는 가지는
    // 건너뛴다. 메모리가 없으면 실패한다.
    //   if (auto queued = QueueDeferredDescendants(list); !queued) { return queued; }
    Result<void> QueueDeferredDescendants(PaintList& list) const noexcept;
    // QueueDeferredDescendants가 걷는 자식이다 — 안쪽 기록에 그려진 자식(기본 PaintChildren).
    // 표면 합성으로 자식을 대신 그리는 요소(OffscreenLayer)는 PaintChildren이 비어도 자식이 표면에
    // 그려졌으므로 활성 자식을 돌려준다.
    virtual Span<const SharedPtr<Element>> DeferredPaintChildren() const noexcept;
    // 기존 자식 위치에 빈 배치 노드를 삽입한다. 슬롯 순서와 포커스, 입력 캡처는 그대로 이어진다.
    // 호스트가 팝업 층으로 표시한 child(SetHostedPopupLayer)는 InvalidArgument다(호스트 층 기록이
    // child를 가리킨다).
    static Result<void> WrapAttachedChild(Element& child,
                                          const SharedPtr<Element>& wrapper) noexcept;
    // 자식 목록 정리가 끝난 뒤 조상에게 분리된 서브트리를 알린다.
    virtual void OnDescendantDetached(const Element& subtree) noexcept;
    // 직접 그리는 자식의 범위다. 오프스크린 결과를 표시할 때 입력·측정 트리를 유지한다.
    virtual Span<const SharedPtr<Element>> PaintChildren() const noexcept;
    // hit 판정이 걷는 자식이다(Docs/Design/UiToolkit 20.4절 — 그리기 순서, 뒤가 위). 기본은
    // PaintChildren이다. 자식을 오프스크린 결과로 대신 그리는 동안에도 같은 자리에 보이는 요소
    // (OffscreenLayer)는 활성 자식을 돌려준다. 돌려주는 목록이 바뀌면 plan revision을 올려야 한다.
    virtual Span<const SharedPtr<Element>> HitTestChildren() const noexcept;
    // 보이기·clip만 보는 hit 판정이다(HitTest가 자르기 전에 쓴다). 이 요소 위 조상의 clip은 보지
    // 않는다. 지연 요소(SetPaintDeferral)는 그린 자리·순서대로 먼저 시험한다(48.3절 — 그리기와
    // 같은 두 단계 대기열, 뒤에서부터).
    Element* HitTestVisible(Vec2 position) noexcept;
    // hit 판정이 내려보내는 clip 상태다(48.2.4절 — HitGrid::Record와 같은 규칙). 점이 들어온
    // clip 안인지, 장벽(가장 가까운 ClipToBoundsAlways 조상의 clip) 안인지다.
    // deferredRoot는 지금 시험하는 지연 요소다(그 요소만 제자리 건너뛰기에서 빠진다).
    struct HitClip {
        bool insideClip = true;
        bool insideBarrier = true;
        const Element* deferredRoot = nullptr;
    };
    Element* HitTestWithin(Vec2 position, const HitClip& clip) noexcept;
    void InvalidatePaintPlan() noexcept;
    // 가상 목록이 행 하나를 자식으로 붙였거나 뗐다고 센다(SubtreeListRows).
    void NoteListRow(bool attached) noexcept;
    // 무효화 표시만 하고 세지 않는다(다른 무효화의 일부이거나 배치 결과인 것 — UI 통계는 원인
    // 하나를 한 번 센다, Docs/Design/UiToolkit 53.10.4절 2항). 조상으로 올라가 만난 루트를
    // 돌려준다.
    Element& MarkLayoutDirty() noexcept;
    Element& MarkArrangementDirty() noexcept;
    Element& MarkPaintDirty() noexcept;
    Element& MarkPaintPlanDirty() noexcept;
    // 루트에서 부른다. 묶음 없는(떨어진) 트리의 무효화는 세지 않는다.
    void CountInvalidation(InvalidationReason reason) const noexcept;
    // volatile 여부 변경을 자신과 조상의 cache root에 알린다(Docs/Design/UiToolkit 20.12절 UV2).
    void InvalidateVolatility() noexcept;

    virtual CacheRoot* LocalPaintCache() const noexcept;
    float MeasuredLayoutScale() const noexcept;

    // 연속해서 그릴 두 자식 사이에 새 레이어가 필요하면 true다.
    virtual bool StartsPaintLayer(usize previous, usize next) const noexcept;

    // 이 Element가 자식을 ArrangeInSlot으로 놓을 때의 흐름 방향이다(Docs/Design/UiToolkit
    // 47.3.2절). 기본은 자기 ComputeFlowDirection()이다(UE SCompoundWidget·SBorder·SOverlay는
    // 흐름 방향을 따른다). UE가 흐름 방향을 읽지 않는 호스트(SBox·SDPIScaler)는 LeftToRight로
    // 재정의한다.
    virtual FlowDirection SlotFlowDirection() const noexcept;

    virtual float RelativeLayoutScale() const noexcept;

    // 패널이 자식의 그리기 순서를 정해 삽입한다.
    // 같은 부모 안에서 그리기 순서만 옮긴다. 기존 포커스·포인터 캡처·바인딩을 유지한다.
    void MoveChildWithin(usize from, usize to) noexcept;
    Result<void> TryInsertChild(usize index, const SharedPtr<Element>& child) noexcept;

private:
    Result<void> EnsureSemantics() noexcept;
    // 접근성 질의용으로 text를 푼다(해석 실패는 성공으로 두고 할당 실패만 돌려준다).
    Result<void> ResolveAccessibleText(const Text& text, String& output) const noexcept;
    // 묶음 없이 보이기를 바꾼다(SetVisibility·보이기 묶음 평가가 쓴다).
    void ApplyVisibility(Visibility visibility) noexcept;
    void UnbindVisibility() noexcept;
    void EvaluateVisibilityBinding(uint64 pass) noexcept;
    // 묶음 없이 활성을 바꾼다(SetEnabled·활성 묶음 평가가 쓴다).
    void ApplyEnabled(bool enabled) noexcept;
    void UnbindEnabled() noexcept;
    // 갱신 중에 풀린 보이기·활성 묶음을 해제한다(UpdateBoundAttributes 끝).
    void ReleaseRetiredBindings() noexcept;
    bool updatingBindings_ = false;
    SharedPtr<ElementSemantics> semantics_;
    Guid navigationIdentity_{};
    Guid navigationDomain_{};
    friend class CacheRoot;
    friend class AttributeBinding;
    friend class VisibilityAttribute;
    friend class EnabledAttribute;
    friend class HitGrid;
    AttributeBinding* bindings_ = nullptr;
    usize subtreeBindings_ = 0;
    // 이 요소와 자손 중 실제 clipping이 ClipToBoundsWithoutIntersecting인 요소 수다
    // (subtreeBindings_와 같은 방식으로 조상 사슬에 더하고 뺀다 — 48.2.4절 culling).
    usize subtreeWithoutIntersecting_ = 0;
    // 자기 실제 clipping이 ClipToBoundsWithoutIntersecting인지다(장벽이면 Always라 세지 않는다).
    bool CountsWithoutIntersecting() const noexcept;
    // 자기 몫을 조상 사슬(자신 포함)에 더하거나 뺀다.
    void AdjustWithoutIntersectingCount(bool added) noexcept;
    // 이 요소와 자손 중 지연 요소 수다(같은 방식으로 조상 사슬에 더하고 뺀다 — 48.3절).
    usize subtreeDeferred_ = 0;
    uint64 bindingPass_ = 0;
    // 마지막으로 ApplyStyles를 부른 스타일 revision이다.
    uint64 styleRevision_ = 0;
    // 이 요소와 모든 자식(비활성 포함)에 OnUiHostServicesChanged를 알리고 스타일 기억을 비운다
    // (다른 묶음의 같은 주소 재사용에도 다시 받게).
    void NotifyUiHostAttached() noexcept;
    // 마지막으로 스타일을 받은 호스트 묶음이다(다른 앱으로 옮겨지면 revision이 같아도 다시 받는다).
    const UiHostServices* styleHost_ = nullptr;
    // 마지막으로 ApplyTextContext를 부른 호스트 문구 적용 표지(TextEpoch)다. NotAppliedTextRevision
    // 이면 아직이다(문맥 없는 호스트의 0과 구별해 처음 한 번은 꼭 부른다).
    uint64 textRevision_ = NotAppliedTextRevision;

    // 부모 전경색 inherited 아래에서 이 요소가 자식에게 물려줄 전경색이다(부모가 이 요소에만 준
    // SetInheritedForeground를 먼저 푼다). disabled는 이 요소나 조상이 비활성인지다.
    LinearColor ResolveForeground(const ThemeColors& theme, LinearColor inherited,
                                  bool disabled) const noexcept;
    Result<void> PaintSubtree(PaintList& list, int32 layer, int32& highest, CacheRoot* cache,
                              bool inheritedVolatile) const noexcept;
    Result<void> PaintContents(PaintList& list, int32 layer, int32& highest, CacheRoot* cache,
                               bool inheritedVolatile) const noexcept;
    // OnPaintOverlay와 그 위의 초점 외곽선이다(cache 기록도 이 경로를 탄다).
    Result<void> PaintOverlayPass(PaintList& list, int32 layer) const noexcept;
    // 자식에게 물려주는 그리기 상태다(PaintSubtree가 요소마다 쌓는 값 — 48.3절 지연 풀기).
    struct InheritedPaint {
        float opacity = 1;
        LinearColor foreground{1, 1, 1, 1};
        bool disabled = false;
        bool everyFrame = false;
        // 꼭짓점 픽셀 맞춤이다(52.2절 1 — 뿌리는 참).
        bool pixelSnap = true;
    };
    // 부모 맞춤 inherited 아래에서 이 요소와 자손이 쓰는 맞춤이다(Inherit면 그대로).
    bool ResolvePixelSnap(bool inherited) const noexcept;
    // root 위에서 받은 base로 시작해 root부터 이 요소의 부모까지 쌓은, 이 요소가 받는 상태다. 이
    // 요소가 root의 하위 트리가 아니면(root 자신 포함 안 됨) InvalidArgument다.
    Result<InheritedPaint> InheritedPaintFrom(const Element& root, const InheritedPaint& base,
                                              const ThemeColors& theme) const noexcept;
    // 이 요소(창 그리기 진입)가 list의 지연 항목(내용 [firstContent, 끝), 팝업 층 [firstPopup,
    // 끝))을 두 단계 순서로 그 위 layer에 그린다. 풀다가 들어온 항목도 이어 푼다. cache가 있으면 그
    // cache의 항목으로 기록한다(창 CacheRoot). base는 이 요소가 위에서 받은 상태다. highest는 그린
    // 최고 layer로 갱신된다. 성공·실패 모두 두 목록을 진입 길이로 되돌린다.
    Result<void> PaintDeferredQueue(PaintList& list, usize firstContent, usize firstPopup,
                                    int32& highest, CacheRoot* cache,
                                    const InheritedPaint& base) const noexcept;
    // 지연 요소 하나를 풀 때 그린다(PaintDeferredQueue의 한 항목).
    Result<void> PaintDeferredEntry(PaintList& list, const Element& element, int32& highest,
                                    CacheRoot* cache, const InheritedPaint& base) const noexcept;
    // 이 요소와 자손 가상 목록의 붙은 행 수다(같은 방식으로 조상 사슬에 더하고 뺀다 — 53.10.4절).
    usize subtreeListRows_ = 0;
    // 자기 몫의 지연 수를 조상 사슬(자신 포함)에 더하거나 뺀다.
    void AdjustDeferredCount(bool added) noexcept;
    // 실제 지연 단계가 before에서 바뀌었으면 지연 수·그리기 계획·입력 경로를 맞춘다.
    void NotePaintDeferralChanged(PaintDeferral before) noexcept;
    // hit 자식을 순서대로 걸어 지연 요소를 단계별 목록 끝에 넣는다(지연 요소에서 멈춘다). 숨거나
    // 접히거나 HitTestInvisible인 요소 아래는 맞지 않으므로 내려가지 않는다(48.3절).
    Result<void> CollectDeferredHits(Array<Element*>& content,
                                     Array<Element*>& popups) const noexcept;
    // 단계에 맞는 목록 끝에 넣는다.
    static Result<void> PushDeferredHit(Element& element, Array<Element*>& content,
                                        Array<Element*>& popups) noexcept;

    Array<SharedPtr<Element>> children_;
    Element* parent_ = nullptr;
    Geometry geometry_{};
    AffineTransform2D renderTransform_{};
    Vec2 renderPivot_{};
    uint8 cursorOverride_ = NoCursorOverride;
    float renderOpacity_ = 1;
    ColorRef foregroundColor_{ColorSource::Foreground};
    ColorRef inheritedForeground_{ColorSource::Foreground};
    bool hasRenderTransform_ = false;
    Vec2 desiredSize_{};
    Vec2 desiredSeenByParent_{};
    float measuredScale_ = 0;
    bool layoutDirty_ = true;
    bool measureChildren_ = true;
    bool arrangeDirty_ = true;
    bool volatile_ = false;
    bool forceVolatile_ = false;
    Geometry allotted_{};
    // MeasureToPlace가 잰 폭(음수면 없음)과 그 크기다.
    struct WidthMeasurement {
        Vec2 size{};
        float width = -1;
        bool filling = false;
    };

    // 최근에 잰 둘이다(앞이 더 최근). 스크롤 막대의 칸을 두는 폭과 두지 않는 폭처럼 한 부모가 두
    // 폭을 번갈아 재도 다시 재지 않는다. 측정·배치 요청이 지운다.
    WidthMeasurement measurements_[2];
    void ForgetMeasurements() noexcept;
    uint64 paintRevision_ = 0;
    uint64 subtreePaintRevision_ = 0;
    uint64 planRevision_ = 0;
    // 자신이나 자손의 volatile 여부가 바뀐 횟수다(cache root가 그리기 계획과 따로 본다).
    uint64 volatilityRevision_ = 0;
    Visibility visibility_ = Visibility::Visible;
    FlowDirectionPreference flowPreference_ = FlowDirectionPreference::Inherit;
    // ComputeFlowDirection cache와 그 세대(0은 cache 없음)다.
    mutable FlowDirection flowCache_ = FlowDirection::LeftToRight;
    mutable uint32 flowCacheRevision_ = 0;
    // 지난 Arrange 때의 흐름 방향이다. 다르면 기하가 같아도 다시 배치한다.
    FlowDirection arrangedFlow_ = FlowDirection::LeftToRight;
    bool enabled_ = true;
    ElementClipping clipping_ = ElementClipping::Inherit;
    PixelSnapping pixelSnapping_ = PixelSnapping::Inherit;
    // OnDemand의 지난 배치 넘침 판정이다(원하는 크기가 할당보다 1 넘게 큰 축이 있음).
    bool clipOverflow_ = false;
    // SetClipBarrier 값이다.
    bool clipBarrier_ = false;
    // WatchHostAttachment를 불렀는지다.
    bool watchesHostAttachment_ = false;
    // SetPaintDeferral 값과 SetHostedPopupLayer 표시다(실제 단계는 GetPaintDeferral).
    PaintDeferral paintDeferral_ = PaintDeferral::None;
    bool hostedPopup_ = false;
    // 초점 외곽선을 켠 사용자 수다.
    uint8 focusOutlines_ = 0;
};

// Element 하향 변환이다(Docs/Design/UiToolkit 20.10절 CB2 — UE StaticCastSharedRef + 형식 검사).
// T가 ROCKS_UI_ELEMENT를 빠뜨리면(부모 형식 정보가 상속되어 잘못된 변환이 통과하는 일) 컴파일
// 오류다.
//   - ElementCast: 아니면 nullptr이다.
//   - StaticElementCast: 형식이 맞다고 아는 곳이다. Release 밖에서 assert한다.
//
// 사용 예:
//   if (auto* button = ElementCast<Button>(element)) { button->SetEnabled(false); }
//   auto& editor = StaticElementCast<EditableText>(*live);
namespace detail {

inline bool SameElementTypeName(const char* x, const char* y) noexcept {
    while (*x && *x == *y) {
        ++x;
        ++y;
    }

    return *x == *y;
}

// 주소가 같거나, 주소가 달라도(모듈마다 생긴 정적 사본) 부모 사슬 전체의 이름이 같으면 같은
// 형식이다. 이름은 이름공간 없는 클래스 이름이라 UI 모듈 안에서 겹치면 안 된다(policy
// ui-element-name이 막는다).
inline bool SameElementType(const ElementType& a, const ElementType& b) noexcept {
    const ElementType* x = &a;
    const ElementType* y = &b;
    while (x && y) {
        if (x == y) {
            return true;
        }

        if (!SameElementTypeName(x->name, y->name)) {
            return false;
        }

        x = x->parent;
        y = y->parent;
    }

    return x == y;
}

} // namespace detail

template <typename T>
bool Element::IsA() const noexcept {
    static_assert(IsSameV<typename T::ThisClass, T>, "Element type is missing ROCKS_UI_ELEMENT");
    const ElementType& wanted = T::StaticType();
    for (const ElementType* type = &GetType(); type; type = type->parent) {
        if (detail::SameElementType(*type, wanted)) {
            return true;
        }
    }

    return false;
}

template <typename T>
T* ElementCast(Element* element) noexcept {
    return element && element->IsA<T>() ? static_cast<T*>(element) : nullptr;
}

template <typename T>
const T* ElementCast(const Element* element) noexcept {
    return element && element->IsA<T>() ? static_cast<const T*>(element) : nullptr;
}

template <typename T>
T& StaticElementCast(Element& element) noexcept {
#if !ROCKS_BUILD_RELEASE
    ROCKS_ASSERT(element.IsA<T>());
#endif
    return static_cast<T&>(element);
}

template <typename T>
const T& StaticElementCast(const Element& element) noexcept {
#if !ROCKS_BUILD_RELEASE
    ROCKS_ASSERT(element.IsA<T>());
#endif
    return static_cast<const T&>(element);
}

template <typename T>
T* StaticElementCast(Element* element) noexcept {
#if !ROCKS_BUILD_RELEASE
    ROCKS_ASSERT(!element || element->IsA<T>());
#endif
    return static_cast<T*>(element);
}

template <typename T>
const T* StaticElementCast(const Element* element) noexcept {
#if !ROCKS_BUILD_RELEASE
    ROCKS_ASSERT(!element || element->IsA<T>());
#endif
    return static_cast<const T*>(element);
}

} // namespace rocks::ui

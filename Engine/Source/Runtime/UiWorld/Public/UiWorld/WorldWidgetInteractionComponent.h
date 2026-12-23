#pragma once

#include <Collision/CollisionTypes.h>
#include <Object/Event.h>
#include <Object/ObjectRefs.h>
#include <UiWorld/WidgetInteractionSource.h>
#include <UiWorld/WorldWidgetComponent.h>
#include <World/Physics/HitResult.h>
#include <World/SceneComponent.h>

namespace rocks::ui {

// 광선으로 월드 공간 위젯을 가리키고 누르는 가상 포인터다(UE UWidgetInteractionComponent —
// Docs/Design/UiToolkit 53.11.5절). 매 Tick 광선을 쏘아 맞힌 WorldWidgetComponent에 포인터 이동을
// 보내고, 게임 코드가 단추·키·글자·휠을 이 컴포넌트에 전한다.
//
// 누른 채 다른 위젯으로 넘어가면 누름을 잡은(capture) 위젯이 놓을 때까지 이동과 놓음을 받는다.
// 키는 이 포인터의 focus를 가진 위젯으로 간다. 소유 Actor에 붙은 프리미티브는 광선을 막지 않지만
// 월드 위젯은 맞는다. 꺼지거나 파괴되면 누름을 취소하고 hover와 focus를 지운다.
//
// 사용 예(손에 든 레이저 포인터):
//   auto pointer = world.AddComponent<WorldWidgetInteractionComponent>(hand);
//   world.With<WorldWidgetInteractionComponent>(pointer.Value(), [](auto& laser) noexcept {
//       laser.SetInteractionDistance(300);
//       return laser.PressPointerKey(input::MouseButton::Left);   // 방아쇠를 당겼다
//   });
//
// 스레드: World의 게임 lane 전용이다.
ROCKS_CLASS(DisplayName = "World Widget Interaction", Category = "User Interface")
class ROCKS_UIWORLD_API WorldWidgetInteractionComponent final : public SceneComponent {
    ROCKS_GENERATED_BODY()
public:
    // 첫 가상 사용자의 UI 사용자 번호다(UE FSlateApplication::CursorUserIndex 뒤 가상 사용자 — 8).
    // 그 아래는 실제 플레이어가 쓴다.
    static constexpr uint32 FirstVirtualUser = 8;

    explicit WorldWidgetInteractionComponent(Allocator& allocator) noexcept;

    // 가리키는 위젯 컴포넌트가 바뀌었다(새 것, 옛 것 — 없으면 null 참조).
    ROCKS_PROPERTY(Category = "Interaction", Params = "widget,previousWidget")
    Event<WeakObjectRef<WorldWidgetComponent>, WeakObjectRef<WorldWidgetComponent>>
        hoveredWidgetChanged;

    // --- 설정 ---

    void SetSource(WidgetInteractionSource source) noexcept;
    WidgetInteractionSource Source() const noexcept;
    // 광선 길이(cm)다. 오류: 0 이하이거나 유한하지 않으면 InvalidArgument.
    Result<void> SetInteractionDistance(double centimeters) noexcept;
    double InteractionDistance() const noexcept;
    void SetTraceChannel(CollisionChannel channel) noexcept;
    CollisionChannel TraceChannel() const noexcept;
    // 가상 사용자와 포인터 번호다. 같은 위젯을 따로 누르려면 둘 중 하나가 달라야 한다. 바꾸면 옛
    // 번호의 누름·hover·focus를 놓는다.
    void SetVirtualUser(uint32 userIndex, uint32 pointerIndex) noexcept;
    // UI에 보내는 사용자 번호다(FirstVirtualUser + 번호).
    uint32 VirtualUser() const noexcept;
    uint32 PointerIndex() const noexcept;
    // 끄면 Tick이 광선을 쏘지 않는다(누름·키는 마지막 위젯으로 계속 간다).
    void SetHitTesting(bool enabled) noexcept;
    bool IsHitTesting() const noexcept;
    // Custom 소스가 쓸 hit다. 맞은 컴포넌트와 impactPoint가 필요하고, traceStart·traceEnd가 있으면
    // 그 방향을 쓴다.
    void SetCustomHitResult(const HitResult& hit) noexcept;

    // --- 입력. 모두 위젯이 처리했으면 참이다. 키·단추 열거형이 스크립트 타입이 아니라 스크립트에는
    // 아직 노출하지 않는다 ---

    // 가리키는 위젯을 누른다. 이미 누른 단추면 거짓이다.
    Result<bool> PressPointerKey(input::MouseButton button) noexcept;
    // 누른 단추를 놓는다. 누르지 않은 단추면 거짓이다.
    Result<bool> ReleasePointerKey(input::MouseButton button) noexcept;
    // focus를 가진 위젯에 키를 보낸다. 보조 키(Shift·Ctrl)도 이것으로 누르고 놓는다. 글자는
    // 만들지 않는다(SendText).
    Result<bool> PressKey(input::Key key, bool repeat) noexcept;
    Result<bool> ReleaseKey(input::Key key) noexcept;
    Result<bool> PressAndReleaseKey(input::Key key) noexcept;
    // focus를 가진 위젯에 글자를 하나씩 보낸다. 오류: 잘못된 UTF-8.
    Result<bool> SendText(StringView text) noexcept;
    // 가리키는 위젯에 휠을 보낸다(한 칸 1.0, 위가 +).
    Result<bool> ScrollWheel(float delta) noexcept;
    // component 안의 widget에 이 포인터의 focus를 준다. widget이 null이면 focus를 지운다. 오류:
    // Resolve 오류, 아직 만들지 않은 widget NotReady, 초점을 받지 못하는 요소의 오류.
    Result<void> SetFocus(ObjectHandle component, ObjectHandle widget) noexcept;

    // 지금 광선을 쏘아 포인터 이동을 보낸다. Tick이 부른다. 꺼져 있으면 아무것도 하지 않는다.
    Result<void> UpdatePointer() noexcept;
    // 누름을 취소하고 hover와 focus를 지운다.
    void ReleaseInput() noexcept;

    // --- 상태(마지막 광선) ---

    // 가리키는 위젯 컴포넌트다(없으면 null).
    ObjectHandle HoveredWidget() const noexcept;
    // 키를 받는 위젯 컴포넌트다(없으면 null).
    ObjectHandle FocusedWidget() const noexcept;
    // 가리키는 자리의 요소나 그 조상에 누를 수 있는 것(버튼·슬라이더·입력 칸)이 있는지다.
    ROCKS_FUNCTION(Pure, ScriptCallable) bool IsOverInteractable() const noexcept;
    // 가리키는 자리의 요소나 그 조상에 키보드 focus를 받는 것이 있는지다.
    ROCKS_FUNCTION(Pure, ScriptCallable) bool IsOverFocusable() const noexcept;
    // 가리키는 자리에 hit 판정되는 요소가 있는지다.
    ROCKS_FUNCTION(Pure, ScriptCallable) bool IsOverHitTestVisible() const noexcept;
    const HitResult& LastHitResult() const noexcept;
    // 마지막으로 맞힌 위젯 좌표다. 아무것도 맞지 않은 동안은 앞 값이 남는다.
    ROCKS_FUNCTION(Pure, ScriptCallable) Vec2 LocalHitLocation() const noexcept;

    void OnTick(const TickContext& context) noexcept override;
    void OnDisable() noexcept override;
    void OnDestroy(EndPlayReason reason) noexcept override;

private:
    // 이번 광선을 정하고 맞은 위젯 컴포넌트를 찾는다(없으면 null).
    Result<ObjectHandle> Trace() noexcept;
    // 광선의 시작점과 방향이다. 소유 플레이어의 시점이 없으면 거짓이다.
    bool MakeRay(Vec3d& origin, Vec3d& direction) noexcept;
    const WorldWidgetPlayerView* OwnerPlayerView() const noexcept;
    // 소유 Actor의 부착 트리에서 월드 위젯이 아닌 프리미티브를 모은다.
    Result<void> CollectIgnored(Array<ObjectHandle>& ignored) const noexcept;
    bool CanInteract(const WorldWidgetComponent& component) const noexcept;
    void SetHovered(ObjectHandle component) noexcept;
    void ReadHoverState() noexcept;
    // 누름을 잡은 위젯이 있으면 그것, 없으면 가리키는 위젯이다.
    ObjectHandle PointerTarget() noexcept;
    Result<bool> RoutePointer(ObjectHandle target, PointerEventType type, input::MouseButton button,
                              float wheel) noexcept;
    Result<bool> RouteKeyEvent(const input::InputEvent& event) noexcept;
    // focus가 component의 창으로 옮겨 갔다(null이면 없음). 옛 창의 focus를 지운다.
    void MoveFocusTo(ObjectHandle component) noexcept;

    ROCKS_PROPERTY(ReadOnly, Name = "source", Edit, Category = "Interaction",
                   Help = "Where the ray that points at widgets comes from.")
    WidgetInteractionSource source_ = WidgetInteractionSource::World;
    ROCKS_PROPERTY(ReadOnly, Name = "interactionDistance", Edit, Category = "Interaction", Min = 1,
                   Units = "Centimeters", Help = "Longest distance at which widgets can be used.")
    double interactionDistance_ = 500.0;
    ROCKS_PROPERTY(ReadOnly, Name = "traceChannel", Edit, Category = "Interaction",
                   Help = "Collision channel of the ray.")
    CollisionChannel traceChannel_ = CollisionChannel::Visibility;
    ROCKS_PROPERTY(ReadOnly, Name = "virtualUserIndex", Edit, Category = "Interaction",
                   Help = "Virtual user that owns hover, presses and focus.")
    uint32 virtualUserIndex_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "pointerIndex", Edit, Category = "Interaction",
                   Help = "Pointer of the virtual user, such as one per finger.")
    uint32 pointerIndex_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "hitTesting", Edit, Category = "Interaction",
                   Help = "Trace for widgets every tick.")
    bool hitTesting_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "showDebug", Edit, Category = "Debugging",
                   Help = "Draw the ray and the hit point.")
    bool showDebug_ = false;

    ROCKS_NATIVE() HitResult customHit_ {};
    ROCKS_NATIVE() HitResult lastHit_ {};
    ROCKS_NATIVE() Vec3d rayOrigin_ {};
    ROCKS_NATIVE() Vec3d rayDirection_ {};
    ROCKS_NATIVE() Vec2 localHit_ {};
    ROCKS_NATIVE() ObjectHandle hovered_;
    ROCKS_NATIVE() ObjectHandle pressed_;
    ROCKS_NATIVE() ObjectHandle focused_;
    // 누른 단추 묶음이다(MouseButton 값 번째 bit).
    ROCKS_NATIVE() uint8 pressedButtons_ = 0;
    ROCKS_NATIVE() bool overInteractable_ = false;
    ROCKS_NATIVE() bool overFocusable_ = false;
    ROCKS_NATIVE() bool overHitTestVisible_ = false;
    ROCKS_NATIVE() bool missingPlayerNoted_ = false;
};

} // namespace rocks::ui

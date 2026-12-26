#pragma once

#include <Base/Compiler.h>
#include <Object/ClassRef.h>
#include <Object/SoftObjectRef.h>
#include <UiFramework/Application/Application.h>
#include <UiWidget/Core/UserWidget.h>
#include <UiWidget/Core/WidgetAsset.h>
#include <UiWorld/WidgetGeometryMode.h>
#include <UiWorld/WidgetSpace.h>
#include <UiWorld/WidgetTimingPolicy.h>
#include <UiWorld/WorldWidgetPlayerView.h>
#include <WorldIntegration/Components/MeshComponent.h>

namespace rocks::ui {

// 위젯 하나를 월드의 면이나 플레이어 화면에 보이는 컴포넌트다(UE UWidgetComponent —
// Docs/Design/UiToolkit 53.11.3절). 면은 +X 앞쪽에서 보고, UI의 오른쪽은 로컬 -Y, 아래쪽은 -Z이며
// 한 픽셀은 로컬 1 cm다.
//
// 충돌: 월드 공간이면 지금 그리기 크기의 얇은 상자 하나이고 기본 프로필은 UI다. World 질의
// (LineTraceAll)로 찾은 뒤 RayToLocal로 위젯 좌표를 얻는다. 화면 공간이면 충돌과 bounds가 없다.
//
// 크기: DrawAtDesiredSize가 꺼져 있으면 CurrentDrawSize는 DrawSize다. 켜져 있으면 배치한 위젯이
// 원하는 크기(정수로 반올림)이고, 첫 배치 전과 원하는 크기가 0인 동안은 0이라 충돌도 그림도 없다.
//
// 사용 예:
//   auto panel = world.AddComponent<WorldWidgetComponent>(actor);
//   world.With<WorldWidgetComponent>(panel.Value(), [](WorldWidgetComponent& widget) noexcept {
//       (void)widget.SetDrawSize({400, 200});
//       return widget.SetWidgetClass(ClassRef<UserWidget>::Of<DoorPanel>());   // 시작할 때 만든다
//   });
//
// 에디터에서 만든 위젯은 widget.SetWidgetAsset(asset)으로 건다. 준비는 World의
// WorldWidgetSubsystem이 막지 않고 하며, 그동안 GetWidget은 null이다.
//
// 그리기: World의 WorldWidgetSubsystem이 등록된 컴포넌트를 모아 그리고 화면에 놓는다(다시 그리는
// 조건은 그 헤더). 입력은 호출자가 전달한 플레이어의 레이를 사용한다. GPU 장치를 소유하지 않는다.
// 스레드: World의 게임 lane 전용이다.
ROCKS_CLASS(DisplayName = "World Widget", Category = "User Interface")
class ROCKS_UIWORLD_API WorldWidgetComponent final : public MeshComponent {
    ROCKS_GENERATED_BODY()
public:
    explicit WorldWidgetComponent(Allocator& allocator) noexcept;

    // 보일 위젯을 직접 정한다. null이면 비운다. 준비하던 위젯 에셋은 그만둔다. 오류: World
    // 밖(WrongContext), UserWidget이 아닌 handle.
    Result<void> SetWidget(ObjectHandle widget) noexcept;
    ObjectHandle GetWidget() const noexcept;
    // 게임 World에서 시작할 때 위젯이 없으면 만들 클래스다(UE InitWidget). 시작한 뒤 다른 값으로
    // 바꾸면 지금 위젯을 버리고 새로 만든다(UE SetWidgetClass). 위젯 에셋이 있으면 쓰지 않는다.
    // 오류: 위젯 만들기 실패(값은 바뀌고 위젯은 없다).
    Result<void> SetWidgetClass(ClassRef<UserWidget> type) noexcept;
    ClassRef<UserWidget> WidgetClass() const noexcept;
    // widgetClass와 같되 에디터에서 만든 위젯 에셋이다(53.11.3절 7항). 빈 참조면 widgetClass로
    // 돌아간다. 읽지 못하면 Error를 남기고 위젯 없이 둔다. 오류: 하위 객체 경로가 있음
    // InvalidArgument, 할당 실패(값은 그대로), 준비를 시작하지 못함(값은 바뀌고 위젯은 없다 —
    // World에 WorldWidgetSubsystem이나 AssetManager가 없으면 Unsupported).
    //
    // 사용 예:
    //   SoftObjectRef<WidgetAsset> design(allocator);
    //   design.asset = healthBarAsset;
    //   auto shown = widget.SetWidgetAsset(design);
    Result<void> SetWidgetAsset(const SoftObjectRef<WidgetAsset>& asset) noexcept;
    const SoftObjectRef<WidgetAsset>& GetWidgetAsset() const noexcept;

    Result<void> SetDrawSize(Vec2 pixels) noexcept;
    Vec2 DrawSize() const noexcept;
    // 지금 그리는 크기다(위 설명). 좌표·충돌·표면은 모두 이 값을 쓴다.
    Vec2 CurrentDrawSize() const noexcept;
    void SetDrawAtDesiredSize(bool enabled) noexcept;
    bool DrawsAtDesiredSize() const noexcept;
    Result<void> SetPivot(Vec2 pivot) noexcept;
    Vec2 Pivot() const noexcept;
    void SetGeometryMode(WidgetGeometryMode mode) noexcept;
    WidgetGeometryMode GeometryMode() const noexcept;
    // 원통이 도는 각이다. 오류: 1–180도 밖(InvalidArgument).
    Result<void> SetCylinderArcAngle(float degrees) noexcept;
    float CylinderArcAngle() const noexcept;
    void SetScreenSpace(bool enabled, uint32 playerId = 0) noexcept;
    bool IsScreenSpace() const noexcept;
    uint32 PlayerId() const noexcept;

    // 켜면 게임 화면의 마우스·터치·키보드를 직접 받는다(UE ReceiveHardwareInput — 53.11.6절).
    // 앞면만 받고, 화면 UI와 장면 물체에 가리면 받지 않는다.
    void SetReceiveHardwareInput(bool enabled) noexcept;
    bool ReceivesHardwareInput() const noexcept;
    // 끄면 눌러도 키보드 focus를 받지 않는다(UE bWindowFocusable).
    void SetWindowFocusable(bool focusable) noexcept;
    bool IsWindowFocusable() const noexcept;

    // 월드 공간 위젯을 다시 그리는 규칙이다(UE RedrawTime·bManuallyRedraw·TickWhenOffscreen·
    // TimingPolicy). 간격은 ms이고 0이면 매 프레임이다.
    void SetRedrawInterval(uint32 milliseconds) noexcept;
    uint32 RedrawInterval() const noexcept;
    // 켜면 RequestRedraw를 부른 다음에만 그린다.
    void SetManualRedraw(bool enabled) noexcept;
    bool IsManualRedraw() const noexcept;
    void SetTickWhenOffscreen(bool enabled) noexcept;
    bool TicksWhenOffscreen() const noexcept;
    void SetTimingPolicy(WidgetTimingPolicy policy) noexcept;
    WidgetTimingPolicy TimingPolicy() const noexcept;
    // 다음 그리기 차례에 다시 그린다(UE RequestRedraw). 숨었거나 간격이 남았으면 그때까지 남는다.
    ROCKS_FUNCTION(ScriptCallable) void RequestRedraw() noexcept;
    bool IsRedrawRequested() const noexcept;
    // 부탁을 지운다(WorldWidgetSubsystem이 그리기 직전에 부른다).
    void TakeRedrawRequest() noexcept;

    // 가상 창의 배치를 먼저 갱신한 뒤 표면 패스를 준비한다. 할당에 실패하면 다음 프레임에
    // 재시도한다.
    Result<void> PrepareWindow() noexcept;
    Application& WindowApplication() noexcept;
    SharedPtr<Element> WindowRoot() const noexcept;
    // 만든 Element를 놓는다(UE ReleaseResources). 위젯은 남고 다음 그리기가 다시 만든다.
    void ReleaseElements() noexcept;

    // 양방향 레이를 면에 투사한다. 평행·후방이거나 원통에 닿지 않으면 NotFound다. 경계 밖 좌표는
    // capture에 쓰인다. 원통이면 두 교점 가운데 호 위의 것을 고르고, 둘 다 밖이면 먼 쪽이다.
    // distance를 주면 맞은 점이 origin + direction × distance가 되는 값을 적는다.
    Result<Vec2> RayToLocal(Vec3d origin, Vec3d direction,
                            double* distance = nullptr) const noexcept;
    Result<bool> RoutePointerRay(Vec3d origin, Vec3d direction, PointerEvent event) noexcept;
    // 키·글자·패드 상태를 위젯 창의 focus로 보낸다. 처리했으면 참이다.
    Result<bool> RouteVirtualKey(uint32 userId, const input::InputEvent& event) noexcept;
    // 이 컴포넌트와 소유 Actor가 모두 켜져 있는지다. Actor만 꺼도 위젯은 보이거나 입력을 받지
    // 않는다.
    bool IsWidgetActive() const noexcept;

    // 화면 공간 위젯을 그 플레이어의 canvas에 놓는다. 컴포넌트 위치를 view로 투영한 픽셀을 정수로
    // 맞추고(위젯이 픽셀 맞춤을 껐으면 그대로) scale(UI 1 단위의 픽셀)로 나눈다. orderByDistance면
    // 먼 위젯이 아래다. 카메라 뒤·숨김·비활성이면 떼고 거짓이다. 위치가 화면 밖이어도 위젯 일부가
    // 보일 수 있으므로 놓는다(UE와 같다). 다른 플레이어의 위젯이면 아무것도 하지 않고 거짓이다.
    Result<bool> ProjectToPlayer(uint32 playerId, const WorldWidgetPlayerView& view, float scale,
                                 bool orderByDistance,
                                 const SharedPtr<AnchorCanvas>& layer) noexcept;
    // 화면에서 뗀다. 놓이지 않았으면 아무것도 하지 않는다.
    void RemoveFromScreen() noexcept;
    // 평면의 좌상·우상·좌하 순서다. 역변환 hit와 같은 피벗·크기·WorldMatrix를 쓴다.
    void PlaneCorners(Vec3d& topLeft, Vec3d& topRight, Vec3d& bottomLeft) const noexcept;

    StringView DefaultCollisionProfileName() const noexcept override {
        return "UI";
    }

    // 지금 크기의 상자다(UE UpdateBodySetup). 화면 공간이거나 크기가 0이면 비어 있다.
    Result<void> BuildBodyGeometry(BodyGeometry& geometry) const noexcept override;
    CollisionShape GetCollisionShape(double inflation) const noexcept override;
    void OnStart() noexcept override;
    void OnDisable() noexcept override;
    void OnDestroy(EndPlayReason reason) noexcept override;

protected:
    Result<void> OnRegister() noexcept override;
    void OnUnregister() noexcept override;
    bool TryLocalBounds(ComponentBounds& local) const noexcept override;
    // 편집한 크기·모양·공간·플레이어를 그림, 충돌과 화면 층에 맞춘다.
    void ApplyEditEffects(uint16 effects) noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

private:
    // 위젯이 없으면 widgetAsset_을 준비하거나 widgetClass_로 만든다. 둘 다 없으면 아무것도 하지
    // 않는다.
    Result<void> CreateConfiguredWidget() noexcept;
    Result<void> CreateWidgetFromClass() noexcept;
    // 위젯이 바뀐 것을 WorldWidgetSubsystem에 알린다.
    void NotifyWidgetChanged() noexcept;
    // widget의 트리에 글꼴 서비스가 없으면 게임 화면의 것(GameViewportUiSubsystem::TextShaper)을
    // 준다. 그것도 없으면 그대로 둔다(글자가 있는 위젯은 그리기가 NotReady로 실패한다).
    Result<void> ProvideTextShaper(ObjectRegistry& objects, UserWidget& widget) noexcept;
    // 지금 크기를 바꾸고, 바뀌었으면 충돌과 bounds를 맞춘다.
    void ApplyDrawSize(Vec2 size) noexcept;
    void RefreshShape() noexcept;
    // 면의 로컬 y 너비다(원통이면 현의 길이 — UE ComputeComponentWidth).
    double PlaneWidth() const noexcept;
    Result<Vec2> CylinderRayToLocal(const Vec3d& at, const Vec3d& ray,
                                    double* distance) const noexcept;
    Result<void> EnsureRoot() noexcept;
    // 지금 공간에 맞게 화면 층에서 떼고 창 root를 다시 정한다.
    void RefreshLayer() noexcept;
    // 크기·모양·공간·플레이어 필드의 Apply다.
    void OnLayoutFieldAssigned() noexcept;
    void DetachLayer() noexcept;
    // 창을 비운다. 가져온 Element는 owner 위젯의 명시 ReleaseElements로 푼다(UE
    // UWidgetComponent::ReleaseResources — Docs/Design/UiToolkit 21.4절).
    void ResetWindow(ObjectHandle owner) noexcept;
    ROCKS_PROPERTY(ReadOnly, Name = "widget", Edit, Category = "User Interface")
    ObjectRef<UserWidget> widget_;
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "widgetClass", Edit, Category = "User Interface",
                   Help = "Widget class created when the game starts and no widget is set.")
    ClassRef<UserWidget> widgetClass_;
    ROCKS_SETTER(AssignWidgetClass, widgetClass_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "widgetAsset", Edit, Category = "User Interface",
                   Help = "Widget asset created when the game starts and no widget is set. It is "
                          "used instead of the widget class.")
    SoftObjectRef<WidgetAsset> widgetAsset_;
    ROCKS_SETTER(AssignWidgetAsset, widgetAsset_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnLayoutFieldAssigned", Name = "drawSize", Edit,
                   Category = "User Interface", Min = 1)
    Vec2 drawSize_{500, 500};
    ROCKS_SETTER(AssignDrawSize, drawSize_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnLayoutFieldAssigned", Name = "drawAtDesiredSize",
                   Edit, Category = "User Interface",
                   Help = "Draw at the size the widget asks for instead of the draw size.")
    bool drawAtDesiredSize_ = false;
    ROCKS_SETTER(AssignDrawAtDesiredSize, drawAtDesiredSize_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnLayoutFieldAssigned", Name = "pivot", Edit,
                   Category = "User Interface", Min = 0, Max = 1)
    Vec2 pivot_{0.5f, 0.5f};
    ROCKS_SETTER(AssignPivot, pivot_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnLayoutFieldAssigned", Name = "space", Edit,
                   Category = "User Interface")
    WidgetSpace space_ = WidgetSpace::World;
    ROCKS_SETTER(AssignSpace, space_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnLayoutFieldAssigned", Name = "playerId", Edit,
                   Category = "Interaction", EnableIf = "space == WidgetSpace::Screen",
                   Help = "Local player whose screen draws the widget in screen space.")
    uint32 playerId_ = 0;
    ROCKS_SETTER(AssignPlayerId, playerId_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnLayoutFieldAssigned", Name = "geometryMode", Edit,
                   Category = "User Interface", EnableIf = "space == WidgetSpace::World",
                   Help = "Shape of the surface the widget is drawn on.")
    WidgetGeometryMode geometryMode_ = WidgetGeometryMode::Plane;
    ROCKS_SETTER(AssignGeometryMode, geometryMode_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnLayoutFieldAssigned", Name = "cylinderArcAngle",
                   Edit, Category = "User Interface", Min = 1, Max = 180, Units = "Degrees",
                   EnableIf = "geometryMode == WidgetGeometryMode::Cylinder",
                   Help = "Angle the cylinder surface covers.")
    float cylinderArcAngle_ = 180.0f;
    ROCKS_SETTER(AssignCylinderArcAngle, cylinderArcAngle_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "redrawInterval", Edit, Category = "Rendering",
                   Units = "Milliseconds", EnableIf = "space == WidgetSpace::World",
                   Help = "Time between redraws of the widget; 0 redraws every frame.")
    uint32 redrawInterval_ = 0;
    ROCKS_SETTER(AssignRedrawInterval, redrawInterval_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "manualRedraw", Edit, Category = "Rendering",
                   EnableIf = "space == WidgetSpace::World",
                   Help = "Redraw only after a redraw is requested.")
    bool manualRedraw_ = false;
    ROCKS_SETTER(AssignManualRedraw, manualRedraw_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "tickWhenOffscreen", Edit, Category = "Rendering",
                   EnableIf = "space == WidgetSpace::World",
                   Help = "Keep redrawing the widget while no player sees it.")
    bool tickWhenOffscreen_ = false;
    ROCKS_SETTER(AssignTickWhenOffscreen, tickWhenOffscreen_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "timingPolicy", Edit, Category = "Rendering",
                   EnableIf = "space == WidgetSpace::World",
                   Help = "Clock that drives the redraw interval and widget animations.")
    WidgetTimingPolicy timingPolicy_ = WidgetTimingPolicy::RealTime;
    ROCKS_SETTER(AssignTimingPolicy, timingPolicy_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "receiveHardwareInput", Edit, Category = "Interaction",
                   EnableIf = "space == WidgetSpace::World",
                   Help = "Let players use the widget directly with the mouse, touch and keyboard.")
    bool receiveHardwareInput_ = false;
    ROCKS_SETTER(AssignReceiveHardwareInput, receiveHardwareInput_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "windowFocusable", Edit, Category = "Interaction",
                   Help = "Let the widget take keyboard focus when it is pressed.")
    bool windowFocusable_ = true;
    ROCKS_SETTER(AssignWindowFocusable, windowFocusable_)
    ROCKS_NATIVE() Vec2 currentDrawSize_ {};
    ROCKS_NATIVE() bool started_ = false;
    ROCKS_NATIVE() bool redrawRequested_ = true;
    ROCKS_NATIVE() Application window_;
    ROCKS_NATIVE() SharedPtr<Element> root_;
    ROCKS_NATIVE() WeakPtr<AnchorCanvas> layer_;
};

ROCKS_UIWORLD_API Result<void> RegisterUiWorldTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks::ui

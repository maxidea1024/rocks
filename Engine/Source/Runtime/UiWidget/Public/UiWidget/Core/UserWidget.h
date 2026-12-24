#pragma once

#include <UiWidget/Core/WidgetTree.h>
#include <UiWidget/Animation/UserWidgetAnimation.h>
#include <UiWidget/Core/ViewportWidgetOwner.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiWidget/Extensions/UserWidgetExtension.h>

namespace rocks::ui {

// 위젯 트리를 소유하는 게임 화면이다. 부착과 해제에 따라 OnConstruct와 OnDestruct가 호출된다.
ROCKS_CLASS()
class ROCKS_UIWIDGET_API UserWidget : public Widget {
    ROCKS_GENERATED_BODY()

public:
    explicit UserWidget(Allocator& allocator) noexcept;

    Result<void> Initialize(ObjectRegistry& objects) noexcept;
    ObjectHandle Tree() const noexcept;
    // 이 인스턴스의 확장 객체다(Docs/Design/UiToolkit 53.5.1절 1항 — UE GetExtension·AddExtension).
    // FindExtension은 type(파생 포함)인 첫 확장, 없으면 빈 handle이다. AddExtension은 type 확장을
    // 이 Widget 아래 만들어 붙이고, 이미 지난 수명 사건(Initialize·PreConstruct·Construct)의 hook을
    // 바로 부른다(UE UUserWidget::AddExtension). RemoveExtension은 목록에서 떼고 Construct된
    // 동안이면 OnDestruct를 부른다(UE RemoveExtension). 오류: type이 UserWidgetExtension 파생이
    // 아니면 TypeMismatch, 목록에 없는 handle NotFound, 생성·참조 오류는 그대로다.
    //
    // 사용 예:
    //   auto added = screen.AddExtension(objects, GeneratedType<ScoreExtension>::Id());
    ObjectHandle FindExtension(ObjectRegistry& objects, TypeId type) const noexcept;
    Result<ObjectHandle> AddExtension(ObjectRegistry& objects, TypeId type) noexcept;
    Result<void> RemoveExtension(ObjectRegistry& objects, ObjectHandle extension) noexcept;
    Span<const ObjectHandle> Extensions() const noexcept;
    // ViewModel 확장(WidgetViewModels)의 소스를 바꾸거나 읽는다(53.5.1절 3항 — UE
    // UMVVMView::SetViewModel). 확장이 없으면 NotFound다. 그 밖의 오류는
    // WidgetViewModels::SetViewModel·ViewModel과 같다.
    //
    // 사용 예:
    //   REQUIRE(screen.SetViewModel(objects, "Health", health.Handle()));
    Result<void> SetViewModel(ObjectRegistry& objects, StringView name,
                              ObjectHandle model) noexcept;
    Result<ObjectHandle> ViewModel(ObjectRegistry& objects, StringView name) const noexcept;
    // 생성 방식 GlobalCollection이 찾을 전역 모음(ViewModelCollection handle)이다(53.5.1절 10항).
    // 약한 handle이다(모음이 사라지면 찾기가 실패하고 소스는 null). 값이 없으면 outer 사슬의
    // 가장 가까운 조상 UserWidget 값을 쓴다(NearestViewModelCollection — 소유 플레이어와 같은
    // 규칙). 게임 viewport에 붙는 화면은 UiWorld GameViewModelCollection이 값을 준다. 다음
    // Construct부터 쓴다.
    //
    // 사용 예:
    //   screen.SetViewModelCollection(collection.Handle());
    void SetViewModelCollection(ObjectHandle collection) noexcept;
    ObjectHandle ViewModelCollectionHandle() const noexcept;
    // widget(UserWidget이면 그 값)에서 outer 사슬을 올라가 처음 만나는 값 있는 UserWidget의 전역
    // 모음이다. 없으면 빈 handle이다.
    static ObjectHandle NearestViewModelCollection(ObjectRegistry& objects,
                                                   ObjectHandle widget) noexcept;
    // 에셋에서 복제한 애니메이션은 화면 안에서 이름 또는 안정 ID로 조회한다.
    Result<ObjectHandle> FindAnimation(ObjectRegistry& objects, Guid id) const noexcept;
    Result<ObjectHandle> FindAnimation(ObjectRegistry& objects, StringView name) const noexcept;
    Result<SharedPtr<UserWidgetAnimation>>
    PlayAnimation(ObjectRegistry& objects, Guid animation,
                  WidgetAnimationPlayback options = {}) noexcept;

    // 현재 루트 아래의 NamedSlotWidget 이름을 정렬해 반환한다. 중첩 UserWidget은 자기 슬롯을 별도로
    // 공개한다.
    Result<Array<String>> GetSlotNames(ObjectRegistry& objects) const noexcept;
    // 없는 이름은 NotFound, 비어 있는 슬롯은 성공과 빈 핸들이다. content는 이 화면의 WidgetTree에서
    // 생성한다.
    Result<ObjectHandle> GetContentForSlot(ObjectRegistry& objects, StringView name) const noexcept;
    // 이 화면의 어느 이름 있는 슬롯이 content를 소유하는지 역으로 찾는다.
    Result<String> FindSlotForContent(ObjectRegistry& objects, ObjectHandle content) const noexcept;
    Result<bool> ContainsContent(ObjectRegistry& objects, ObjectHandle content) const noexcept;
    // 빈 핸들이면 제거한다. 교체에 실패하면 이전 내용과 슬롯의 네이티브 트리가 유지된다.
    Result<void> SetContentForSlot(ObjectRegistry& objects, StringView name,
                                   ObjectHandle content) noexcept;
    // 화면에 연결된 Application이 재생 중인 애니메이션의 시간을 진행한다(화면 트리에 붙은 뒤 부른다
    // — 붙은 트리의 Application을 찾는다, 26.3절. 아니면 NotReady).
    // PlayAnimation은 반환 전에 첫 평가를 한다 — 시작 콜백과 시작 시각(정방향 0, 역방향 끝)의
    // 이벤트 키 함수가 이 호출 안에서 불린다(53.6.3절 5항). QueuePlayAnimation은 다음 프레임
    // 시작까지 초기값·시작 콜백·시작 키 적용을 미룬다.
    Result<SharedPtr<UserWidgetAnimation>>
    PlayAnimation(ObjectRegistry& objects, const WidgetAnimation& clip,
                  WidgetAnimationPlayback options = {}) noexcept;
    Result<SharedPtr<UserWidgetAnimation>>
    QueuePlayAnimation(ObjectRegistry& objects, const WidgetAnimation& clip,
                       WidgetAnimationPlayback options = {}) noexcept;
    // 재생을 모두 멈춘다(재생마다 onEnded(Stopped)와 Finished 결합 — UE StopAllAnimations).
    void StopAllAnimations() noexcept;
    // 재생을 모두 콜백 없이 끝낸다(해체가 부른다 — UE TearDown, Docs/Design/UiToolkit/
    // 53-Ut6Completion/53.06-Uh2Design.ko.md 53.6.1절 3항). restoreState 재생은 값을 되돌린다.
    void CancelAllAnimations() noexcept;
    bool IsAnyAnimationPlaying() const noexcept;
    // 애니메이션 사건 결합을 더한다(UE BindToAnimationEvent — 53.6.1절 5항). animation은
    // 애니메이션 stable ID다. userTag가 None이면 모든 재생에, 아니면 그 tag 재생에만 부른다.
    // Started는 첫 평가 뒤, Finished는 끝(Finished·Stopped) 뒤다. 결합 id를 돌려준다. 오류: 빈
    // ID·빈 delegate·범위 밖 사건 InvalidArgument, 할당 실패 OutOfMemory.
    //
    // 사용 예:
    //   auto id = screen.BindToAnimationEvent(objects, fadeId, WidgetAnimationEvent::Finished,
    //                                         Delegate<void()>::CreateLambda(...));
    Result<uint64> BindToAnimationEvent(ObjectRegistry& objects, Guid animation,
                                        WidgetAnimationEvent event, Delegate<void()> callback,
                                        Name userTag = {}) noexcept;
    // 결합 하나를 지운다(없으면 NotFound).
    Result<void> UnbindFromAnimationEvent(uint64 binding) noexcept;
    // 그 애니메이션의 결합을 모두 지운다.
    void UnbindAllFromAnimation(Guid animation) noexcept;
    void ReleaseElements() noexcept override;
    // 호스트가 화면 또는 분할 화면 플레이어 영역에 배치한 캔버스에 부착한다.
    // 기본 배치는 영역 전체를 채우며 z 순서는 같은 영역의 화면 사이에서 비교한다.
    // owner가 있으면 이 Widget이 layer에서 떨어질 때(RemoveFromParent·ReleaseElements) 한 번
    // owner->OnViewportWidgetRemoved를 부른다(51.5절). 오류: layer가 없거나 zOrder가 유한하지
    // 않으면 InvalidArgument, 이미 패널 슬롯이나 viewport에 있으면 AlreadyExists.
    //
    // 사용 예:
    //   screen.AddToViewport(objects, playerLayer, 0, &viewportSubsystem);
    Result<void> AddToViewport(ObjectRegistry& objects, const SharedPtr<AnchorCanvas>& layer,
                               float zOrder = 0, ViewportWidgetOwner* owner = nullptr) noexcept;
    // 이 Widget을 붙인 viewport 소유자다. 붙지 않았거나 소유자 없이 붙었으면 null이다.
    ViewportWidgetOwner* ViewportOwner() const noexcept;
    // 소유자가 owner일 때만 통지 없이 소유자 포인터를 지운다. 떼기가 실패해 통지가 오지 않은
    // Widget을 소유자가 테이블에서 버릴 때 부른다(낡은 포인터가 남지 않게 — 51.5절 수명).
    //
    // 사용 예:
    //   screen.ForgetViewportOwner(this);   // 테이블 항목을 지운 뒤
    void ForgetViewportOwner(const ViewportWidgetOwner* owner) noexcept;

    // 이 화면의 소유 플레이어(LocalPlayer handle — UE SetPlayerContext·GetOwningLocalPlayer)다.
    // UiWidget은 Gameplay를 모르므로 handle만 든다(약한 참조 — 플레이어가 사라지면 Resolve가 실패).
    // 설정하면 자기 WidgetTree 안의 하위 UserWidget을 모두 덮어쓴다(UE 1426–1442행). 하위
    // UserWidget이 Element를 만들 때 값이 없으면 outer 사슬의 가장 가까운 조상 UserWidget 값을
    // 받는다(51.5절). 오류: 하위 Widget을 읽지 못하면 그 오류(앞서 바꾼 하위는 그대로 둔다).
    //
    // 사용 예:
    //   REQUIRE(hud.SetOwningPlayer(objects, localPlayer));
    Result<void> SetOwningPlayer(ObjectRegistry& objects, ObjectHandle localPlayer) noexcept;
    ObjectHandle OwningPlayer() const noexcept;
    // widget(UserWidget이면 그 값)에서 outer 사슬을 올라가 처음 만나는 UserWidget의 소유 플레이어를
    // 돌려준다. 없으면 빈 handle이다. WidgetPool이 대여하는 엔트리에 값을 줄 때 쓴다.
    // 패널 자식은 모두 같은 WidgetTree가 outer라(PanelWidget::AddChild가 강제) slot 부모 사슬을
    // 따로 보지 않는다.
    static ObjectHandle NearestOwningPlayer(ObjectRegistry& objects, ObjectHandle widget) noexcept;
    Result<void> SetViewportLayout(const CanvasSlot& placement) noexcept;
    CanvasSlot GetViewportLayout() const noexcept;
    Result<void> SetPositionInViewport(Vec2 position) noexcept;
    Result<void> SetDesiredSizeInViewport(Vec2 size) noexcept;
    Result<void> SetAnchorsInViewport(Vec2 minimum, Vec2 maximum) noexcept;
    Result<void> SetAlignmentInViewport(Vec2 alignment) noexcept;
    bool IsInViewport() const noexcept;
    Result<void> RemoveFromParent(ObjectRegistry& objects) noexcept override;
    void SetFocusable(bool focusable) noexcept;

    // 초기화는 게임 객체당 한 번, PreConstruct와 Construct는 화면을 다시 만들 때마다 호출한다.
    virtual void OnInitialized() noexcept;
    virtual void OnPreConstruct() noexcept;
    virtual void OnConstruct() noexcept;
    // Construct된 Element가 Application이 있는 트리에 붙었다(붙을 때마다, 첫 배치 전 — 확장
    // OnHostAttached 다음). OnConstruct에서는 아직 붙지 않았을 수 있으므로 Application::Find가
    // 필요한 일(프레임 타이머 걸기, 맨 아래로 넘기기)은 여기서 한다. Rocks hook이다(UE에 없다 —
    // Docs/Design/UiToolkit/53-Ut6Completion/53.09-Uh4Design.ko.md 53.9.5절 4항).
    virtual void OnHostAttached() noexcept;

    // true 또는 handled를 반환하면 해당 입력의 상위 위젯 전파를 끝낸다.
    virtual bool OnPreviewKey(uint32 user, const input::InputEvent& event) noexcept;
    virtual bool OnKey(uint32 user, const input::InputEvent& event) noexcept;
    virtual PointerReply OnPreviewPointer(const PointerEvent& event) noexcept;
    virtual PointerReply OnPointer(const PointerEvent& event) noexcept;
    virtual void OnFocusReceived(uint32 user) noexcept;
    virtual void OnFocusLost(uint32 user) noexcept;
    virtual void OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept;
    virtual Result<void> OnPaintOverlay(PaintList& list, const Geometry& geometry,
                                        int32 layer) const noexcept;
    bool IsFocusable() const noexcept;
    virtual void OnDestruct() noexcept;

protected:
    // Initialize가 WidgetTree를 만든 뒤 한 번, OnInitialized 앞에서 부른다(Docs/Design/UiToolkit
    // 51.7절 "UG3c 구현 세부" 5항). C++ UserWidget이 자기 기본 트리를 코드로 짓는 자리다(UE는 위젯
    // 블루프린트가 트리를 준다). 에셋으로 만든 인스턴스는 트리가 이미 있으므로 root가 비었을 때만
    // 짓는다. 기본 구현은 아무것도 하지 않는다. 오류면 Initialize가 그 오류로 실패한다.
    //
    // 사용 예:
    //   Result<void> OnInitializeTree(ObjectRegistry& objects) noexcept override {
    //       auto tree = objects.ResolveForWrite<WidgetTree>(objects.OwnerAccess(), Tree());
    //       ...  // root가 비었으면 ConstructWidget·SetRoot
    //   }
    virtual Result<void> OnInitializeTree(ObjectRegistry& objects) noexcept;
    Result<SharedPtr<Element>> BuildElement(ObjectRegistry& objects) noexcept final;
    void OnRebuilt(ObjectRegistry& objects) noexcept override;

private:
    friend class WidgetTemplate;
    friend struct UserWidgetTeardown;
    // 남은 미룬 해체(Docs/Design/UiToolkit 21.4절)를 지금 끝낸다: 애니메이션을 멈추고 OnDestruct를
    // 부른 뒤 루트 Widget의 Element를 놓는다(UE SObjectWidget::ResetWidget — NativeDestruct가
    // 먼저). 남은 해체가 없으면 아무 일도 없다. 다시 구성하기 전(BuildElement)과 대기열 항목이
    // 부른다.
    void FinishPendingTeardown(ObjectRegistry& objects) noexcept;
    // viewport 소유자에게 떨어짐을 한 번 알린다(부르기 전에 포인터를 지운다).
    void NotifyViewportOwnerRemoved() noexcept;
    // 소유 플레이어가 없으면 outer 사슬의 가장 가까운 조상 UserWidget 값을 받는다.
    void InheritOwningPlayer(ObjectRegistry& objects) noexcept;
    ROCKS_PROPERTY(ReadOnly, Name = "animations") ObjectRefArray<WidgetAnimation> animations_;
    // 확장 hook을 목록 사본 순서로 부른다(확장이 다른 확장을 더하거나 뗄 수 있다 — UE와 같다).
    void RunExtensionHook(ObjectRegistry& objects,
                          void (UserWidgetExtension::*hook)(ObjectRegistry&,
                                                            UserWidget&) noexcept) noexcept;
    // Destruct 순서다(UE NativeDestruct): 애니메이션 정지 → 사용자 OnDestruct → 확장 OnDestruct.
    void RunDestruct(ObjectRegistry& objects) noexcept;
    // Element가 호스트 묶음 있는 트리에 붙은 뒤 첫 배치 전에 확장과 사용자의
    // OnHostAttached를 부른다(Construct된 동안만 — 53.5.2절 8항). UserWidgetRoot가
    // UserWidgetTeardown을 거쳐 부른다.
    void NotifyHostAttached(ObjectRegistry& objects) noexcept;
    ROCKS_PROPERTY(Transient, ReadOnly, Name = "extensions")
    ObjectRefArray<UserWidgetExtension> extensions_;
    // 확장이 지금 PreConstruct·Construct된 상태다(UE bAreExtensionsPreConstructed·Constructed —
    // AddExtension이 지난 hook을 따라 부르고 RemoveExtension이 OnDestruct를 부를지 정한다).
    ROCKS_NATIVE() bool extensionsPreConstructed_ = false;
    ROCKS_NATIVE() bool extensionsConstructed_ = false;
    // 재생 목록·결합 묶음을 처음 쓸 때 만든다.
    Result<UserWidgetAnimationSet*> AnimationSet(ObjectRegistry& objects) noexcept;
    Result<SharedPtr<UserWidgetAnimation>> StartAnimation(ObjectRegistry& objects,
                                                          const WidgetAnimation& clip,
                                                          WidgetAnimationPlayback&& options,
                                                          bool queued) noexcept;
    ROCKS_NATIVE() SharedPtr<UserWidgetAnimationSet> animationPlayers_;
    ROCKS_PROPERTY(ReadOnly, Name = "focusable", Edit, Category = "Interaction",
                   DisplayName = "Is Focusable")
    bool focusable_ = false;
    ROCKS_NATIVE() bool initialized_ = false;
    ROCKS_NATIVE() WeakPtr<AnchorCanvas> viewportLayer_;
    ROCKS_NATIVE() ViewportWidgetOwner* viewportOwner_ = nullptr;
    // LocalPlayer handle이다(약한 참조 — GC가 따라가지 않는다).
    ROCKS_NATIVE() ObjectHandle owningPlayer_ {};
    // ViewModelCollection handle이다(약한 참조 — SetViewModelCollection).
    ROCKS_NATIVE() ObjectHandle viewModelCollection_ {};
    ROCKS_NATIVE() CanvasSlot viewportSlot_ {.anchorMax = {1, 1}, .offset = {}, .alignment = {} };
    ROCKS_PROPERTY(ReadOnly, Name = "widgetTree") ObjectRef<WidgetTree> tree_;
    // 미룬 해체 번호의 "없음" 마커다.
    static constexpr uint64 NoPendingTeardown = 0;
    // 남은 미룬 해체의 번호다. 대기열 항목은 자기 번호일 때만 해체한다 — 그 사이 다시 구성하면
    // BuildElement가 먼저 끝내고 번호를 지운다.
    ROCKS_NATIVE() uint64 pendingTeardown_ = NoPendingTeardown;
    ROCKS_NATIVE() uint64 teardownSerial_ = 0;
};

} // namespace rocks::ui

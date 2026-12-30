#pragma once

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Engine/Engine.h>
#include <UiWidget/Core/ViewportWidgetOwner.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/GameViewportWidgetSlot.h>

namespace rocks {

class AssetManager;
class GameInstance;

namespace ui {
class TextShaper;
} // namespace ui

// 게임 viewport에 붙인 UserWidget의 테이블이다(UE UGameViewportSubsystem — GameViewportSubsystem.h
// 52행, Docs/Design/UiToolkit 51.5절). 호스트가 EngineConfig::subsystems에 넣고(모듈 catalog에
// 등록하지 않는다) 게임 창의 GameViewportUi를 Attach로 건다. 창 없는 헤드리스·서버는 붙이지 않는다.
//
// Widget은 엔진 Registry(Engine::Objects)의 UserWidget handle이다. 붙인 Widget이 어느 길로
// 떨어지든(RemoveWidget·직접 RemoveFromParent·ReleaseElements·World 제거·플레이어 제거·Detach)
// 테이블이 맞다(ViewportWidgetOwner 통지).
//
// 사용 예:
//   auto* viewport = engine.GetSubsystem<GameViewportUiSubsystem>();
//   (void)viewport->Attach(gameViewportUi);
//   GameViewportWidgetSlot slot;
//   slot.world = world;
//   (void)viewport->AddWidgetForPlayer(hud, localPlayer, slot);
//
// 스레드: 엔진 게임 스레드 전용이다.
class ROCKS_UIWORLD_API GameViewportUiSubsystem final : public EngineSubsystem,
                                                        public ui::ViewportWidgetOwner {
public:
    GameViewportUiSubsystem() noexcept;
    ~GameViewportUiSubsystem() noexcept override;

    Result<void> Initialize(Engine& engine) noexcept override;
    // 붙은 Widget을 모두 뗀다(UserWidget에 낡은 소유자 포인터가 남지 않는다).
    void Deinitialize(Engine& engine) noexcept override;
    // 그 World의 자동 제거 Widget을 떼고, 끈 Widget의 World 포인터를 지운다.
    void OnWorldDestroyed(Engine& engine, World& world) noexcept override;

    // 게임 창을 건다. 이미 알려진 플레이어마다 layer를 만든다. viewport에 역참조를 남겨 붙은 채
    // 지워지면 스스로 떨어지게 한다. 두 번째 Attach는 AlreadyExists, Initialize 전은 NotReady,
    // layer 생성 오류는 그 오류(만든 layer를 되돌린다).
    Result<void> Attach(GameViewportUi& viewport) noexcept;
    // 붙은 Widget을 모두 떼고(표도 빈다) 플레이어 layer를 지운 뒤 창을 놓는다. 붙지 않았으면 아무
    // 것도 하지 않는다. 다시 Attach하면 빈 layer부터다. 떼는 동안 AddWidget은 Busy다.
    void Detach() noexcept;
    GameViewportUi* Viewport() const noexcept;
    // Attach·Detach마다 1씩 느는 세대 번호다. 창 Application을 참조하는 쪽(PlayerScreenUi의 화면
    // 라우터)이 붙은 창이 바뀐 것을 알아 그 참조를 버리는 데 쓴다(같은 주소의 새 창도 구분한다).
    uint64 AttachGeneration() const noexcept;

    // 붙이는 Widget이 사는 엔진 Registry(Engine::Objects)다. World Subsystem처럼 Engine을 직접 쥐지
    // 않는 쪽이 화면을 만들 때 쓴다. Initialize 전·Deinitialize 뒤는 null이다.
    //
    // 사용 예:
    //   ObjectRegistry* objects = viewports->Objects();
    ObjectRegistry* Objects() const noexcept;

    // 화면 mapping context(Screen::InputMapping)를 상주 lease로 쥘 AssetManager다(51.6절 "UG2c
    // 세부"). 호스트가 정한 것, 없으면 엔진의 EngineAssetsSubsystem Manager, 둘 다 없으면 null이다.
    // 호스트 지정은 엔진 밖 AssetManager로 읽은 에셋(시험·도구)을 위한 것이고 assets는 이
    // Subsystem보다 오래 살아야 한다(null은 해제). 엔진보다 오래 사는 assets에는 엔진 Subsystem
    // (InputIconSubsystem)이 엔진 allocator로 만든 준비 callback이 종료 뒤에도 Cancelled로 남아
    // 다음 Pump나 파괴 때 놓인다 — 그때까지 엔진 allocator가 살아 있어야 한다(51.7절 UG3a 4항).
    //
    // 사용 예:
    //   viewports->SetInputAssets(&toolAssets);
    void SetInputAssets(AssetManager* assets) noexcept;
    AssetManager* InputAssets() const noexcept;

    // viewport에 붙는 화면에 줄 전역 ViewModel 모음(ViewModelCollection handle — Docs/Design/
    // UiToolkit 53.5.1절 10항)이다. GameViewModelCollection이 GameInstance 시작에 정하고 끝에
    // 비운다. AddWidget·AddWidgetForPlayer는 모음이 없는 화면에 이것을 준다(이미 붙은 화면은 그대로
    // 둔다). 빈 handle은 해제다.
    //
    // 사용 예:
    //   viewports->SetViewModelCollection(collection.Handle());
    void SetViewModelCollection(ObjectHandle collection) noexcept;
    ObjectHandle ViewModelCollection() const noexcept;

    // 게임 창의 글꼴 서비스다(Docs/Design/AudioSystem 3.59.4절). 호스트가 창 Application과 맞는
    // 셰이퍼를 한 번 준다. AddWidget·AddWidgetForPlayer와 엔진이 스스로 만드는 화면(자막, 월드
    // 위젯)이 자기 WidgetTree에 셰이퍼가 없는 화면에 이것을 준다. 이미 붙은 화면은 그대로 둔다.
    // 빈 포인터는 해제이고, Deinitialize가 놓는다.
    //
    // 사용 예:
    //   viewports->SetTextShaper(fontShaper);
    void SetTextShaper(SharedPtr<ui::TextShaper> shaper) noexcept;
    const SharedPtr<ui::TextShaper>& TextShaper() const noexcept;

    // UI 애니메이션 Game·GameUndilated 시계가 읽을 GameInstance다(Docs/Design/UiToolkit/
    // 53-Ut6Completion/53.06-Uh2Design.ko.md 53.6.1절 4항). GameUiClock이 GameInstance 시작에
    // 정하고 끝에 비운다. 창이 붙어 있고 GameInstance가 있으면 창 Application에 두 시계 소스를
    // 건다. 소스는 UI 프레임마다 그 CurrentWorld 시계를 읽어 늘어난 만큼 누적한다(Game은 게임
    // 시간, GameUndilated는 pause가 아닐 때의 unscaled 시간). World가 바뀐 프레임은 0으로 다시
    // 잡는다. null은 해제로, 창 Application에서 두 소스를 뗀다(그 시계로 재생 중인 애니메이션은
    // Failed로 끝난다). instance는 해제 전까지 살아 있어야 한다.
    //
    // 사용 예:
    //   viewports->SetClockInstance(&instance);
    void SetClockInstance(GameInstance* instance) noexcept;
    GameInstance* ClockInstance() const noexcept;

    // 전체 화면 canvas에 붙인다(UE AddWidget). 오류: 창이 없으면 NotReady, Detach·플레이어 제거가
    // 떼는 중이면 Busy, 자동 제거인데 world가 null이면 InvalidArgument, 이미 붙었으면
    // AlreadyExists, 없는 Widget은 Resolve 오류.
    Result<void> AddWidget(ObjectHandle widget, const GameViewportWidgetSlot& slot = {}) noexcept;
    // 그 플레이어 layer에 붙인다(UE AddWidgetForPlayer). Widget에 소유 플레이어가 없으면 그
    // 플레이어로 정한다. 다른 플레이어가 소유하면 InvalidArgument다(UE와 다른 점 — 51.5절). 모르는
    // 플레이어는 NotFound, 그 밖은 AddWidget과 같다.
    Result<void> AddWidgetForPlayer(ObjectHandle widget, ObjectHandle player,
                                    const GameViewportWidgetSlot& slot = {}) noexcept;
    // 붙인 Widget을 뗀다(UE RemoveWidget). 붙지 않았으면 NotFound, 떼기 오류는 그 오류.
    Result<void> RemoveWidget(ObjectHandle widget) noexcept;
    bool IsWidgetAdded(ObjectHandle widget) const noexcept;
    usize WidgetCount() const noexcept;
    // 엔진 Registry의 widget에 그 플레이어의 UI focus를 준다(입력 모드의 focus 대상). 오류: 창이
    // 없으면 NotReady, 모르는 플레이어 NotFound, Widget Resolve·focus 오류(Element가 없으면 그
    // 오류).
    Result<void> FocusWidget(ObjectHandle player, ObjectHandle widget) noexcept;

    // PlayerScreenUi가 부른다: 플레이어를 알리고 창이 있으면 layer를 더한다. 이미 알면
    // AlreadyExists.
    Result<void> AddPlayer(ObjectHandle player) noexcept;
    // 그 플레이어의 Widget을 떼고 layer를 지운 뒤 플레이어를 잊는다. 모르면 아무것도 하지 않는다.
    void RemovePlayer(ObjectHandle player) noexcept;
    // PlayerScreenUi가 알린 LocalPlayer handle이다(알린 순서 — 보통 GameInstance 생성 순서이고,
    // PlayerScreenUi가 없는 LocalPlayer는 빠진다). 다음 AddPlayer·RemovePlayer까지 유효하다.
    // Initialize 전·Deinitialize 뒤는 빈 목록이다.
    Span<const ObjectHandle> Players() const noexcept;
    // AddPlayer가 성공한 뒤·RemovePlayer가 테이블에서 지운 뒤 그 플레이어로 알린다(Docs/Design/
    // UiToolkit 51.7절 "UG3c 구현 세부" 2항 — 동작 표시줄이 다른 플레이어 동작을 다시 모은다).
    // 추가 알림 때 그 플레이어의 PlayerScreenUi 문맥(Info)은 이미 있다. LocalPlayer 생성·제거
    // 중(GameInstance 빌림 안)에 오므로 처리기는 다시 만들기를 표시만 한다. 구독과 해제는
    // Initialize와 Deinitialize 사이에서만 한다(위젯은 Element를 놓을 때 — 엔진 Subsystem 정리 전,
    // Detach가 viewport Widget을 먼저 뗀다). 그 밖에서 부르면 Fatal이다.
    //
    // 사용 예:
    //   auto handle = viewports->OnPlayerAdded().TryAddLambda(
    //       [this](ObjectHandle) noexcept { rebuildQueued_ = true; });
    MulticastDelegate<void(ObjectHandle)>& OnPlayerAdded() noexcept;
    MulticastDelegate<void(ObjectHandle)>& OnPlayerRemoved() noexcept;

    void OnViewportWidgetRemoved(ObjectHandle widget) noexcept override;

private:
    struct State;

    Result<void> AddEntry(ObjectHandle widget, ObjectHandle player,
                          const GameViewportWidgetSlot& slot) noexcept;
    // 조건에 맞는 Widget을 먼저 모은 뒤 뗀다(떼는 동안 통지가 테이블을 지운다 — UE
    // HandleRemoveWorld).
    template <class Predicate>
    void RemoveWidgetsWhere(Predicate&& predicate) noexcept;
    // 통지 없이 테이블에서 버린 Widget의 owner 포인터를 지운다(이 Subsystem일 때만).
    void ForgetOwnerOf(ObjectHandle widget) noexcept;
    // 붙은 창 Application의 Game·GameUndilated 시계 소스를 지금 상태(창·GameInstance)에 맞춘다.
    void SyncClockSources() noexcept;

    Engine* engine_ = nullptr;
    GameViewportUi* viewport_ = nullptr;
    uint64 attachGeneration_ = 0;
    AssetManager* inputAssets_ = nullptr;
    // 붙는 화면에 줄 ViewModelCollection handle이다(약한 값).
    ObjectHandle viewModelCollection_{};
    SharedPtr<ui::TextShaper> textShaper_;
    // UI 시계가 읽을 GameInstance다(SetClockInstance).
    GameInstance* clockInstance_ = nullptr;
    UniquePtr<State> state_;
    // Detach·플레이어 제거가 Widget을 떼는 중이다(그동안 AddWidget은 Busy).
    bool detaching_ = false;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::GameViewportUiSubsystem, ROCKS_UIWORLD_API)

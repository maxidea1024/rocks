#pragma once

#include "SandboxConversation.h"
#include "SandboxInventory.h"
#include "SandboxViewportHost.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Object/ObjectRefs.h>
#include <UiFramework/Assets/UiAssetResolver.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiWidget/Core/UserWidget.h>
#include <UiWindowHost/Services/WindowAccessibility.h>
#include <UiWindowHost/Services/WindowTextInput.h>
#include <UiWorld/GameViewportUi.h>

namespace rocks {

class Engine;
class GameInstanceClient;
class GameViewportUiSubsystem;

} // namespace rocks

namespace sandbox::screen {

class ScreenHost;

} // namespace sandbox::screen

namespace sandbox {

using namespace rocks;

// Sandbox HUD 위젯 에셋의 논리 경로다(UiSampleContent SandboxHudPath와 같다 — Sandbox shipping은
// Developer 모듈을 링크하지 않으므로 따로 둔다. 어긋나면 self-test "sandbox HUD"가 쿠킹에 HUD가
// 없다고 실패한다).
inline constexpr StringView SandboxGameHudPath = "/Game/Ui/W_SandboxHud";

// HUD 동작 표시줄 견본의 이름·경로다(UiSampleContent SandboxHud.h·SandboxInputSample.h와 같다 —
// Docs/Design/UiToolkit/51-Ut5Completion/51.07-Ug3Design.ko.md UG3c4c). 화면 스택·표시줄 Widget
// 이름, 점프 입력 액션, HUD 입력 context다.
inline constexpr StringView SandboxGameHudScreensName = "Screens";
inline constexpr StringView SandboxGameHudActionBarName = "ActionBar";
inline constexpr StringView SandboxGameHudJumpActionPath = "/Game/Input/IA_SandboxJump";
// 일시 정지 입력 액션이다(UiSampleContent SandboxPauseActionPath와 같다 — 51.10-Ug6Design.ko.md
// UG6a 2항).
inline constexpr StringView SandboxGameHudPauseActionPath = "/Game/Input/IA_SandboxPause";
inline constexpr StringView SandboxGameHudContextPath = "/Game/Input/IC_SandboxHud";
// 표시줄 기대 항목 수다(키보드 장치 — 점프, 뒤로. 일시 정지는 패드 key만 있어 빠진다. inventory를
// 열 수 있으면 그 항목 하나가 더 있다).
inline constexpr usize SandboxGameHudActionCount = 2;
// --hud가 넣는 아이콘 자료 설정이다(Sandbox는 프로젝트 설정 층이 없다 — TestContent
// Config/Game.json5의 InputIcons와 같은 값).
inline constexpr StringView SandboxGameHudIconSetsTarget = "--set=Game.InputIcons.iconSets=";
inline constexpr StringView SandboxGameHudIconSetsSetting =
    "--set=Game.InputIcons.iconSets=/Game/Ui/Icons/IIS_Keyboard,/Game/Ui/Icons/IIS_Gamepad";

// HUD 동작 표시줄의 지금 상태다(self-test gate — entry 수, 아이콘을 보이는 entry 수, CVar
// `ui.input.show_keys`).
struct SandboxGameHudActionBarState {
    usize entries = 0;
    // 지금 화면(HUD·inventory·대화 견본)의 키보드 기대 항목 수다.
    usize expected = 0;
    usize iconsShown = 0;
    // 아직 로드 중인 아이콘 자료 수다(0이면 NotReady로 접힌 아이콘이 없다).
    usize pendingIconSets = 0;
    bool showKeys = true;
};

// Sandbox 엔진 창의 게임 HUD다(Docs/Design/UiToolkit 51.5절 "Sandbox HUD"). 쿠킹된 WidgetAsset을
// 읽어 UserWidget으로 만들고 첫 LocalPlayer 화면 layer에 붙인 뒤, 창 화면(ScreenHost)이 상태 패널
// 아래에 그리게 한다. 띄우면 첫 플레이어 입력 모드를 InputModeGameAndUi{}로 건다(첫 클릭이 커서를
// 가두지 않게 — 51.6절 "UG2b 세부"). 입력은 호스트가 Viewport()로 GameInputFilter에 넘긴다.
// 동작 표시줄 견본(51.7절 UG3c4c): HUD의 화면 스택을 플레이어 화면 입력에 등록하고 화면 하나를
// 올려 HUD 입력 context·점프 바인딩(표시 전용)·뒤로 표시를 건다 — 표시줄이 점프·뒤로 두 항목을
// 보인다. 일시 정지 메뉴(51.10절 UG6a): 견본 화면의 일시 정지 바인딩(패드 Start)이 같은 스택에
// SandboxPauseScreen을 올린다. inventory 견본(53.7.5절 UH3e4): 글꼴이 있고 쿠킹에 견본이 있으면
// 패드 View·키보드 I가 같은 스택에 W_Inventory를 올린다(SandboxInventory). 대화 견본(53.9.5절
// UH4d): `--conversation`으로 고른 하나를 OpenConversation이 연다(SandboxConversation).
//
// 사용 예(RunEngine — 화면 시작 뒤, 엔진 Run 전·Shutdown 전):
//   auto hud = UniquePtr<SandboxGameHud>::TryMake(allocator, allocator, *window);
//   auto shown = hud.Value()->Show(engine, client, *screenHost, options.hud);
//   ... engine.Run() ...
//   hud.Value()->Hide();
//   hud.Reset();          // 엔진 Shutdown 전 — 붙었던 Widget의 Registry가 살아 있을 때
//
// 수명: window·engine·screen은 이 객체보다 오래 산다. 엔진 Shutdown 전에 Hide하고 지운다.
// HUD는 Show 때의 World에 묶인다(자동 제거) — World를 바꾸면 HUD가 떨어지고 다시 붙지 않는다
// (Show는 한 번뿐). 지금 Sandbox에는 실행 중 World 교체가 없다. 레벨 전환 때 다시 띄우는 일은
// UG2 이후 게임 흐름 단계 몫이다(Docs/Design/UiToolkit 51.5절 "수명").
// 스레드: 게임 lane(창 스레드)이다.
class SandboxGameHud {
public:
    SandboxGameHud(Allocator& allocator, platform::Window& window) noexcept;
    // 붙어 있으면 Hide한다.
    ~SandboxGameHud() noexcept;
    SandboxGameHud(const SandboxGameHud&) = delete;
    SandboxGameHud& operator=(const SandboxGameHud&) = delete;

    // HUD를 띄운다. 성공이면 true(띄움), false(띄울 것이 없음 — required가 아니고 /Game 쿠킹이나
    // 매니페스트의 HUD 경로가 없음, Info 한 줄)다. 오류(Error 로그와 함께): 엔진에
    // GameViewportUiSubsystem이 없음 NotFound, required인데 쿠킹·HUD 경로가 없음 NotFound, 첫
    // LocalPlayer가 없음 NotFound, 로드·Compile·Instantiate·viewport 만들기·Attach·붙이기의 오류.
    // 두 번 부르면 Busy다. 실패하면 붙인 것을 되돌린다.
    Result<bool> Show(Engine& engine, GameInstanceClient& client, screen::ScreenHost& screen,
                      bool required) noexcept;

    // 화면에서 떼고 Subsystem에서 Detach한 뒤 UserWidget 루트를 놓는다. 띄우지 않았으면 아무
    // 것도 하지 않는다.
    void Hide() noexcept;

    // 띄운 동안의 게임 viewport UI다(입력 거르기 — GameInputFilter). 띄우지 않았으면 null이다.
    GameViewportUi* Viewport() noexcept;

    // 첫 플레이어 입력 모드를 UiOnly(참)나 GameOnly(거짓)로 건다(시험 인자
    // `--hud-ui-only-until-frame`). 오류: 띄우지 않았음 NotReady, 플레이어가 없음 NotFound,
    // SetInputMode의 오류.
    Result<void> SetUiOnlyInput(bool uiOnly) noexcept;

    // 첫 플레이어의 입력을 GameAndUi로 둔다: 커서가 보이고, UI와 월드 위젯이 받지 않은 입력만
    // 게임에 간다(`--world-panel`). 오류: Show 전 NotReady, PlayerScreenUi의 오류.
    Result<void> SetGameAndUiInput() noexcept;

    // 게임 viewport Application에 걸 UI 에셋 해석기다(Show 전에 부른다 — null이면 걸지 않는다.
    // Hide가 뗀다). resolver는 Hide까지 산다.
    void SetAssetResolver(ui::UiAssetResolver* resolver) noexcept {
        resolver_ = resolver;
    }

    // HUD 트리에 줄 글꼴 서비스다(Show 전에 부른다 — GameFontService::Shaper). null이면 글자 없이
    // 띄우고(동작 표시줄은 아이콘만) inventory를 열 수 없다.
    void SetTextShaper(SharedPtr<ui::TextShaper> shaper) noexcept {
        shaper_ = Move(shaper);
    }

    // HUD의 편집 칸을 창의 IME에 이을지다(Show 전에 부른다). 기본은 켬이다. 창 입력을 버리는
    // 실행(`--ignore-input`)은 끈다. IME 마커도 버려져 확정한 글자가 늦게 들어가기 때문이다.
    void SetTextInputEnabled(bool enabled) noexcept {
        textInputEnabled_ = enabled;
    }

    // inventory를 반드시 열 수 있어야 하는지다(Show 전에 부른다 — `--inventory`). 켜면 글꼴이나
    // 쿠킹의 견본이 없을 때 Show가 실패한다.
    void RequireInventory(bool required) noexcept {
        inventoryRequired_ = required;
    }

    // HUD 화면 스택에 inventory를 올린다(입력 동작과 `--inventory`가 부른다). 참이면 올렸다. 실패는
    // Error 로그 뒤 거짓이다.
    bool OpenInventory() noexcept;

    // 열 대화 견본이다(Show 전에 부른다 — `--conversation`). None이 아니면 글꼴이나 쿠킹의 견본이
    // 없을 때 Show가 실패한다.
    void RequireConversation(SandboxConversationKind kind) noexcept {
        conversationKind_ = kind;
    }

    // RequireConversation으로 고른 견본을 연다(한 번). 참이면 열었다. 실패는 Error 로그 뒤
    // 거짓이다.
    bool OpenConversation() noexcept;

    // 프레임 끝에 부른다: 화면 판독기에 이번 프레임의 화면을 내고 부탁받은 동작을 한다. 자막
    // 견본이 보이는 줄의 바뀜을 로그로 남기고, 이번 프레임이 창 기록을 다시 만들며 옮겨 쓴 캐시
    // 판 수를 모은다(Hide가 로그 한 줄로 낸다 — 53.10.5절 1항).
    void Update() noexcept;

    // 동작 표시줄의 지금 상태다. 오류: 띄우지 않았음 NotReady, 표시줄을 읽지 못함(Resolve의 오류).
    Result<SandboxGameHudActionBarState> ActionBarState() noexcept;

private:
    // 첫 플레이어 PlayerScreenUi에 fn을 부른다(GameInstance 빌림 안).
    template <class Fn>
    Result<void> WithPlayerScreens(Fn&& fn) noexcept;
    // client의 player PlayerScreenUi에 fn을 부른다(Show 중 — 아직 띄운 상태가 아닐 때).
    template <class Fn>
    static Result<void> WithScreensOf(GameInstanceClient& client, ObjectHandle player,
                                      Fn&& fn) noexcept;
    // HUD 트리의 화면 스택·표시줄 handle과 입력 에셋(점프 액션 id, context lease)을 찾는다.
    // 없으면(낡은 쿠킹) required가 아니면 Info 뒤 false, 아니면 Error와 NotFound다.
    Result<bool> PrepareActions(Engine& engine, AssetManager& manager, ObjectHandle hud,
                                bool required) noexcept;
    // HUD 트리에 글꼴 서비스를 준다(Element를 만들기 전). 오류: Resolve의 오류.
    Result<void> ApplyTextShaper(Engine& engine, ObjectHandle hud) noexcept;
    // 글꼴과 쿠킹의 견본이 있으면 inventory를 준비한다(없으면 Info, 필수면 Error와 실패).
    Result<void> PrepareInventory(AssetManager& manager) noexcept;
    // 고른 대화 견본을 준비한다(고르지 않았으면 할 일 없음). 오류(Error 로그와 함께): 글꼴 없음
    // NotFound, SandboxConversation::Prepare의 오류.
    Result<void> PrepareConversation(AssetManager& manager) noexcept;
    // 지금 World에 fn(World&)을 부른다. 오류: 띄우지 않았음 NotReady, World 없음 NotFound.
    template <class Fn>
    Result<void> WithWorld(Fn&& fn) noexcept;
    // 화면 스택에 견본 화면을 올리고 입력 context·점프·일시 정지·inventory 바인딩·뒤로 표시와
    // 동작 mapping을 건다.
    Result<void> PushActionScreen(Engine& engine) noexcept;
    // 일시 정지 바인딩 콜백이다: 화면 스택에 일시 정지 메뉴를 올리고 그 스택을 메뉴에 준다. 참이면
    // 처리했다(실패는 Error 로그 뒤 거짓 — 누름이 게임에 간다).
    bool OpenPauseMenu() noexcept;

    void UpdateConversation() noexcept;
    // 웹 페이지 엔진이 있으면 HUD의 웹 화면에 잇는다. HUD Widget을 붙이기 전에 부른다.
    void AttachWebBrowsers(Engine& engine, screen::ScreenHost& screen) noexcept;
    // 화면 판독기와 UI 자동화 도구를 잇는다(Docs/Design/UiToolkit 53.14.5절).
    void AttachAccessibility() noexcept;
    // HUD의 편집 칸을 창의 IME에 잇는다(Docs/Design/UiToolkit 53.18절). SetTextInputEnabled로
    // 껐으면 하지 않는다. 오류: 할당 실패.
    Result<void> AttachTextInput() noexcept;
    // IME 연결을 끊는다. 만들던 글자를 확정하므로 Widget을 놓기 전에 부른다.
    void DetachTextInput() noexcept;
    void UpdateAccessibility() noexcept;

    // 띄운 동안 창 기록을 다시 만든 프레임 수와 그때 옮겨 쓴 캐시 판 수다.
    uint64 paintRebuilds_ = 0;
    uint64 reusedBranches_ = 0;
    Allocator& allocator_;
    platform::Window& window_;
    SandboxViewportHost host_;
    GameViewportUi viewport_;
    SharedPtr<ui::WindowAccessibility> accessibility_;
    SharedPtr<ui::WindowTextInput> textInput_;
    bool textInputEnabled_ = true;
    screen::ScreenHost* screen_ = nullptr;
    GameViewportUiSubsystem* subsystem_ = nullptr;
    GameInstanceClient* client_ = nullptr;
    Engine* engine_ = nullptr;
    ObjectHandle player_{};
    RootRef<ui::UserWidget> hud_;
    ui::UiAssetResolver* resolver_ = nullptr;
    SharedPtr<ui::TextShaper> shaper_;
    SandboxInventory inventory_;
    bool inventoryRequired_ = false;
    SandboxConversation conversation_;
    SandboxConversationKind conversationKind_ = SandboxConversationKind::None;
    // HUD 트리의 화면 스택·표시줄과 올린 화면이다.
    ObjectHandle screens_{};
    ObjectHandle actionBar_{};
    ObjectHandle actionScreen_{};
    // 점프·일시 정지 입력 액션 id(실효 id = AssetId)와 HUD 입력 context다(상주 lease — 화면이 PC에
    // 넣는다).
    AssetId jumpAction_{};
    AssetId pauseAction_{};
    AssetId context_{};
    AssetLease contextLease_;
};

} // namespace sandbox

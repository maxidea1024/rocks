#pragma once

#include "ShellTryoutExtensions.h"
#include "ShellTryoutSettings.h"
#include "ShellTryoutSparks.h"
#include "../Tryout/TryoutGameRunner.h"
#include "../Tryout/TryoutGameScreen.h"
#include "../Tryout/TryoutGameWindow.h"
#include "../Tryout/TryoutWorldSource.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Documents/EditDocumentGate.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.h>
#include <EditorBackend/Tryout/TryoutSession.h>
#include <Gameplay/GameStartConfig.h>
#include <Localization/Text.h>

namespace rocks {

class EditorPackageSet;
class ModuleLoader;
class NamePool;
class ProjectLayout;
class ProjectPluginSet;
class TextContextProviderScope;
class TextService;

} // namespace rocks

namespace rocks::tags {

class TagDictionary;

} // namespace rocks::tags

namespace rocks::cvar {

class ContextLaneBinding;

} // namespace rocks::cvar

namespace rocks::editor {

class EditorLevelSession;
class ShellAssetSource;
class ShellExtensions;

// 셸이 지금 게임 안에 있는지다. 모든 플레이어가 함께 쓴다. 한 게임의 코드가 도는 동안 다른 게임에
// 들어가지 않는다.
struct TryoutActivity {
    // 게임들의 프레임을 도는 중이다.
    bool ticking = false;
    // 프레임 밖에서 게임 하나에 닿는 중이다(RunInSession, Finish, 값을 고치는 명령).
    bool inSession = false;

    bool IsBusy() const noexcept {
        return ticking || inSession;
    }
};

// 플레이어가 게임을 시작할 때 쓰는 셸의 것이다. 모두 플레이어보다 오래 산다.
struct TryoutPlayerServices {
    ModuleLoader& modules;
    // 편집 레벨이다(게임에서 고칠 때의 짝을 찾는다).
    EditorLevelSession& level;
    // 편집 World와 같은 이름 pool과 태그 사전이다(40.12절 SN1a·SN1b — 사전은 없으면 null).
    NamePool& names;
    const tags::TagDictionary* tags;
    const ProjectLayout& layout;
    const ProjectPluginSet& plugins;
    ShellExtensions& extensions;
    TryoutActivity& activity;
    // 셸 설정 문맥이다. Tryout 설정 문맥을 세우는 바탕이고, 그것이 없을 때 게임 시작 설명을
    // 읽는다(null이면 기본값). settingsBoot가 있으면 꼭 준다.
    const config::ConfigContext* settings = nullptr;
    // 셸 에디터 에셋 소스다(null이면 게임이 에셋 없이 돈다).
    const ShellAssetSource* assetSource = nullptr;
    ShellTryoutSettingsBoot settingsBoot{};
    // Sparks 프로그램 재료다(비면 스크립트 없음).
    ShellTryoutScripts scripts{};
    // 게임 글의 번역 서비스다(null이면 에디터 UI 언어).
    TextService* preview = nullptr;
};

// 게임 하나를 시작하는 방법이다. 빌린 값은 Start 동안만 산다. screen이 가리키는 것은 게임이 끝날
// 때까지 산다.
struct TryoutPlayerStart {
    // 세션 번호다(로그 — 겹치지 않게 준다).
    uint32 sessionId = 1;
    // 맵 이름이다(비면 TryoutDefaultMapName).
    StringView mapName{};
    TryoutPlaySettings play{};
    // 레벨의 prefab 배치를 펼칠 편집기 패키지다(TryoutStartArgs::packages). 게임이 끝날 때까지
    // 산다. null이면 배치를 펼치지 못한다.
    EditorPackageSet* packages = nullptr;
    // 플레이어가 폰 없이 구경만 하며 시작한다(54.6절).
    bool simulate = false;
    // 0보다 크면 이 값을 프레임 delta로 쓴다(self-test).
    double fixedFrameDeltaSeconds = 0.0;
    // 새 창에서 시작하면 창을 더할 집합이다. null이면 screen.viewports의 자리에 선다. 게임이 끝난
    // 뒤에도 창이 빠지거나 Window().Detach()를 부를 때까지 산다.
    ui::UiWindowSet* newWindow = nullptr;
    // 새 창의 자리를 모르면 가운데가 아니라 previousWindow의 오른쪽에 놓는다(둘째 플레이어부터).
    bool besidePrevious = false;
    Optional<TryoutWindowPlacement> previousWindow{};
    Text windowTitle{};
    // 게임 화면과 새 창이 받는 창 단위 명령이다.
    SharedPtr<ui::CommandList> commands{};
    // 게임 화면 재료다. worlds, input, mouseHint는 플레이어가 채운다.
    TryoutGameScreenArgs screen{};
    // 저장 감시가 아는 지금 소스 상태다(없으면 null — 시작이 훑는다).
    const SparksSourceScan* knownSources = nullptr;
    // Sparks 경고를 알리는 함수다.
    ShellTryoutSparks::NotifyFunction notifySparks = nullptr;
    void* notifyState = nullptr;
    // 스크립트를 디버거에 묶는다. 디버거는 게임 하나만 본다(STD386).
    bool debugsScripts = true;
};

// Tryout의 플레이어 하나다(Docs/Design/RocksStrata 57.3절 STD383 — 게임 하나가 Engine 하나다).
// 게임을 돌리는 데 필요한 것을 모두 쥔다: 설정 문맥, 게임 시작 설명, 화면, 새 창, 세션, 게임
// World를 에디터 패널에 보이는 소스. 셸(ShellTryout)이 하나를 계속 쥐고 Play마다 다시 시작한다.
//
// 사용 예(ShellTryout):
//   activity.ticking = true;
//   auto started = player.Start(Move(start), Move(body));  // 게임 코드(BeginPlay)가 돈다
//   activity.ticking = false;
//   ... 셸 프레임마다:
//   player.LeaveEndingGame();
//   activity.ticking = true;  player.Step();  activity.ticking = false;
//   player.FollowWorld();
//   ... 바로 끝내기:
//   player.Finish();
//
// 끝난 게임은 Step이 스스로 놓는다. 그 뒤 HasSession이 거짓이다.
//
// 수명: 부수기 전에 Finish로 게임을 끝낸다. UI 스레드 전용이다.
class TryoutPlayer final : public TryoutGameRunner, private EditDocumentGate {
public:
    // 새 창을 닫을 때 마지막 크기와 자리를 받는 함수다. 알 수 있을 때만 부른다(최소화하거나
    // 최대화한 창, 한 번도 배치하지 않은 창은 부르지 않는다).
    using WindowClosed = Delegate<void(const TryoutWindowPlacement&)>;

    TryoutPlayer(Allocator& allocator, const TryoutPlayerServices& services) noexcept;
    ~TryoutPlayer() noexcept;

    TryoutPlayer(const TryoutPlayer&) = delete;
    TryoutPlayer& operator=(const TryoutPlayer&) = delete;

    void SetWindowClosed(WindowClosed&& closed) noexcept {
        windowClosed_ = Move(closed);
    }

    // 게임을 시작하고 화면을 연다. 셸 프레임 경계에서, activity.ticking을 켠 동안 부른다. 실패하면
    // 만든 것을 놓는다. 다만 Engine을 바로 끝내지 못했으면 세션이 남고 Step이 마저
    // 끝낸다(HasSession으로 본다). 원인은 로그에 남긴다. 오류: 앞 게임이 아직 있음 Busy, 설정
    // 문맥을 세우지 못함 DependencyFailed, 그 밖은 실패한 단계의 오류다.
    Result<void> Start(TryoutPlayerStart&& start, TryoutLevelBody&& body) noexcept;

    // 끝내기를 표시한다(다음 Step이 끝낸다).
    void RequestStop() noexcept;

    // 끝내려는 게임의 World를 편집 화면이 놓게 한다. 열려 있던 끌기를 닫으려면 게임에 들어가야
    // 하므로 게임 프레임 밖에서, Step 바로 앞에 부른다.
    void LeaveEndingGame() noexcept;

    // 게임 프레임 하나다. 끝내기를 요청했으면 게임을 끝낸다. 끝난 게임은 놓는다. 게임이 없으면
    // 무동작이다. activity.ticking을 켠 동안 부른다.
    void Step() noexcept;

    // 게임을 그 자리에서 끝내고 놓는다(게임 프레임 밖 — 없으면 무동작).
    void Finish() noexcept;

    // 마지막으로 시작한 세션의 번호다(TryoutPlayerStart::sessionId). 시작한 적이 없으면 0이다.
    uint32 SessionId() const noexcept {
        return sessionId_;
    }

    // 세션이 있는지다(시작하거나 끝내는 중도 참이다).
    bool HasSession() const noexcept {
        return static_cast<bool>(session_);
    }

    // 게임이 도는지다(pause 중도 참이다).
    bool IsRunning() const noexcept {
        return session_ && session_->State() == TryoutState::Running;
    }

    bool IsPaused() const noexcept {
        return IsRunning() && session_->IsPaused();
    }

    // 다음 Step이 게임을 끝내는지다(끝내기를 요청했거나 게임이 스스로 끝낸다).
    bool IsEnding() const noexcept {
        return session_ && session_->WillStop();
    }

    // 게임을 멈추거나 이어 간다. 멈추면 입력을 에디터에 돌려주고, 이어 갈 때 takesFocus면 키보드를
    // 이 게임에 준다(UE TogglePlayPause_Clicked). 실패는 Warning이다. IsRunning일 때 부른다.
    void SetPaused(bool paused, bool takesFocus) noexcept;
    // 멈춘 게임이 다음 프레임에 정확히 한 tick을 돌게 한다. 실패는 Warning이다. IsPaused일 때
    // 부른다.
    void AdvanceFrame() noexcept;

    Result<void> RunInSession(const Delegate<void(Engine&)>& run) noexcept override;

    // 설정 문맥 안에서 fn을 부른다(게임 프레임 밖에서 Engine에 닿을 때).
    template <class Fn>
    void RunWithSettings(Fn&& fn) const noexcept {
        settings_.Run(Forward<Fn>(fn));
    }

    // 게임이 넣은 확장인지다(ShellTryoutExtensions::Contains).
    bool UsesExtension(uint64 extension) const noexcept {
        return extensions_.Contains(extension);
    }

    // 이번 게임이 Sparks 프로그램을 돌리는지다.
    bool RunsScripts() const noexcept {
        return scripts_;
    }

    // 게임 장면을 보이는 요소(TryoutGameScreen::SceneElement)가 든 창의 배치가 끝났으면 게임 UI나
    // 월드 위젯을 그린다(다른 창이면 무동작). fontRevision은 창 집합의 FontContentRevision이다.
    void DrawUi(ui::UiWindow& window, ui::UiDrawBuffer& buffer, uint64 fontRevision) noexcept;

    // 패널 World가 지금 게임 World를 따라가게 한다. 게임 프레임 밖에서 부른다.
    void FollowWorld() noexcept;

    // 조종을 놓거나 다시 잡을 수 있는지다(54.5절).
    bool CanPossessEject() const noexcept;
    bool IsEjected() const noexcept {
        return screen_ && screen_->IsEjected();
    }

    // 조종을 놓거나 다시 잡는다. 할 수 없으면 무동작이다. FollowWorld 뒤, 게임 밖에서 부른다.
    void TogglePossession() noexcept;
    // simulate로 시작한 화면을 놓는다. 놓을 자리가 없으면 Warning 뒤 플레이어를 바로 들인다.
    // FollowWorld 뒤, 게임 밖에서 부른다.
    void StartEjected() noexcept;

    // 지금 게임의 화면이다(없으면 null).
    TryoutGameScreen* Screen() const noexcept {
        return screen_.Get();
    }

    TryoutGameWindow& Window() noexcept {
        return window_;
    }

    TryoutSession* Session() const noexcept {
        return session_.Get();
    }

    // 도는 게임의 World를 에디터 패널에 보이는 소스다.
    TryoutWorldSource& WorldSource() noexcept {
        return world_;
    }

    // 지금 게임의 설정 문맥이다(없으면 null).
    config::ConfigContext* Settings() const noexcept {
        return settings_.Context();
    }

    // 새 창을 닫고 마지막 크기와 자리를 알린다(열리지 않았으면 무동작).
    void CloseWindow() noexcept;

private:
    // EditDocumentGate(TryoutPlayerWorld.cpp): 게임 World를 고치는 명령이 도는 동안 게임에
    // 들어간다. 오류: 게임 프레임이나 다른 게임 안 Busy, 도는 게임이 없음 NotReady.
    Result<void> Enter() noexcept override;
    void Leave() noexcept override;

    // 시작의 단계다. 실패하면 Start가 만든 것을 놓는다.
    Result<void> MakeGame(const TryoutPlayerStart& start) noexcept;
    Result<void> MakeScreen(TryoutPlayerStart& start) noexcept;
    Result<void> StartSession(const TryoutPlayerStart& start, TryoutLevelBody&& body) noexcept;
    // 게임 Engine의 Subsystem 목록을 채운다(셸의 것 뒤에 Tryout 확장).
    Result<void> CollectSubsystems(const ShellTryoutSparks& sparks,
                                   const ShellSceneRendering* scenes, bool debugsScripts) noexcept;
    // Engine을 끝내기 전에 확장에 알리고 화면을 닫는다. 설정 문맥 안에서 부른다.
    void PrepareEnding() noexcept;
    void CloseScreen() noexcept;
    // 게임이 쥔 것을 차례로 놓는다(Engine이 문맥과 화면을 빌린다).
    void Release() noexcept;

    // 폰 없이 구경하던 플레이어를 놓은 화면이 보는 자리에 들인다(아니면 무동작).
    void StartSpectator() noexcept;
    // 게임 World의 선택을 비우고, 놓았으면 편집 World에서 고른 Actor의 짝을 고른다.
    void SelectForPossession() noexcept;
    Result<void> CollectCounterparts(World& game, Array<ObjectHandle>& out) noexcept;

    Allocator& allocator_;
    TryoutPlayerServices services_;
    WindowClosed windowClosed_;
    TryoutWorldSource world_;
    // 명령이 게임에 들어간 동안의 언어와 설정 문맥이다.
    UniquePtr<TextContextProviderScope> gateText_;
    UniquePtr<cvar::ContextLaneBinding> gateLane_;
    uint32 gateDepth_ = 0;

    // 아래는 Engine이 빌리는 차례다. 먼저 선언한 것을 나중에 부순다.
    ShellTryoutSettings settings_;
    Array<EngineSubsystemType> subsystems_;
    ShellTryoutExtensions extensions_;
    UniquePtr<GameStartConfig> game_;
    TryoutGameWindow window_;
    UniquePtr<TryoutGameScreen> screen_;
    UniquePtr<TryoutSession> session_;

    // 게임 UI에 반영한 글리프 그림의 판이다.
    uint64 fontContentSeen_ = 0;
    uint32 sessionId_ = 0;
    bool scripts_ = false;
};

} // namespace rocks::editor

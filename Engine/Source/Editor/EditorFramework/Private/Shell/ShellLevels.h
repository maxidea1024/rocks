#pragma once

#include "ShellAssets.h"

#include <EditorFramework/Shell/AssetBrowsingToken.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <Localization/Text.h>
#include <Task/WorkerScheduler.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::ui {

class Application;
class CustomDialog;
class Element;
class MenuBuilder;
class MessageDialog;
class TextShaper;
class UiWindow;
class UiWindowSet;

} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;
class ShellAssetBrowsing;
class ShellMissingPlugins;
class ShellSaveContent;
class ShellTryout;

// 창 제목의 제품 이름이다(번역하지 않는다 — 레벨이 열리면 " - <이름>"이 붙는다).
inline constexpr StringView ShellProductTitle = "Rocks Strata";

// 셸의 레벨 재료다(Docs/Design/RocksStrata 24.5절 세부 9 — ST9a2): 편집 레벨 세션을 소유하고 에셋
// 세션 closer로 건다. LevelAsset 여는 쪽, 창 제목(`Rocks Strata - <이름>`·dirty면 `*`), 저장 물음
// (Save·Don't Save·Cancel), 주 창 닫기 guard, Save Current Level·Undo·Redo 명령 매핑(셸 셋
// Strata.MainFrame·Strata.Generic 정의 — Docs/Design/RocksStrata 26장 STD88, 창 단위 명령이라
// 초점 경로가 먼저 받는다)을 맡는다. UE 대응: 레벨 편집기 FileHelpers
// SaveCurrentLevel·PromptForCheckoutAndSave와 FMainFrameHandler::CanCloseEditor.
//
// RunWindows가 셸 에셋 재료 뒤, 패널 등록부·창 집합 전에 만든다(패널이 세션을 빌린다 — 나중에
// 부서진다). UI 스레드 전용이다.
//
// 편집 World는 subsystemCatalog(호스트 서비스 — 없으면 subsystem 없이)의 모듈 subsystem과 셸
// 설정 문맥 settings(없으면 설정 기본값), 바깥 subsystem 창 outerSubsystems(셸 테이블
// ShellOuterSubsystems — 40.10절, 비면 바깥 조회 없음)로 열고, 편집 World를 놓을 때마다
// worldEnded(40.10절 5 — 비면 부르지 않음)를 부르고, 열고 놓을 때 셸 편집 World 서비스 목록
// worldServices(40.16절 4 — 비면 서비스 없음)를 시작·끝낸다(Docs/Design/RocksStrata 40장
// STD219·STD221). 편집 World의 태그 사전은 셸 사전 tags다(40.12절 SN1b — ShellTags, 없으면 사전
// 없는 World).
//
// 수명: assets·opener 등록부·subsystemCatalog·settings·outerSubsystems 창의 표·worldEnded의
// context·worldServices·tags는 이 객체보다 오래 산다. 소멸은 열린 대화상자 닫기 → 여는 쪽 등록 해제
// → 창 명령 떼기 → 레벨 닫기(버리기) → closer 떼기 순서다.
class ShellLevels {
public:
    ShellLevels(Allocator& allocator, ShellAssets& assets, SharedPtr<ui::TextShaper> shaper,
                const WorldSubsystemCatalog* subsystemCatalog, config::ConfigContext* settings,
                OuterSubsystemLookup outerSubsystems, EditorWorldEndHook worldEnded,
                EditorWorldServices* worldServices, const tags::TagDictionary* tags) noexcept;
    ~ShellLevels() noexcept;

    ShellLevels(const ShellLevels&) = delete;
    ShellLevels& operator=(const ShellLevels&) = delete;

    // 명령 목록을 만든다: mainFrame 셋의 Save Current Level, generic 셋의 Undo·Redo를 이 레벨에
    // 매핑한다(26장 STD88 — 단축키는 bindings의 지금 값). 셋·bindings는 이 객체보다 오래 산다.
    // 오류는 매핑·할당 오류다(두 번 부르면 AlreadyExists).
    Result<void> Initialize(const ui::CommandSet& generic, const ui::CommandSet& mainFrame,
                            const ui::BindingManager& bindings) noexcept;

    // LevelAsset 종류(이름·아이콘·범주·열기·만들기)를 등록한다(셸 모듈 수명 등록부 — 토큰은 이
    // 객체가 쥐고 소멸 때 푼다, 33장 STD148·33.12절 5). 오류는 AssetKindRegistry::Register 오류다
    // (이미 있으면 AlreadyExists).
    Result<void> RegisterKind(AssetKindRegistry& kinds) noexcept;

    // 명령 목록 둘을 app의 창 단위 명령으로 붙인다(주 메뉴 조립 때). 단축키는 scope(레벨 탭 내용)가
    // 보일 때만 듣는다(43.4.4절 STD394). 두 번 부르면 AlreadyExists, 그 밖은 Application 오류다.
    Result<void> AttachCommands(ui::Application& app, const SharedPtr<ui::Element>& scope) noexcept;

    // 레벨 화면을 앞으로 내는 함수다(43.4.4절 5 — 레벨을 연 뒤와 Tryout 시작이 부른다). 비우면
    // 뗀다.
    void SetLevelRevealer(Delegate<void()>&& revealer) noexcept {
        levelRevealer_ = Move(revealer);
    }

    void RevealLevel() noexcept {
        levelRevealer_.ExecuteIfBound();
    }

    // 열린 레벨이나 저장 상태가 바뀔 때 부르는 함수다(레벨 탭 이름). level은 열린 레벨의 짧은
    // 이름이고 없으면 빈 값이다. 단 뒤 첫 Tick에서 지금 값으로 한 번 부른다. 비우면 뗀다.
    using TitleHandler = Delegate<void(StringView level, bool dirty)>;
    void SetTitleHandler(TitleHandler&& handler) noexcept {
        titleHandler_ = Move(handler);
        titled_ = false;
    }

    // 제목을 맞출 창 집합·주 창과 대화상자를 띄울 부품(주 창 트리 안)을 준다. 모두 이 객체보다
    // 먼저 부서질 수 있다 — 창 집합이 부서지기 전에 DetachWindow를 부른다.
    void AttachWindow(ui::UiWindowSet& windows, ui::UiWindow& primary,
                      const SharedPtr<ui::Element>& anchor) noexcept;
    void DetachWindow() noexcept;

    // 프레임마다(창 집합 background update) 창 제목을 맞춘다(바뀔 때만 SetTitle).
    void Tick() noexcept;

    // 물음 답 뒤에 할 일이다(레벨 열기·나가기·다른 프로젝트로 다시 띄우기).
    using Continuation = Delegate<void()>;

    // dirty 레벨이면 물음을 열고 Save 성공·Don't Save 뒤 next를 부른다(Cancel·닫기는 부르지
    // 않는다). 깨끗하면 바로 부른다. 물음이 이미 열려 있으면 Info를 남기고 무시한다. next는 물음이
    // 닫힌 뒤 불린다(모달이 없다 — 주 창 닫기 요청이 지워지지 않는다). Save Content가 걸려 있으면
    // 그 창에 레벨을 내고 withAssets면 dirty 에셋도 함께 낸다(UE: 레벨 열기는 둘 다, 새 레벨은
    // 레벨만). 읽기 전용 레벨과 걸지 않은 셸은 작은 물음이다.
    void ConfirmDiscard(Continuation&& next, bool withAssets = false) noexcept;

    // 레벨 저장을 물을 Save Content 창이다(null이면 뗀다). 이 객체보다 오래 살거나 null로 뗀다.
    void SetSaveContent(ShellSaveContent* content) noexcept {
        saveContent_ = content;
    }

    // 나가기 확인 마커를 켠다: 다음 주 창 닫기에서 다시 묻지 않고 바뀐 레벨을 버린다. 다른
    // 프로젝트로 다시 띄운 뒤 셸을 닫을 때 쓴다(30.4절 8 ST7c2 — 묻기는 ConfirmDiscard로 이미
    // 했다).
    void ConfirmExit() noexcept {
        exitConfirmed_ = true;
    }

    // 레벨을 연다(LevelAsset 여는 쪽 — 이미 그 레벨이면 성공). dirty 레벨이 열려 있으면 물음을
    // 열고 성공을 돌려준다(답에 따라 나중에 연다). 열기 실패는 오류 대화상자를 띄우고 그 오류다.
    Result<void> OpenLevel(AssetId id) noexcept;
    // 물음·오류 대화상자 없이 레벨을 연다(38장 세부 1 — 시작 레벨과 New Level). 이미 그 레벨이면
    // 성공이다. 실패 진단은 failure에 두고 로그는 부르는 쪽이 남긴다. 오류: 다른 레벨이 열려
    // 있으면 Busy(먼저 닫는다 — 계약), 세션 Open의 오류.
    Result<void> OpenLevelQuiet(AssetId id, AssetDiagnostic* failure) noexcept;
    // args.path에 빈 레벨을 만든다(LevelAsset 만드는 쪽 — 33.12절 5, 에셋 세션 CreateLevel:
    // 되돌리기 Create 단계 하나). 실패는 오류 대화상자를 띄우고 그 오류다.
    Result<AssetId> CreateLevel(const AssetCreateArgs& args) noexcept;

    // 에셋 선택기 재료를 건다(Open Level 대화상자 — null이면 명령이 꺼진다). browsing은 창 집합보다
    // 오래 산다.
    void SetAssetBrowsing(ShellAssetBrowsing* browsing) noexcept {
        browsing_ = browsing;
    }

    // File › Open Level...이다(33.13절 4 — UE FEditorFileUtils::LoadMap의 Open Level 대화상자):
    // LevelAsset 한 개 고르기 대화상자를 열고, 고르면 OpenLevel이다(dirty면 저장 물음 그대로).
    // 오류: 이미 열림 AlreadyExists, 선택기·창 없음 NotReady, 대화상자 오류.
    Result<void> OpenLevelDialog() noexcept;
    bool CanOpenLevelDialog() const noexcept;

    // Open Level 대화상자가 열려 있는지다(self-test).
    bool IsChoosingLevel() const noexcept {
        return choosingLevel_.IsActive();
    }

    // 레벨을 저장한 뒤 부르는 함수를 건다(비우면 뗀다 — 52.4절 16 레벨 썸네일). 함수가 가리키는
    // 것은 뗄 때까지 산다.
    using SavedHandler = Delegate<void(AssetId level)>;
    void SetSavedHandler(SavedHandler&& handler) noexcept {
        saved_ = Move(handler);
    }

    // 저장 뒤 찾지 못한 에셋을 알릴 곳이다(60장 STD434 — null이면 로그만). 이 객체보다 오래 살거나
    // null로 뗀다.
    void SetNotifications(EditorNotifications* notifications) noexcept {
        notifications_ = notifications;
    }

    // 연 레벨에서 뺀 타입의 플러그인을 알릴 곳이다(Docs/Design/BuildTargets 3.15절 — null이면
    // 알리지 않는다). 이 객체보다 오래 살거나 null로 뗀다.
    void SetMissingPlugins(ShellMissingPlugins* missingPlugins) noexcept {
        missingPlugins_ = missingPlugins;
    }

    // Tryout 재료를 건다(38장 세부 4 — New Level·Open Level 켜짐 판정, null이면 뗀다). Undo·Redo는
    // Tryout 재료의 패널이 보는 World의 문서에 간다(54.4절 10). Tryout 재료가 만들 때 걸고 소멸 때
    // 뗀다.
    void SetTryout(ShellTryout* tryout) noexcept {
        tryout_ = tryout;
    }

    // 레벨을 닫을 수 없는 일이 도는지 묻는 함수를 건다(조명 굽기 — Docs/Design/Ignis 14.16.7절).
    // 참을 돌려주면 다른 레벨 열기와 New Level을 Busy로 거부한다. 까닭은 그 함수가 알린다. 빈
    // delegate는 뗀다.
    void SetCloseBlocker(Delegate<bool()>&& blocker) noexcept {
        closeBlocker_ = Move(blocker);
    }

    // Tryout 세션이나 시작 요청이 있는지다(ShellTryout::NeedsFrames).
    bool IsTryoutRunning() const noexcept;

    // File › New Level...이다(38장 STD206·세부 4 — UE FLevelEditorActionCallbacks::NewLevel):
    // 경로 대화상자(이름 방식, 기본 폴더 = 열린 레벨의 폴더 또는 /Game/Maps, 기본 이름 = 비운
    // NewLevel)를 열고, OK면 저장 물음(dirty면) 뒤 점유를 다시 보고 열린 레벨을 닫고 만들어 연다.
    // 오류: 이미 열림 AlreadyExists, 경로 대화상자·창 없음·Tryout 중 NotReady, 기본 이름 찾기·
    // 대화상자 오류.
    Result<void> NewLevelDialog() noexcept;
    bool CanNewLevel() const noexcept;
    // 경로 대화상자가 열려 있는지다(self-test — 셸에서 경로 대화상자를 여는 것은 New Level이다).
    bool IsChoosingNewLevel() const noexcept;

    // 열린 레벨을 저장한다(Save Current Level). 실패는 오류 대화상자를 띄우고 거짓이다.
    bool SaveLevel() noexcept;
    void Undo() noexcept;
    void Redo() noexcept;

    // 메뉴 켜짐 규칙이다(24.5절 세부 9).
    // 저장은 깨끗한 레벨에도 켜져 있다: 빠졌던 에셋이 돌아온 뒤 다시 저장해야 파일의 의존이
    // 고쳐진다.
    bool CanSave() const noexcept;
    bool CanUndo() const noexcept;
    bool CanRedo() const noexcept;

    // Edit 메뉴의 Undo·Redo 항목을 더한다(메뉴를 열 때마다 — 글은 기록부 다음 제목을 따르고 동작·
    // 단축키는 Generic 명령에서 받는다, 26장 STD89).
    void AddEditEntries(ui::MenuBuilder& menu) const noexcept;

    // 창 단위 명령 목록이다(메뉴 명령 항목 문맥 — Initialize 전이면 null).
    const ui::CommandList* MainFrameCommands() const noexcept {
        return mainFrameCommands_.Get();
    }

    // 셸의 다른 부품이 자기 동작을 얹는 목록이다(File › Save All — ShellFolderSaving).
    ui::CommandList* MainFrameCommands() noexcept {
        return mainFrameCommands_.Get();
    }

    // 창 단위 명령 목록의 공유 참조다(주 툴바 — ToolBarBuilder가 목록을 공유 소유한다, 20.11절
    // STD165). Initialize 전이면 null이다.
    SharedPtr<const ui::CommandList> MainFrameCommandList() const noexcept {
        return mainFrameCommands_;
    }

    const ui::CommandList* GenericCommands() const noexcept {
        return genericCommands_.Get();
    }

    // 저장 물음이 열려 있는지다.
    bool IsPrompting() const noexcept;

    // 마지막으로 맞춘 창 제목이다(self-test).
    StringView AppliedTitle() const noexcept {
        return title_.View();
    }

    EditorLevelSession& Session() noexcept {
        return session_;
    }

    const EditorLevelSession& Session() const noexcept {
        return session_;
    }

    // 셸 이름 pool이다(에셋 타입 세션 pool — 편집 World와 같다, 40.12절 SN1a). Tryout Engine이
    // 빌린다.
    NamePool& Names() noexcept {
        return assets_.Names();
    }

    // 셸 태그 사전이다(편집 World와 같다 — 40.12절 SN1b, 없으면 nullptr). Tryout Engine이
    // 빌린다.
    const tags::TagDictionary* Tags() const noexcept {
        return tags_;
    }

    // 셸 제품 hook 표다(ShellAssets — 에셋 세션 패키지 집합이 쓰는 표). Tryout 복사가 배치
    // 기록의 타입을 찾는다(EncodeLevelForTryout).
    const AssetTypeHookTable& Hooks() const noexcept {
        return assets_.Hooks();
    }

    // 레벨과 에셋을 여는 셸 패키지 집합이다.
    EditorPackageSet& Packages() noexcept {
        return assets_.Session().Packages();
    }

    // 열린 레벨의 짧은 이름(경로 마지막 칸)이다. 없으면 빈 문자열이다(창 제목·Tryout 맵 이름).
    Result<void> LevelName(String& out) const noexcept;

private:
    bool IsCloseBlocked() noexcept {
        return closeBlocker_.IsBound() && closeBlocker_.Execute();
    }

    void HandlePromptClosed(int32 result) noexcept;
    // 오류 대화상자를 띄운다(띄우지 못하면 Warning — 원인은 호출자가 이미 Error로 남겼다).
    void ShowError(const Text& message) noexcept;
    // 세션으로 레벨을 연다(OpenLevel·OpenLevelQuiet 공용 — MaterialEditor 5.7절 ME1b4 세부 7).
    // 쓸 수 없는 콘텐츠(`/Engine`) 레벨은 패키지를 먼저 열어 읽기 전용으로 표시한 뒤 열고(레벨
    // 열림 알림을 받는 패널이 읽기 전용을 본다) Info를 남긴다. 이 호출이 연 패키지는 실패하면
    // 닫는다. 오류: 패키지 열기·표시·세션 Open의 오류.
    Result<void> OpenSession(AssetId id, AssetDiagnostic* failure) noexcept;
    // 지금 창 제목이다.
    Result<void> BuildTitle(String& out) const noexcept;
    // Undo·Redo가 고칠 World다: Tryout이 도는 동안 패널이 게임 World를 보이면 그것, 아니면 편집
    // 레벨이다.
    EditorWorldSource& EditedWorld() noexcept;
    const WorldDocument* EditedDocument() const noexcept;
    // Undo·Redo 공용 실행이다.
    void Step(bool undo) noexcept;
    // New Level 대화상자의 기본 폴더·이름을 정한다(38장 세부 4).
    Result<void> NewLevelDefaults(String& folder, String& name) noexcept;
    // New Level 경로가 비었는지 본다(IsPathAvailable — 차 있거나 조회 실패면 로그·오류 대화상자 뒤
    // 거짓).
    bool CheckNewLevelPath(StringView path) noexcept;
    // 물음 뒤 newLevelPath_에 레벨을 만들어 연다(점유 재확인 → 닫기 → 만들기 → 열기).
    void CreateNewLevel() noexcept;
    // 저장한 레벨이 가리키는 에셋 가운데 count개를 찾지 못했다고 알린다.
    void NoticeMissingReferences(uint32 count) noexcept;
    // 방금 연 레벨에서 뺀 타입이 있으면 그 플러그인을 알린다.
    void NoticeMissingPlugins() noexcept;

    Allocator& allocator_;
    ShellAssets& assets_;
    SharedPtr<ui::TextShaper> shaper_;
    // 셸 태그 사전이다(빌림 — 세션 설정에도 같은 포인터).
    const tags::TagDictionary* tags_ = nullptr;
    // 편집 World의 작업 스레드다. World가 쓰므로 session_보다 먼저 만들고 나중에 부순다. 시작하지
    // 못했으면 null이고 World가 UI 스레드에서 일한다.
    UniquePtr<WorkerScheduler> workers_;
    EditorLevelSession session_;
    SharedPtr<ui::CommandList> mainFrameCommands_;
    SharedPtr<ui::CommandList> genericCommands_;
    WeakPtr<ui::Application*> app_;
    AssetKindToken kind_;
    ui::UiWindowSet* windows_ = nullptr;
    ui::UiWindow* primary_ = nullptr;
    SharedPtr<ui::Element> anchor_;
    ShellAssetBrowsing* browsing_ = nullptr;
    // Open Level 대화상자의 답을 기다린다.
    AssetBrowsingToken choosingLevel_;
    SavedHandler saved_{};
    EditorNotifications* notifications_ = nullptr;
    ShellMissingPlugins* missingPlugins_ = nullptr;
    ShellSaveContent* saveContent_ = nullptr;
    Delegate<void()> levelRevealer_;
    TitleHandler titleHandler_;
    SharedPtr<ui::CustomDialog> prompt_;
    SharedPtr<ui::MessageDialog> message_;
    Continuation pending_;
    Delegate<bool()> closeBlocker_;
    // 지금 창 제목과 그것을 만든 상태(세대·dirty)다.
    String title_;
    uint64 titleGeneration_ = 0;
    bool titled_ = false;
    bool titleDirty_ = false;
    // 저장 물음에서 나가기를 확인했다(Save 성공·Don't Save).
    bool exitConfirmed_ = false;
    // New Level 대화상자에서 고른 경로다(물음 뒤 만든다).
    String newLevelPath_;
    ShellTryout* tryout_ = nullptr;
    uint64 requestId_ = 0;
};

} // namespace rocks::editor

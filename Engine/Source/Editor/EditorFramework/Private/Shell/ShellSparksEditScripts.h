#pragma once

#include "ShellSparksLevelContext.h"
#include "ShellTryoutSparks.h"

#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <EditorBackend/ProjectBuild/ProjectRebuild.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Shell/SparksProgramChange.h>
#include <Localization/Text.h>

namespace rocks {
class AssetManager;
class ProjectLayout;
class ProjectPluginSet;
class ScriptAssetLookup;
class ScriptBridgeCatalog;
class ScriptProgramHost;
class ScriptSession;
class ScriptRegistryBinder;
class World;
} // namespace rocks

namespace rocks::input {
class ActionNameDictionary;
} // namespace rocks::input

namespace rocks::ui {
class NotificationItem;
} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;
class ShellOuterSubsystems;
class ShellSparksSave;

// 편집 bridge의 에셋 재료다(Docs/Design/ScriptRuntime/51-EditAssets.ko.md ea-D5).
//
// - manager: `Soft.Load`가 로드하는 AssetManager(셸은 ShellSceneConnection::Manager()). null이면 그
//   로드가 실패로 끝난다(링크는 된다).
// - lookup: 에셋 리터럴과 필드 값의 경로·타입을 답하는 저작 색인 조회다(셸은
//   ScriptAssetIndexLookup). 둘 다 null이면 에셋을 쓰는 프로그램의 링크가 거부된다.
//
// - catalog: 플러그인 모듈이 올린 bridge 목록이다(ScriptRuntime 59장 — 셸 모듈 로더의 호스트
//   서비스). null이면 플러그인의 host 정의 함수를 쓰는 프로그램의 링크가 거부된다.
//
// 수명: 가리키는 것은 받는 ShellSparksEditScripts보다 오래 산다.
struct ShellSparksEditAssets {
    AssetManager* manager = nullptr;
    const ScriptAssetLookup* lookup = nullptr;
    const ScriptBridgeCatalog* catalog = nullptr;
};

// 레벨 편집 World의 Sparks session 소유자다(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.128절 —
// UE 편집 World의 Blueprint 클래스 등록에 대응). 셸 수명 동안 ScriptProgramHost 하나를 쥐고 그
// session을 셸 바깥 subsystem 표에 넣어 레벨 편집 World의 Sparks 서비스가 묶게 한다. 저장 compile이
// 성공하면 reload를 요청하고, 셸 Tick마다 적용 구간(기록부 교체 구간 안 적용 → 프레임 끝 → 변경
// 모으기 → 기록부·선택 remap → 세대 정리)을 돈다. 레벨 World가 끝나면 묶음을 풀고(World 끝 hook),
// 적용할 수 없는 바뀜이면 host를 다시 세운다.
//
// RunWindows가 ShellOuterSubsystems 바로 뒤·ShellLevels 앞에 만들고(WorldEndHook()을 ShellLevels에
// 넘긴다), viewport AssetManager가 선 뒤·첫 레벨 열기 전에 Start를 부르며, 레벨 재료보다 먼저
// BeginShutdown을 부르게 scope 종료에 건다.
//
// 사용 예:
//   ShellSparksEditScripts editScripts(allocator, outerSubsystems, notifications);
//   ShellLevels levels(..., outerSubsystems.Lookup(), editScripts.WorldEndHook(), ...);
//   ROCKS_ON_SCOPE_EXIT { editScripts.BeginShutdown(); };
//   editScripts.Start(tryoutScripts, assets.Session().Layout(), plugins,
//                     {sceneConnection.Manager(), &editAssetLookup},
//                     {&assets.Types(), shellTags.Dictionary(), settings});
//   ... 셸 프레임마다 editScripts.Tick(&levels.Session(), &sparksSave) ...
//
// 레벨·prefab 사본의 임시 Registry에는 Start가 만든 binder가 같은 프로그램의 합류 host를 묶는다
// (54-EI11.ko.md 54.3절 — level의 TypeRegistry에 건다).
//
// 수명: 생성자 인자와 Start 인자(재료 view·layout·plugins·manager·level 재료)는 이 객체보다 오래
// 산다. 레벨 세션은 이 객체보다 먼저 끝난다(그 hook이 여기를 부른다). UI 스레드 전용이다.
class ShellSparksEditScripts {
public:
    ShellSparksEditScripts(Allocator& allocator, ShellOuterSubsystems& outerSubsystems,
                           EditorNotifications& notifications) noexcept;
    ~ShellSparksEditScripts() noexcept;

    ShellSparksEditScripts(const ShellSparksEditScripts&) = delete;
    ShellSparksEditScripts& operator=(const ShellSparksEditScripts&) = delete;

    // 레벨 세션 설정에 넣을 편집 World 끝 hook이다(40장 40.10절 5).
    EditorWorldEndHook WorldEndHook() noexcept;

    // 프로젝트 프로그램(Editor 타깃 `Program.sparkprogram.json`)을 읽어 session을 세운다(b-D1).
    // 재료가 비면 Info 뒤 session 없이 끝이다. 목록이 없으면 빈 프로그램 session이다(첫 저장
    // compile이 reload로 더한다). 읽기 실패는 Warning·실패 알림과 다시 세움 표지다(b-D3). assets는
    // 편집 bridge의 에셋 재료다(51장 ea-D5). 두 번 부르면 아무것도 하지 않는다(Warning). level은
    // 임시 Registry binder 재료다(types가 null이면 binder 없음 — 54.3절). 재료가 비어도
    // binder는 건다(host 없는 binder — 레벨의 Sparks 클래스 노드는 모르는 형).
    // plugins는 액션 이름 원천의 플러그인 폴더다(ShellSparksDictionary와 같은 목록).
    void Start(const ShellTryoutScripts& scripts, const ProjectLayout& layout,
               const ProjectPluginSet& plugins, const ShellSparksEditAssets& assets,
               const ShellSparksLevelContext& level) noexcept;

    // Start와 같되 목록 경로를 직접 받는다(Start가 프로젝트 재료로 경로를 만들어 부른다 — 시험은
    // 임시 폴더의 목록을 넘긴다). 목록이 없으면 빈 프로그램 session이다.
    void StartProgram(StringView programFile, const ProjectLayout& layout,
                      const ProjectPluginSet& plugins, const ShellSparksEditAssets& assets,
                      const ShellSparksLevelContext& level) noexcept;

    // 셸이 닫히기 시작했다(레벨 세션 소멸의 hook에서 다시 세우지 않는다 — 32.104절 f3-D9).
    void BeginShutdown() noexcept {
        closing_ = true;
    }

    // 셸 프레임 갱신이 저장 compile Tick 뒤에 부른다(b-D5·b-D6): 끝난 저장 compile을 보고(save가
    // null이면 건너뜀) 적용 구간을 돌고 묶기 실패를 본다. level이 null이면 열린 레벨이 없는 것과
    // 같다.
    void Tick(EditorLevelSession* level, const ShellSparksSave* save) noexcept;

    // 끝난 저장 compile 하나를 반영한다(Tick이 compile 수가 바뀌면 부른다 — 시험이 직접 부른다).
    // 성공이면 reload를 요청하거나, 다시 세움 표지가 있고 열린 레벨 World가 없으면 그 자리에서 다시
    // 세운다(32.128절 S2). level은 Tick과 같다.
    void OnCompileFinished(ProjectRebuildState result, EditorLevelSession* level) noexcept;

    // 프로그램에 일어난 일을 받을 함수다(하나 — 스크립트가 바뀌기를 기다리는 편집기 명령). null이면
    // 알리지 않는다. Tick 끝에 많아야 한 번, 기록부의 교체 구간이 닫힌 뒤에 부른다. Applied면 받은
    // 자리에서 Transaction을 열어도 된다. 한 Tick에 여러 일이 있었으면 마지막 것이다. 무엇이
    // 바뀌었는지는 알리지 않는다 — 기다리는 쪽이 Session()부터 다시 얻어 자기 클래스와 필드를
    // 찾는다. 셸이 닫히기 시작하면 (BeginShutdown) 부르지 않는다. context는 이 객체보다 오래 살거나
    // 먼저 null로 뗀다.
    //   editScripts.SetChangeListener(
    //       [](void* self, SparksProgramChange change) noexcept {
    //           static_cast<LevelScriptCommands*>(self)->OnProgramChange(change);
    //       }, this);
    using ChangeListener = void (*)(void* context, SparksProgramChange change) noexcept;
    void SetChangeListener(ChangeListener listener, void* context) noexcept {
        changeListener_ = listener;
        changeContext_ = context;
    }

    // 편집 World의 Sparks 객체가 새 것으로 바뀐 뒤 부를 함수다(하나). 문서의 판은 그대로라 문서를
    // 보는 쪽은 모른다. 빌려 쓰던 객체는 프로그램 적용보다 늦게 바뀌므로 SetChangeListener와 따로
    // 온다. Tick 끝에 많아야 한 번 부른다. 다시 세울 때는 World가 닫혀 있어 부르지 않는다. 그 밖은
    // SetChangeListener와 같다.
    //   editScripts.SetObjectsListener(
    //       [](void* self) noexcept { static_cast<ShellLightBake*>(self)->NoteEdited(); }, &bake);
    using ObjectsListener = void (*)(void* context) noexcept;
    void SetObjectsListener(ObjectsListener listener, void* context) noexcept {
        objectsListener_ = listener;
        objectsContext_ = context;
    }

    // 표에 넣은 session이다(없으면 nullptr — 시험·진단).
    ScriptSession* Session() const noexcept;

    // 건 binder다(없으면 nullptr — 시험·진단).
    ScriptRegistryBinder* LevelBinder() const noexcept {
        return binder_.Get();
    }

    // 다시 세움 표지가 있는지다(시험).
    bool RebuildPending() const noexcept {
        return rebuild_;
    }

private:
    static void OnWorldEnded(void* context, World& world) noexcept;
    // level 재료로 binder를 만들어 TypeRegistry에 건다(실패는 Error 뒤 binder 없음).
    void StartLevelBinder(const ShellSparksLevelContext& level) noexcept;
    void EndWorld(World& world) noexcept;
    // 새 host를 세워 표에 넣는다(실패면 알림·표지). 성공이면 참이다.
    bool OpenHost() noexcept;
    // 표지에 따라 host를 다시 세운다(묶인 World가 없을 때만 — hook 안·레벨 없음).
    void Rebuild() noexcept;
    // 옛 host를 닫는다(닫는 중 host 포함). 실패면 Warning과 닫는 중으로 쥔다. 닫았으면 참이다.
    bool CloseHost() noexcept;
    void RemoveFromTable() noexcept;
    void ApplyChanges(EditorLevelSession* level) noexcept;
    // 적용 결과를 알림 대기로 옮긴다. Unsupported면 표지를 세우고(levelOpen이면 "다시 열기"
    // 알림) 참이다.
    bool ReadReloadResult(bool levelOpen) noexcept;
    void QueueReloadFailure(ErrorCode error, StringView reason) noexcept;
    void CheckBinding(EditorLevelSession* level) noexcept;
    void ReportLoadFailure() noexcept;
    void ReportReopen() noexcept;
    void ReportReloadFailure() noexcept;
    // 다시 세우기가 막혔다(레벨 밖 Sparks 객체·옛 클래스 해제 Busy — 32.128절 리뷰 S1).
    void ReportRebuildBlocked() noexcept;
    void PostPending() noexcept;
    void NoteChange(SparksProgramChange change) noexcept {
        pendingChange_ = change;
        changePending_ = true;
    }

    void NotifyChange() noexcept;
    void NotifyObjects() noexcept;
    void CloseRebuildNotices() noexcept;

    Allocator& allocator_;
    ShellOuterSubsystems& outerSubsystems_;
    EditorNotifications& notifications_;
    const ProjectLayout* layout_ = nullptr;
    const ProjectPluginSet* plugins_ = nullptr;
    ShellSparksEditAssets assets_;
    String programFile_;
    UniquePtr<input::ActionNameDictionary> actions_;
    UniquePtr<ScriptProgramHost> host_;
    // 클래스 해제가 Busy라 닫지 못한 옛 host다(32.128절 S3 — 다음 기회에 다시 닫는다).
    UniquePtr<ScriptProgramHost> closingHost_;
    UniquePtr<input::ActionNameDictionary> closingActions_;
    // 셸 TypeRegistry에 건 binder다(소멸은 binder를 host에서 떼고 → binder 소멸 → host 닫기 순 —
    // 32.129절 R5).
    UniquePtr<ScriptRegistryBinder> binder_;
    // 묶기 실패를 이미 보고한 World다(World 끝 hook이 지운다).
    const World* reportedWorld_ = nullptr;
    // 이번 Tick의 적용 결과 알림이다(구간을 닫은 뒤 띄운다).
    String pendingFailure_;
    ErrorCode pendingError_ = ErrorCode::None;
    bool pendingFailed_ = false;
    bool pendingReopen_ = false;
    // 다음 Tick 끝에 알릴 일이다(World 끝 hook의 다시 세우기는 Tick 밖에서 일어난다).
    SparksProgramChange pendingChange_ = SparksProgramChange::Applied;
    bool changePending_ = false;
    ChangeListener changeListener_ = nullptr;
    void* changeContext_ = nullptr;
    // 이번 Tick에 열린 레벨의 객체가 바뀌었다.
    bool objectsChanged_ = false;
    ObjectsListener objectsListener_ = nullptr;
    void* objectsContext_ = nullptr;
    WeakPtr<ui::NotificationItem> loadNotice_;
    WeakPtr<ui::NotificationItem> reopenNotice_;
    WeakPtr<ui::NotificationItem> failureNotice_;
    WeakPtr<ui::NotificationItem> blockedNotice_;
    uint32 seenCompiles_ = 0;
    bool started_ = false;
    bool rebuild_ = false;
    bool closing_ = false;
};

} // namespace rocks::editor

#include "ShellSparksEditScripts.h"

#include "ShellOuterSubsystems.h"
#include "ShellSparksDictionary.h"
#include "ShellSparksSave.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <AssetDatabase/ProjectLayout.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/ProjectBuild/SparksProgramFile.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Transactions/ObjectRemap.h>
#include <EditorBackend/Transactions/ObjectReplaceScope.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <InputActions/ActionNameDictionary.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <ScriptGame/ScriptProgramHost.h>
#include <ScriptGame/ScriptRegistryBinder.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptWorld/ScriptSession.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <World/Subsystem.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

// 알림 글이다(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.128절 b-D7).
constexpr TextLiteral SparksEditLoadFailedText =
    Loc("Shell.Sparks.EditLoadFailed",
        "Sparks scripts failed to load in the level editor — fix the errors and reopen the level");
constexpr TextLiteral SparksEditReopenText =
    Loc("Shell.Sparks.EditReopen", "Reopen the level to apply the Sparks changes");
constexpr TextLiteral SparksEditReloadFailedText =
    Loc("Shell.Sparks.EditReloadFailed",
        "Sparks reload failed in the level editor — previous revision kept");
constexpr TextLiteral SparksEditRebuildBlockedText =
    Loc("Shell.Sparks.EditRebuildBlocked",
        "Sparks scripts could not be rebuilt — close the objects that use them or restart the "
        "editor");
// 실패 알림이 떠 있는 시간이다(초 — Tryout Sparks 알림과 같다).
constexpr float SparksEditNoticeExpire = 6.0f;
// 액션 원천 보고·목록 경로의 inline byte 수다(넘으면 할당한다).
constexpr usize SparksEditReportBytes = 1024;
constexpr usize SparksEditProgramFileBytes = 1024;

// 셸 종료 때 host를 닫는다(닫지 못하면 Error — 소멸이 Fatal로 원인을 남긴다).
void CloseSparksEditHostAtShutdown(UniquePtr<ScriptProgramHost>& host) noexcept {
    if (!host) {
        return;
    }

    if (auto closed = host->Close(); !closed) {
        Log::Error(LogSparksEdit,
                   "The level editor Sparks session could not close at shutdown ({Error}); Sparks "
                   "objects are still alive",
                   ErrorCodeName(closed.Error()));
    }
}

// 낡은 알림을 바로 사라지게 하고 잊는다(다시 세워 원인이 없어졌다).
void FadeSparksEditNotice(WeakPtr<ui::NotificationItem>& notice) noexcept {
    if (const SharedPtr<ui::NotificationItem> item = notice.Lock(); item) {
        item->Fadeout();
    }

    notice.Reset();
}

} // namespace

ShellSparksEditScripts::ShellSparksEditScripts(Allocator& allocator,
                                               ShellOuterSubsystems& outerSubsystems,
                                               EditorNotifications& notifications) noexcept
    : allocator_(allocator), outerSubsystems_(outerSubsystems), notifications_(notifications),
      programFile_(allocator), pendingFailure_(allocator) {
}

ShellSparksEditScripts::~ShellSparksEditScripts() noexcept {
    // 레벨 세션은 이미 끝났다(묶인 World 없음). 닫지 못하면 host 소멸이 Fatal로 원인을 남긴다
    // (32.105절 nit 3 — 셸 종료 때 Sparks 객체가 남은 계약 위반). binder는 host보다 먼저 뗀다(R5 —
    // 묶인 합류가 남았으면 binder 소멸이 Fatal로 원인을 남긴다).
    // 묶인 합류가 남아 떼지 못하면 SetHost가 Error를 남기고, 아래 binder 소멸이 Fatal로 끝낸다.
    if (binder_) {
        (void)binder_->SetHost(nullptr);
    }

    binder_.Reset();
    RemoveFromTable();
    CloseSparksEditHostAtShutdown(closingHost_);
    CloseSparksEditHostAtShutdown(host_);
}

EditorWorldEndHook ShellSparksEditScripts::WorldEndHook() noexcept {
    return EditorWorldEndHook{.ended = &ShellSparksEditScripts::OnWorldEnded, .context = this};
}

void ShellSparksEditScripts::Start(const ShellTryoutScripts& scripts, const ProjectLayout& layout,
                                   const ProjectPluginSet& plugins,
                                   const ShellSparksEditAssets& assets,
                                   const ShellSparksLevelContext& level) noexcept {
    if (started_) {
        Log::Warning(LogSparksEdit,
                     "The level editor Sparks scripts were started twice; the second start is "
                     "ignored");
        return;
    }

    if (scripts.projectDirectory.IsEmpty() || scripts.projectName.IsEmpty() ||
        scripts.configuration.IsEmpty()) {
        started_ = true;
        Log::Info(LogSparksEdit,
                  "The level editor runs without Sparks scripts: the project has no Sparks "
                  "program");
        StartLevelBinder(level);
        return;
    }

    StringBuilder<SparksEditProgramFileBytes> path(allocator_);
    if (auto made = SparksProgramFile(scripts.projectDirectory, scripts.projectName,
                                      scripts.configuration, path);
        !made) {
        started_ = true;
        Log::Warning(LogSparksEdit,
                     "The level editor runs without Sparks scripts: the program path could not "
                     "be made ({Error})",
                     ErrorCodeName(made.Error()));
        StartLevelBinder(level);
        return;
    }

    StartProgram(path.View(), layout, plugins, assets, level);
}

void ShellSparksEditScripts::StartProgram(StringView programFile, const ProjectLayout& layout,
                                          const ProjectPluginSet& plugins,
                                          const ShellSparksEditAssets& assets,
                                          const ShellSparksLevelContext& level) noexcept {
    if (started_) {
        Log::Warning(LogSparksEdit,
                     "The level editor Sparks scripts were started twice; the second start is "
                     "ignored");
        return;
    }

    started_ = true;
    layout_ = &layout;
    plugins_ = &plugins;
    assets_ = assets;
    if (auto assigned = programFile_.TryAssign(programFile); !assigned) {
        Log::Warning(LogSparksEdit,
                     "The level editor runs without Sparks scripts: the program path could not "
                     "be kept ({Error})",
                     ErrorCodeName(assigned.Error()));
        StartLevelBinder(level);
        return;
    }

    (void)OpenHost();
    StartLevelBinder(level);
}

void ShellSparksEditScripts::StartLevelBinder(const ShellSparksLevelContext& level) noexcept {
    if (level.types == nullptr) {
        return;
    }

    ScriptRegistryContext context;
    context.tags = level.tags;
    context.settings = level.settings;
    auto binder =
        UniquePtr<ScriptRegistryBinder>::TryMake(allocator_, allocator_, *level.types, context);
    // host가 없어도 건다(다시 세우기가 SetHost로 붙인다).
    Result<void> installed =
        binder ? binder.Value()->SetHost(host_.Get()) : Result<void>::Failure(binder.Error());
    if (installed) {
        installed = binder.Value()->Install();
    }

    if (!installed) {
        Log::Error(LogSparksEdit,
                   "The level editor could not offer Sparks classes to copies of levels and "
                   "prefabs ({Error}); copying the ones with Sparks classes fails",
                   ErrorCodeName(installed.Error()));
        return;
    }

    binder_ = Move(binder.Value());
}

ScriptSession* ShellSparksEditScripts::Session() const noexcept {
    return host_ ? &host_->Session() : nullptr;
}

void ShellSparksEditScripts::Tick(EditorLevelSession* level, const ShellSparksSave* save) noexcept {
    if (save != nullptr && save->CompileCount() != seenCompiles_) {
        seenCompiles_ = save->CompileCount();
        OnCompileFinished(save->LastResult(), level);
    }

    // 레벨 사본 binder가 묶여 있으면(Release 실패로 남은 합류) 적용 구간 전체를 건너뛴다(R4).
    if (host_ && (!binder_ || binder_->BoundCount() == 0)) {
        ApplyChanges(level);
    }

    // 적용이 그 자리에서 다시 세우다 막히면(레벨 없는 Unsupported) host가 없다(32.128절 재리뷰 M1).
    if (host_) {
        CheckBinding(level);
    }

    PostPending();
    NotifyObjects();
    NotifyChange();
}

void ShellSparksEditScripts::NotifyObjects() noexcept {
    if (!objectsChanged_) {
        return;
    }

    objectsChanged_ = false;
    if (objectsListener_ != nullptr && !closing_) {
        objectsListener_(objectsContext_);
    }
}

void ShellSparksEditScripts::NotifyChange() noexcept {
    if (!changePending_) {
        return;
    }

    // 부르기 전에 비운다(listener가 레벨을 닫으면 hook이 새 일을 적는다).
    changePending_ = false;
    if (changeListener_ != nullptr && !closing_) {
        changeListener_(changeContext_, pendingChange_);
    }
}

void ShellSparksEditScripts::OnCompileFinished(ProjectRebuildState result,
                                               EditorLevelSession* level) noexcept {
    if (programFile_.IsEmpty()) {
        return;
    }

    if (result != ProjectRebuildState::Succeeded) {
        // 취소한 컴파일은 다시 돈다(ShellSparksSave의 변경 표시).
        if (result == ProjectRebuildState::Failed) {
            NoteChange(SparksProgramChange::CompileFailed);
        }

        return;
    }

    // 끝낼 레벨 World가 없으면 표지의 다시 세우기를 hook까지 미루지 않는다(32.128절 S2).
    const bool levelOpen = level != nullptr && level->GetWorld() != nullptr;
    if (rebuild_ && !levelOpen && !closing_) {
        Rebuild();
        return;
    }

    if (!host_) {
        // 앞서 프로그램을 열지 못했다. 고친 저장도 레벨이 닫혀야 새 session으로 세워진다.
        if (rebuild_ && levelOpen) {
            pendingReopen_ = true;
            NoteChange(SparksProgramChange::Blocked);
        }

        return;
    }

    auto reloaded = host_->ReloadProgram();
    if (reloaded) {
        // 적용은 Tick의 적용 구간이 한다(묶이지 않았으면 다음 묶기 — session 계약).
        return;
    }

    if (reloaded.Error() == ErrorCode::Unsupported) {
        // 모듈 없는 목록은 지금 session에 적용할 수 없다(f-D4) — host를 다시 세운다(레벨이 없으면
        // 그 자리에서, 있으면 그 World가 끝날 때).
        rebuild_ = true;
        if (!levelOpen && !closing_) {
            Rebuild();
            return;
        }

        pendingReopen_ = true;
        NoteChange(SparksProgramChange::Blocked);
        return;
    }

    // 원인 Warning은 host가 남겼다.
    QueueReloadFailure(reloaded.Error(), StringView());
}

void ShellSparksEditScripts::OnWorldEnded(void* context, World& world) noexcept {
    static_cast<ShellSparksEditScripts*>(context)->EndWorld(world);
}

void ShellSparksEditScripts::EndWorld(World& world) noexcept {
    // 묶기에 실패한 World는 묶이지 않은 채 끝난다(32.105절 nit 1).
    if (host_ && host_->Session().BoundWorld() == &world) {
        if (auto ended = host_->Session().EndWorld(world, ScriptWorldEnd::Travel); !ended) {
            Log::Error(LogSparksEdit,
                       "The level editor Sparks session could not release the ended level World "
                       "({Error})",
                       ErrorCodeName(ended.Error()));
        }
    }

    if (reportedWorld_ == &world) {
        reportedWorld_ = nullptr;
    }

    if (rebuild_ && !closing_) {
        Rebuild();
    }
}

bool ShellSparksEditScripts::OpenHost() noexcept {
    auto actions = UniquePtr<input::ActionNameDictionary>::TryMake(allocator_, allocator_);
    auto host = UniquePtr<ScriptProgramHost>::TryMake(allocator_, allocator_);
    if (!actions || !host) {
        Log::Warning(LogSparksEdit,
                     "The level editor runs without Sparks scripts: the script session could not "
                     "be made ({Error})",
                     ErrorCodeName(ErrorCode::OutOfMemory));
        rebuild_ = true;
        ReportLoadFailure();
        return false;
    }

    // 액션 리터럴을 쓰는 모듈은 빈 사전이면 링크가 거부되고 그 사유가 로그에 남는다(b-D2).
    StringBuilder<SparksEditReportBytes> report(allocator_);
    Array<String> configs(allocator_);
    Result<void> built = CollectSparksConfigDirectories(
        allocator_, layout_->EngineDirectory(), layout_->ConfigDirectory(), *plugins_, configs);
    if (built) {
        built = BuildSparksActionDictionary(allocator_, configs.View(), *actions.Value(), report);
    }

    if (!built) {
        Log::Warning(LogSparksEdit,
                     "The level editor Sparks scripts run without input actions ({Error}):\n"
                     "{Report}",
                     ErrorCodeName(built.Error()), report.View());
        auto empty = UniquePtr<input::ActionNameDictionary>::TryMake(allocator_, allocator_);
        if (!empty) {
            rebuild_ = true;
            ReportLoadFailure();
            return false;
        }

        actions.Value() = Move(empty.Value());
    }

    const ScriptProgramBridges bridges{.assets = assets_.manager,
                                       .editAssets = assets_.lookup,
                                       .actions = actions.Value().Get(),
                                       .windowActions = false,
                                       .catalog = assets_.catalog};
    if (auto opened = host.Value()->Open(programFile_.View(), bridges, ScriptProgramMissing::Empty);
        !opened) {
        // 깨진 목록을 빈 프로그램으로 바꾸지 않는다 — 그 Actor가 조용히 모르는 형이 된다(b-D3).
        Log::Warning(LogSparksEdit,
                     "The level editor runs without Sparks scripts: the program at {Path} could "
                     "not be read ({Error})",
                     programFile_.View(), ErrorCodeName(opened.Error()));
        rebuild_ = true;
        ReportLoadFailure();
        return false;
    }

    actions_ = Move(actions.Value());
    host_ = Move(host.Value());
    if (auto added = outerSubsystems_.Add(SubsystemKeyOf<ScriptSession>(), &host_->Session());
        !added) {
        Log::Error(
            LogSparksEdit,
            "The level editor Sparks session could not be offered to level Worlds ({Error}); "
            "levels open without Sparks scripts",
            ErrorCodeName(added.Error()));
        (void)CloseHost();
        rebuild_ = true;
        ReportLoadFailure();
        return false;
    }

    return true;
}

void ShellSparksEditScripts::Rebuild() noexcept {
    if (host_) {
        ScriptSession& session = host_->Session();
        if (session.BoundWorld() != nullptr) {
            return;
        }

        const ScriptRuntime* runtime = session.Runtime();
        const usize alive = runtime != nullptr ? runtime->AttachedInstanceCount() : 0;
        if (alive != 0) {
            Log::Warning(LogSparksEdit,
                         "The Sparks scripts could not be rebuilt: {Count} Sparks objects are "
                         "still alive outside the level; restart the editor to apply the changes",
                         static_cast<uint64>(alive));
            ReportRebuildBlocked();
            return;
        }
    }

    // binder를 옛 host에서 먼저 뗀다(R5). 묶인 합류가 남아 떼지 못하면 옛 host를 닫지 않는다.
    if (binder_) {
        if (auto detached = binder_->SetHost(nullptr); !detached) {
            ReportRebuildBlocked();
            return;
        }
    }

    if (!CloseHost()) {
        // 옛 host가 열린 채 남았으면(앞서 닫지 못한 host가 먼저 막힘) binder를 다시 붙인다 — 편집
        // World와 레벨 사본이 같은 프로그램을 쓴다. 닫는 중으로 옮겨졌으면 host 없음이 맞다.
        if (binder_ && host_) {
            (void)binder_->SetHost(host_.Get());
        }

        ReportRebuildBlocked();
        return;
    }

    if (!OpenHost()) {
        NoteChange(SparksProgramChange::Unavailable);
        return;
    }

    // 떼어 둔 binder라 실패하지 않는다.
    if (binder_) {
        (void)binder_->SetHost(host_.Get());
    }

    rebuild_ = false;
    NoteChange(SparksProgramChange::Rebuilt);
    Log::Info(LogSparksEdit, "The Sparks scripts were rebuilt for the level editor");
    CloseRebuildNotices();
}

bool ShellSparksEditScripts::CloseHost() noexcept {
    // 앞서 닫지 못한 host가 먼저다(32.128절 S3 — 그 형이 해제돼야 새 host가 같은 TypeId를
    // 등록한다).
    if (closingHost_) {
        if (auto closed = closingHost_->Close(); !closed) {
            Log::Warning(LogSparksEdit,
                         "The Sparks scripts could not be rebuilt: objects outside the level "
                         "still use the old Sparks classes ({Error}); close them or restart the "
                         "editor",
                         ErrorCodeName(closed.Error()));
            return false;
        }

        closingHost_.Reset();
        closingActions_.Reset();
    }

    if (!host_) {
        return true;
    }

    RemoveFromTable();
    if (auto closed = host_->Close(); !closed) {
        Log::Warning(LogSparksEdit,
                     "The Sparks scripts could not be rebuilt: objects outside the level still "
                     "use the old Sparks classes ({Error}); close them or restart the editor",
                     ErrorCodeName(closed.Error()));
        closingHost_ = Move(host_);
        closingActions_ = Move(actions_);
        return false;
    }

    host_.Reset();
    actions_.Reset();
    return true;
}

void ShellSparksEditScripts::RemoveFromTable() noexcept {
    outerSubsystems_.Remove(SubsystemKeyOf<ScriptSession>());
}

void ShellSparksEditScripts::ApplyChanges(EditorLevelSession* level) noexcept {
    ScriptSession& session = host_->Session();
    WorldDocument* document = level != nullptr ? level->Document() : nullptr;
    if (document == nullptr) {
        // 열린 레벨이 없다: 기록할 문서가 없어 구간 없이 적용하고 변경 묶음은 버린다(b-D6 1).
        bool unsupported = false;
        if (session.ReloadPending()) {
            (void)session.ApplyPendingReload();
            unsupported = ReadReloadResult(false);
        }

        if (ScriptRuntime* runtime = session.Runtime();
            runtime != nullptr && session.BoundWorld() != nullptr) {
            runtime->NotifyFrameEnd();
        }

        (void)session.DrainEditChanges();
        host_->Collect();
        // 끝낼 World가 없으니 그 자리에서 다시 세운다(32.128절 S2·리뷰 N2 — "다시 열기" 알림 없음).
        // 묶이지 않은 session의 적용은 지금 Unsupported를 내지 않는다(모듈 더하기·빼기도 성공) —
        // session 계약이 바뀌면 이 경로가 받는다(재리뷰 nit).
        if (unsupported && !closing_) {
            Rebuild();
        }

        return;
    }

    // 거래·끌기가 열린 동안은 적용·프레임 끝·정리를 모두 미룬다(rm-D1 — 32.128절 N3).
    TransactionHistory& history = document->History();
    if (!history.CheckIdle()) {
        return;
    }

    {
        ObjectReplaceScope scope(history);
        if (!scope.IsOpen()) {
            return;
        }

        if (session.ReloadPending()) {
            (void)session.ApplyPendingReload();
            (void)ReadReloadResult(true);
        }

        // 교체 대기 재시도가 Remap 앞에서 revision을 바꾸게 한다(rm-D1).
        if (ScriptRuntime* runtime = session.Runtime();
            runtime != nullptr && session.BoundWorld() != nullptr) {
            runtime->NotifyFrameEnd();
        }

        const ScriptEditChanges changes = session.DrainEditChanges();
        objectsChanged_ = !changes.IsEmpty();
        SelectionSet& selection = document->Selection();
        bool fallBack = changes.incomplete;
        if (!fallBack && !changes.IsEmpty()) {
            const ObjectRemapInput input{changes.pairs, changes.ended, changes.revisedTypes};
            auto remapped = history.RemapObjects(input);
            Result<bool> selected = Result<bool>::Success(false);
            if (remapped) {
                selected = selection.Remap(input);
            }

            if (!remapped || !selected) {
                // DrainEditChanges가 만든 입력은 검사를 지난다 — 여기 오면 Sparks 쪽 버그다.
                Log::Error(LogSparksEdit,
                           "The Sparks reload changes could not be remapped ({Error})",
                           ErrorCodeName(!remapped ? remapped.Error() : selected.Error()));
                fallBack = true;
            }
        }

        if (fallBack) {
            // 옛 객체·revision을 가리키는 기록을 남기지 않는다(rm-D2 — 비우기는 구간을 닫을 때).
            history.RequestReset();
            (void)selection.ClearReinstanced();
            Log::Warning(LogSparksEdit,
                         "The Sparks reload result is incomplete; the undo history was reset");
        }
    }

    host_->Collect();
    // 세대를 바꾼 뒤라야 임시 Registry에 새 프로그램을 묶을 수 있다.
    level->FinishScriptReload();
}

bool ShellSparksEditScripts::ReadReloadResult(bool levelOpen) noexcept {
    const ScriptSessionReload& reload = host_->Session().LastReload();
    if (reload.error == ErrorCode::None) {
        // 적용은 runtime이 Output Log에 남겼다(f3-D5).
        // 앞 컴파일을 이제 적용한 것이면, 같은 Tick에 안 마지막 컴파일의 실패를 알린다.
        if (!changePending_ || pendingChange_ != SparksProgramChange::CompileFailed) {
            NoteChange(SparksProgramChange::Applied);
        }

        return false;
    }

    if (reload.error == ErrorCode::Unsupported) {
        rebuild_ = true;
        pendingReopen_ = levelOpen;
        NoteChange(SparksProgramChange::Blocked); // 그 자리에서 다시 세우면 Rebuilt가 덮는다
        return true;
    }

    QueueReloadFailure(reload.error, reload.reason);
    return false;
}

void ShellSparksEditScripts::QueueReloadFailure(ErrorCode error, StringView reason) noexcept {
    NoteChange(SparksProgramChange::Refused);
    pendingFailed_ = true;
    pendingError_ = error;
    pendingFailure_.Clear();
    if (reason.IsEmpty()) {
        return;
    }

    // 사유를 쥐지 못하면 알림 부제는 오류 이름이다(사유는 runtime이 이미 로그에 남겼다).
    if (auto kept = pendingFailure_.TryAssign(reason); !kept) {
        Log::Warning(LogSparksEdit,
                     "The Sparks reload failure reason could not be kept for the notice ({Error}); "
                     "the notice shows the error name",
                     ErrorCodeName(kept.Error()));
    }
}

void ShellSparksEditScripts::CheckBinding(EditorLevelSession* level) noexcept {
    // 편집 World 서비스는 묶기 실패를 Error로 남기고 묶이지 않은 채 연다(f3-D11). 모듈이 있는데
    // 열린 레벨 World가 묶이지 않았으면 그 실패다(World마다 한 번).
    const World* world = level != nullptr ? level->GetWorld() : nullptr;
    const ScriptSession& session = host_->Session();
    if (world == nullptr || session.ModuleCount() == 0 || session.BoundWorld() == world ||
        reportedWorld_ == world) {
        return;
    }

    reportedWorld_ = world;
    rebuild_ = true;
    ReportLoadFailure();
}

void ShellSparksEditScripts::ReportLoadFailure() noexcept {
    // 같은 원인이 레벨을 열 때마다 되풀이돼도 열린 알림은 하나다(32.105절 nit 4).
    if (loadNotice_.Lock()) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = Text(SparksEditLoadFailedText);
    info.defaultState = ui::NotificationCompletionState::Fail;
    info.expireDuration = SparksEditNoticeExpire;
    (void)notifications_.AddShowLogLink(info);
    // 띄우지 못하면 Add가 원인 Warning을 남긴다.
    if (auto added = notifications_.Add(Move(info)); added) {
        loadNotice_ = added.Value();
    }
}

void ShellSparksEditScripts::ReportReopen() noexcept {
    if (reopenNotice_.Lock()) {
        return;
    }

    // 사람이 레벨을 다시 열 때까지 남는다(단추는 레벨 다시 열기 명령이 생기면 단다 — f3-D5).
    ui::NotificationInfo info(allocator_);
    info.text = Text(SparksEditReopenText);
    info.fireAndForget = false;
    info.useThrobber = false;
    info.useSuccessFailIcons = false;
    if (auto added = notifications_.Add(Move(info)); added) {
        added.Value()->SetCompletionState(ui::NotificationCompletionState::Pending);
        reopenNotice_ = added.Value();
    }
}

void ShellSparksEditScripts::ReportReloadFailure() noexcept {
    // 같은 일의 실패 알림은 하나다(새 실패가 앞 알림을 바꾼다 — Tryout 32.101절 N3와 같다).
    if (const SharedPtr<ui::NotificationItem> previous = failureNotice_.Lock(); previous) {
        previous->Fadeout();
    }

    ui::NotificationInfo info(allocator_);
    info.text = Text(SparksEditReloadFailedText);
    info.subText =
        Text::FromValue(pendingFailure_.IsEmpty() ? StringView(ErrorCodeName(pendingError_))
                                                  : pendingFailure_.View());
    info.defaultState = ui::NotificationCompletionState::Fail;
    info.expireDuration = SparksEditNoticeExpire;
    (void)notifications_.AddShowLogLink(info);
    if (auto added = notifications_.Add(Move(info)); added) {
        failureNotice_ = added.Value();
    }
}

void ShellSparksEditScripts::ReportRebuildBlocked() noexcept {
    NoteChange(SparksProgramChange::Blocked);
    // 다시 열어도 고쳐지지 않으므로 "다시 열기" 알림을 닫는다(32.128절 리뷰 S1).
    FadeSparksEditNotice(reopenNotice_);
    if (blockedNotice_.Lock()) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = Text(SparksEditRebuildBlockedText);
    info.defaultState = ui::NotificationCompletionState::Fail;
    info.expireDuration = SparksEditNoticeExpire;
    (void)notifications_.AddShowLogLink(info);
    if (auto added = notifications_.Add(Move(info)); added) {
        blockedNotice_ = added.Value();
    }
}

void ShellSparksEditScripts::PostPending() noexcept {
    if (pendingReopen_) {
        pendingReopen_ = false;
        ReportReopen();
    }

    if (pendingFailed_) {
        pendingFailed_ = false;
        ReportReloadFailure();
    }
}

void ShellSparksEditScripts::CloseRebuildNotices() noexcept {
    FadeSparksEditNotice(loadNotice_);
    FadeSparksEditNotice(reopenNotice_);
    FadeSparksEditNotice(blockedNotice_);
}

} // namespace rocks::editor

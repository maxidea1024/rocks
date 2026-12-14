#include "ShellAutosave.h"

#include "ShellAssetEditing.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Documents/LoadingSavingSettings.generated.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <Localization/Loc.h>
#include <UiFramework/Notifications/NotificationItem.h>

namespace rocks::editor {

namespace {

// 경고 알림 글이다(32장 STD143 — UE PackageAutoSaver "Autosave in {N} seconds", 대상 수는 없다).
constexpr TextLiteral AutosaveWarningText =
    Loc("Shell.Autosave.Warning",
        "{Seconds, plural, one {Autosave in # second} other {Autosave in # seconds}}");
constexpr TextLiteral AutosavePendingText = Loc("Shell.Autosave.Pending", "Autosave pending");
constexpr TextLiteral AutosaveCancelText = Loc("Shell.Autosave.Cancel", "Cancel");
constexpr TextLiteral AutosaveCancelTipText = Loc("Shell.Autosave.CancelTip", "Postpone Autosave");
constexpr TextLiteral AutosaveSaveNowText = Loc("Shell.Autosave.SaveNow", "Save Now");
constexpr TextLiteral AutosaveSaveNowTipText = Loc("Shell.Autosave.SaveNowTip", "Force Autosave");
// 닫기 글이다(UE와 같다 — 저장 성공은 Rocks 동기 쓰기라 "Autosaved").
constexpr TextLiteral AutosaveSavedText = Loc("Shell.Autosave.Saved", "Autosaved");
constexpr TextLiteral AutosavePostponedText = Loc("Shell.Autosave.Postponed", "Autosave postponed");
constexpr TextLiteral AutosaveFailedText =
    Loc("Shell.Autosave.Failed", "Auto-save failed. Please check the log for the details.");
constexpr TextLiteral AutosaveNothingText = Loc("Shell.Autosave.Nothing", "Already auto-saved.");
// 경고 알림 폭이다(UE WidthOverride 240 — 남은 초가 바뀌어도 크기가 흔들리지 않게).
constexpr float AutosaveNoticeWidth = 240.0f;

// 마감까지 남은 초다(올림 — 0 이하는 마감이 지났다).
int64 AutosaveSecondsLeft(DateTime now, DateTime due) noexcept {
    const int64 ticks = (due - now).Ticks();
    if (ticks <= 0) {
        return 0;
    }

    return (ticks + TimeSpan::TicksPerSecond - 1) / TimeSpan::TicksPerSecond;
}

} // namespace

ShellAutosave::ShellAutosave(Allocator& allocator, EditorPackageSet& set,
                             platform::FileSystem& files, const ProjectLayout& layout,
                             EditorNotifications& notifications, config::ConfigContext* settings,
                             EditorLevelSession* levels) noexcept
    : allocator_(allocator), set_(set), service_(allocator, set, files, layout),
      notifications_(notifications), settings_(settings), levels_(levels) {
}

ShellAutosave::~ShellAutosave() noexcept {
    Detach();
    // 떠 있는 경고 알림은 단추를 숨기고(Pending을 벗어난다) 사라지게 한다 — 단추 콜백이 이
    // 객체를 부르지 않게.
    if (const SharedPtr<ui::NotificationItem> item = warning_.Lock()) {
        item->SetCompletionState(ui::NotificationCompletionState::None);
        item->ExpireAndFadeout();
    }
}

Result<void> ShellAutosave::SetAssetEditing(ShellAssetEditing* assetEditing) noexcept {
    if (service_.IsStarted() || shutdown_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    assetEditing_ = assetEditing;
    return Result<void>::Success();
}

Result<void> ShellAutosave::Start(DateTime now) noexcept {
    if (service_.IsStarted() || shutdown_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 표는 Start 전에만 읽는다(읽지 않고 시작하면 다음 표 쓰기가 지난 세션 표를 덮는다).
    if (auto loaded = service_.LoadRestoreTable(); loaded) {
        pendingRestore_ = loaded.Value();
    } else {
        Log::Warning(LogEditorFramework,
                     "The autosave restore table could not be read ({Error}); its copies are not "
                     "offered for restore",
                     ErrorCodeName(loaded.Error()));
    }

    // 구독·레벨 걸기를 서비스 시작 전에 한다(실패하면 떼기만 하면 된다 — 시작한 서비스는 되돌릴
    // 수 없다).
    ApplySettings();
    if (settings_ != nullptr) {
        auto handle = settings_->OnSynced().TryAddLambda(
            [this](const config::SyncChanges& changes) noexcept { OnSynced(changes); });
        if (!handle) {
            return Result<void>::Failure(handle.Error());
        }

        synced_ = handle.Value();
    }

    if (levels_ != nullptr) {
        if (auto set = levels_->SetAutosave(&service_); !set) {
            Detach();
            return set;
        }

        attachedLevels_ = true;
    }

    if (assetEditing_ != nullptr) {
        if (auto set = assetEditing_->SetAutosave(&service_); !set) {
            Detach();
            return set;
        }

        attachedAssets_ = true;
    }

    lastNow_ = now;
    if (auto started = service_.Start(now); !started) {
        Detach();
        return started;
    }

    Log::Info(LogEditorFramework, "Autosave started (every {Minutes} minutes, {State})",
              service_.Settings().intervalMinutes,
              service_.Settings().enabled ? StringView("enabled") : StringView("disabled"));
    return Result<void>::Success();
}

void ShellAutosave::Tick(DateTime now, bool busy) noexcept {
    if (!service_.IsStarted()) {
        return;
    }

    lastNow_ = now;
    service_.SetShellBusy(busy);
    if (service_.IsWarningDue(now)) {
        ShowWarning(now);
    }

    auto ticked = service_.Tick(now);
    if (!ticked) {
        Log::Error(LogEditorFramework, "The autosave tick failed ({Error})",
                   ErrorCodeName(ticked.Error()));
        return;
    }

    const AutosaveTickResult& result = ticked.Value();
    if (result.state == AutosaveTickState::Disabled) {
        CloseWarning(Text(AutosavePostponedText), ui::NotificationCompletionState::None);
        return;
    }

    if (result.state != AutosaveTickState::Ran) {
        return;
    }

    if (result.failed > 0) {
        CloseWarning(Text(AutosaveFailedText), ui::NotificationCompletionState::Fail);
    } else if (result.written > 0) {
        CloseWarning(Text(AutosaveSavedText), ui::NotificationCompletionState::Success);
    } else {
        CloseWarning(Text(AutosaveNothingText), ui::NotificationCompletionState::None);
    }
}

void ShellAutosave::Postpone() noexcept {
    service_.Postpone(lastNow_);
    CloseWarning(Text(AutosavePostponedText), ui::NotificationCompletionState::None);
}

void ShellAutosave::SaveNow() noexcept {
    service_.RequestNow();
}

Result<void> ShellAutosave::RestoreRows(Array<AutosaveRestoreRow>& out) const noexcept {
    out.Clear();
    Array<const AutosaveEntry*> carried(allocator_);
    if (auto listed = service_.CarriedEntries(carried); !listed) {
        return listed;
    }

    if (auto reserved = out.TryReserve(carried.Size()); !reserved) {
        return reserved;
    }

    for (const AutosaveEntry* entry : carried) {
        AutosaveRestoreRow row(allocator_);
        row.asset = entry->asset;
        row.savedAt = entry->savedAt;
        row.newAsset = !entry->hasOriginal;
        if (auto copied = row.path.TryAssign(entry->logicalPath.View()); !copied) {
            return copied;
        }

        (void)out.TryPushBack(Move(row));
    }

    return Result<void>::Success();
}

Result<void> ShellAutosave::ApplyRestore(Span<const AssetId> chosen,
                                         AutosaveRestoreReport& report) noexcept {
    report.restored = 0;
    report.failures.Clear();
    report.firstLevel = AssetId{};
    report.undiscarded = 0;
    pendingRestore_ = false;
    Array<AutosaveRestoreRow> rows(allocator_);
    if (auto listed = RestoreRows(rows); !listed) {
        return listed;
    }

    // 고른 이어받은 항목(표 순서)과 나머지다.
    Array<AssetId> restore(allocator_);
    Array<AssetId> drop(allocator_);
    if (auto reserved = restore.TryReserve(rows.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = drop.TryReserve(rows.Size()); !reserved) {
        return reserved;
    }

    for (const AutosaveRestoreRow& row : rows) {
        bool picked = false;
        for (const AssetId id : chosen) {
            picked = picked || id == row.asset;
        }

        (void)(picked ? restore.TryPushBack(row.asset) : drop.TryPushBack(row.asset));
    }

    if (!restore.IsEmpty()) {
        Array<AutosaveRestoreOutcome> outcomes(allocator_);
        if (auto restored = service_.Restore(restore.View(), outcomes); !restored) {
            return restored;
        }

        for (const AutosaveRestoreOutcome& outcome : outcomes) {
            if (outcome.error == ErrorCode::None) {
                ++report.restored;
                if (report.firstLevel.IsNull() && IsLevelPackage(outcome.asset)) {
                    report.firstLevel = outcome.asset;
                }

                continue;
            }

            AutosaveRestoreFailure failure(allocator_);
            failure.asset = outcome.asset;
            failure.error = outcome.error;
            failure.code = outcome.failure.code;
            for (const AutosaveRestoreRow& row : rows) {
                if (row.asset == outcome.asset) {
                    if (auto copied = failure.path.TryAssign(row.path.View()); !copied) {
                        return copied;
                    }
                }
            }

            Log::Warning(LogEditorFramework,
                         "The autosaved copy of {Path} could not be restored ({Error}, {Code}); it "
                         "is offered again next time",
                         failure.path.View(), ErrorCodeName(failure.error),
                         AssetDiagnosticName(failure.code));
            if (auto added = report.failures.TryPushBack(Move(failure)); !added) {
                return added;
            }
        }
    }

    if (!drop.IsEmpty()) {
        auto discarded = service_.Discard(drop.View());
        if (!discarded) {
            return Result<void>::Failure(discarded.Error());
        }

        report.undiscarded = discarded.Value();
    }

    Log::Info(LogEditorFramework,
              "Restored {Restored} autosaved assets ({Failed} failed, {Dropped} discarded)",
              report.restored, report.failures.Size(), drop.Size());
    return Result<void>::Success();
}

Result<uint32> ShellAutosave::SkipRestore() noexcept {
    AutosaveRestoreReport report(allocator_);
    if (auto applied = ApplyRestore({}, report); !applied) {
        return Result<uint32>::Failure(applied.Error());
    }

    return Result<uint32>::Success(report.undiscarded);
}

void ShellAutosave::DeferRestore() noexcept {
    if (!pendingRestore_) {
        return;
    }

    pendingRestore_ = false;
    Log::Info(LogEditorFramework,
              "The autosave restore was put off; the autosaved assets are offered again next time");
}

bool ShellAutosave::IsLevelPackage(AssetId id) const noexcept {
    const EditorPackageInfo* info = set_.Find(id);
    if (info == nullptr) {
        return false;
    }

    ObjectRegistry& registry = set_.Registry();
    const ObjectAccessContext access = set_.Access();
    auto representative = registry.FindChild(access, info->package, StringView());
    return representative && registry.Resolve<LevelAsset>(access, representative.Value());
}

void ShellAutosave::Shutdown() noexcept {
    if (!service_.IsStarted()) {
        return;
    }

    Detach();
    CloseWarning(Text(AutosavePostponedText), ui::NotificationCompletionState::None);
    shutdown_ = true;
    if (auto ended = service_.Shutdown(true); !ended) {
        Log::Warning(LogEditorFramework, "Autosave could not shut down ({Error})",
                     ErrorCodeName(ended.Error()));
    }
}

void ShellAutosave::ApplySettings() noexcept {
    if (settings_ == nullptr) {
        Log::Info(LogEditorFramework,
                  "Autosave runs without a settings context; the default settings are used");
        return;
    }

    const void* value = settings_->FindSettings(GeneratedType<LoadingSavingSettings>::Id());
    if (value == nullptr) {
        Log::Warning(LogEditorFramework,
                     "The autosave settings are not registered in the settings context; the "
                     "current settings stay");
        return;
    }

    service_.SetSettings(*static_cast<const LoadingSavingSettings*>(value));
}

void ShellAutosave::OnSynced(const config::SyncChanges& changes) noexcept {
    const TypeId type = GeneratedType<LoadingSavingSettings>::Id();
    for (const TypeId changed : changes.settings) {
        if (changed == type) {
            ApplySettings();
            return;
        }
    }
}

void ShellAutosave::ShowWarning(DateTime now) noexcept {
    const int64 seconds = AutosaveSecondsLeft(now, service_.NextDue());
    const SharedPtr<ui::NotificationItem> shown = warning_.Lock();
    if (shown != nullptr && seconds == shownSeconds_) {
        return;
    }

    Text text = seconds > 0 ? Text::Format(AutosaveWarningText, {{"Seconds", seconds}})
                            : Text(AutosavePendingText);
    shownSeconds_ = seconds;
    if (shown != nullptr) {
        if (auto set = shown->SetText(text); !set) {
            Log::Warning(LogEditorFramework, "The autosave warning text could not be set ({Error})",
                         ErrorCodeName(set.Error()));
        }

        return;
    }

    ShellAutosave* self = this;
    ui::NotificationInfo info(allocator_);
    info.text = Move(text);
    info.fireAndForget = false;
    info.useThrobber = false;
    info.useSuccessFailIcons = false;
    info.widthOverride = AutosaveNoticeWidth;
    if (!info.buttons.TryPushBack(ui::NotificationButtonInfo{
            .text = Text(AutosaveCancelText),
            .toolTip = Text(AutosaveCancelTipText),
            .onClicked =
                Delegate<void()>::CreateLambda([self]() noexcept { self->Postpone(); })}) ||
        !info.buttons.TryPushBack(ui::NotificationButtonInfo{
            .text = Text(AutosaveSaveNowText),
            .toolTip = Text(AutosaveSaveNowTipText),
            .onClicked = Delegate<void()>::CreateLambda([self]() noexcept { self->SaveNow(); })})) {
        Log::Warning(LogEditorFramework, "The autosave warning could not be built ({Error})",
                     ErrorCodeName(ErrorCode::OutOfMemory));
        return;
    }

    // 알림을 띄우지 못해도(셸 밖) 경고는 낸 것으로 본다 — 원인은 알림 서비스가 Warning으로 남긴다.
    service_.NoteWarningShown();
    auto added = notifications_.Add(Move(info));
    if (!added) {
        return;
    }

    added.Value()->SetCompletionState(ui::NotificationCompletionState::Pending);
    warning_ = added.Value();
}

void ShellAutosave::CloseWarning(Text&& text, ui::NotificationCompletionState state) noexcept {
    const SharedPtr<ui::NotificationItem> item = warning_.Lock();
    warning_.Reset();
    shownSeconds_ = -1;
    if (item == nullptr) {
        return;
    }

    if (auto set = item->SetText(text); !set) {
        Log::Warning(LogEditorFramework,
                     "The autosave notification text could not be set ({Error})",
                     ErrorCodeName(set.Error()));
    }

    item->SetCompletionState(state);
    item->ExpireAndFadeout();
    closed_ = item;
    closedText_ = Move(text);
}

void ShellAutosave::Detach() noexcept {
    if (synced_.IsValid()) {
        (void)settings_->OnSynced().Remove(synced_);
        synced_ = DelegateHandle{};
    }

    if (attachedLevels_) {
        (void)levels_->SetAutosave(nullptr);
        attachedLevels_ = false;
    }

    if (attachedAssets_) {
        (void)assetEditing_->SetAutosave(nullptr);
        attachedAssets_ = false;
    }
}

} // namespace rocks::editor

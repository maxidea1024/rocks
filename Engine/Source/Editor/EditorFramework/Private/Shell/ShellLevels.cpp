#include "ShellLevels.h"

#include "ShellLevelConfig.h"
#include "ShellMissingPlugins.h"
#include "ShellTryout.h"

#include <EditorFramework/Commands/CommandMenuItems.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Commands/HistoryMenuText.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>

#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditableContent.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Engine/Engine.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <Localization/Loc.h>
#include <Platform/Thread.h>
#include <PlatformWindow/Clipboard.h>
#include <PlatformWindow/Window.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

namespace {

// 저장 물음 단추 번호다(CustomDialog 결과).
constexpr int32 PromptSaveButton = 0;
constexpr int32 PromptDiscardButton = 1;

// 창 제목의 이름 앞 구분과 dirty 마커다(레벨 이름은 경로 마지막 칸).
constexpr StringView TitleSeparator = " - ";
constexpr StringView TitleDirtyMark = "*";

// LevelAsset 종류의 표시 이름이다(33장 STD148 — UE "Level").
constexpr TextLiteral LevelKindText = Loc("AssetKind.LevelAsset", "Level");
// Open Level 대화상자 제목이다(UE FileHelpers "Open Level").
constexpr TextLiteral OpenLevelTitleText = Loc("Levels.Dialog.OpenLevelTitle", "Open Level");
constexpr TextLiteral PromptTitleText = Loc("Levels.Prompt.Title", "Save Changes");
constexpr TextLiteral PromptMessageText =
    Loc("Levels.Prompt.Message", "Save changes to ''{Name}''?");
constexpr TextLiteral PromptSaveText = ui::CommonText::Save;
constexpr TextLiteral PromptDiscardText = Loc("Levels.Prompt.Discard", "Don''t Save");
constexpr TextLiteral PromptCancelText = ui::CommonText::Cancel;
constexpr TextLiteral MissingOneText =
    Loc("Levels.Saved.MissingOne",
        "Level saved. A referenced asset could not be found; save the level again after it "
        "returns.");
constexpr TextLiteral MissingManyText =
    Loc("Levels.Saved.MissingMany",
        "Level saved. {Count} referenced assets could not be found; save the level again after "
        "they return.");
constexpr TextLiteral ErrorTitleText = Loc("Levels.Error.Title", "Level");
constexpr TextLiteral OpenFailedText =
    Loc("Levels.Error.Open", "The level could not be opened ({Error}, {Diagnostic}).");
constexpr TextLiteral SaveFailedText =
    Loc("Levels.Error.Save", "The level could not be saved ({Error}, {Diagnostic}).");
constexpr TextLiteral CreateFailedText =
    Loc("Levels.Error.Create", "The level could not be created ({Error}, {Diagnostic}).");

// 실패 문구다(오류 코드와 진단 코드 이름).
Text FailureText(const TextLiteral& pattern, ErrorCode error,
                 const AssetDiagnostic& diagnostic) noexcept {
    return Text::Format(pattern,
                        {{"Error", Text::FromValue(ErrorCodeName(error))},
                         {"Diagnostic", Text::FromValue(AssetDiagnosticName(diagnostic.code))}});
}

// 편집 World의 작업 스레드 수다. 게임 World와 같은 규칙이다(EngineConfig::gcWorkers의 자동 값).
UniquePtr<WorkerScheduler> StartLevelWorkers(Allocator& allocator) noexcept {
    const uint32 processors = platform::LogicalProcessorCount();
    WorkerSchedulerConfig config;
    config.workerCount =
        math::Min(processors > 1 ? processors - 1 : 0u, EngineConfig::MaxAutoGcWorkers);
    if (config.workerCount == 0) {
        return {};
    }

    auto made = UniquePtr<WorkerScheduler>::TryMake(allocator, allocator);
    const Result<void> started =
        made ? made.Value()->Start(config) : Result<void>::Failure(made.Error());
    if (!started) {
        Log::Warning(LogEditorFramework,
                     "The worker threads of the level World could not start, so its background "
                     "work runs on the UI thread ({Error})",
                     ErrorCodeName(started.Error()));
        return {};
    }

    return Move(made.Value());
}

} // namespace

ShellLevels::ShellLevels(Allocator& allocator, ShellAssets& assets,
                         SharedPtr<ui::TextShaper> shaper,
                         const WorldSubsystemCatalog* subsystemCatalog,
                         config::ConfigContext* settings, OuterSubsystemLookup outerSubsystems,
                         EditorWorldEndHook worldEnded, EditorWorldServices* worldServices,
                         const tags::TagDictionary* tags) noexcept
    : allocator_(allocator), assets_(assets), shaper_(Move(shaper)), tags_(tags),
      workers_(StartLevelWorkers(allocator)),
      session_(allocator, MakeShellLevelConfig(assets, {.subsystemCatalog = subsystemCatalog,
                                                        .settings = settings,
                                                        .outerSubsystems = outerSubsystems,
                                                        .worldEnded = worldEnded,
                                                        .worldServices = worldServices,
                                                        .tags = tags,
                                                        .scheduler = workers_.Get()})),
      title_(allocator), newLevelPath_(allocator) {
    // 에셋 흐름(삭제·이름 바꾸기·임포트 교체)이 열린 레벨 패키지를 세션 쪽으로 닫는다(24.4절).
    assets_.Session().SetPackageCloser(&session_);
}

ShellLevels::~ShellLevels() noexcept {
    choosingLevel_.Reset();
    pending_ = {};
    if (prompt_ && prompt_->IsOpen()) {
        (void)prompt_->Close();
    }

    if (message_ && message_->IsOpen()) {
        (void)message_->Close();
    }

    kind_.Reset();
    if (auto app = app_.Lock(); app && *app && mainFrameCommands_) {
        (*app)->RemoveWindowCommands(*mainFrameCommands_);
        (*app)->RemoveWindowCommands(*genericCommands_);
    }

    // 나가기에서 Don't Save를 골랐으면 버린다(경고 없이 — 사용자가 고른 것이다). 물음 없이 끝나는
    // 경로(self-test·창 실패)는 세션 소멸자가 Warning을 남기는 대신 여기서 남긴다.
    if (session_.IsOpen()) {
        if (session_.IsDirty() && !exitConfirmed_) {
            Log::Warning(LogEditorFramework,
                         "The shell is ending with unsaved level changes; they are discarded");
        }

        if (auto closed = session_.Close(true); !closed) {
            Log::Warning(LogEditorFramework, "The level could not be closed at shutdown ({Error})",
                         ErrorCodeName(closed.Error()));
        }
    }

    assets_.Session().SetPackageCloser(nullptr);
}

Result<void> ShellLevels::Initialize(const ui::CommandSet& generic, const ui::CommandSet& mainFrame,
                                     const ui::BindingManager& bindings) noexcept {
    if (mainFrameCommands_ || genericCommands_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto mainFrameList =
        SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, mainFrame, bindings);
    auto genericList =
        SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, generic, bindings);
    if (!mainFrameList || !genericList) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    ShellLevels* self = this;
    auto added = mainFrameList.Value()->Map(
        MainFrameSaveLevelCommand,
        {.execute = Delegate<void()>::CreateLambda([self]() noexcept { (void)self->SaveLevel(); }),
         .canExecute =
             Delegate<bool()>::CreateLambda([self]() noexcept { return self->CanSave(); })});
    if (added) {
        added = mainFrameList.Value()->Map(
            MainFrameNewLevelCommand,
            {.execute = Delegate<void()>::CreateLambda([self]() noexcept {
                 if (auto opened = self->NewLevelDialog(); !opened) {
                     Log::Warning(LogEditorFramework,
                                  "The New Level dialog could not be opened ({Error})",
                                  ErrorCodeName(opened.Error()));
                 }
             }),
             .canExecute = Delegate<bool()>::CreateLambda(
                 [self]() noexcept { return self->CanNewLevel(); })});
    }

    if (added) {
        added = mainFrameList.Value()->Map(
            MainFrameOpenLevelCommand,
            {.execute = Delegate<void()>::CreateLambda([self]() noexcept {
                 if (auto opened = self->OpenLevelDialog(); !opened) {
                     Log::Warning(LogEditorFramework,
                                  "The Open Level dialog could not be opened ({Error})",
                                  ErrorCodeName(opened.Error()));
                 }
             }),
             .canExecute = Delegate<bool()>::CreateLambda(
                 [self]() noexcept { return self->CanOpenLevelDialog(); })});
    }

    if (added) {
        added = genericList.Value()->Map(
            GenericUndoCommand,
            {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->Undo(); }),
             .canExecute =
                 Delegate<bool()>::CreateLambda([self]() noexcept { return self->CanUndo(); })});
    }

    if (added) {
        added = genericList.Value()->Map(
            GenericRedoCommand,
            {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->Redo(); }),
             .canExecute =
                 Delegate<bool()>::CreateLambda([self]() noexcept { return self->CanRedo(); })});
    }

    if (!added) {
        return added;
    }

    mainFrameCommands_ = Move(mainFrameList.Value());
    genericCommands_ = Move(genericList.Value());
    return Result<void>::Success();
}

Result<void> ShellLevels::RegisterKind(AssetKindRegistry& kinds) noexcept {
    ShellLevels* self = this;
    auto token = kinds.Register(
        {.type = GeneratedType<LevelAsset>::Id(),
         .displayName = Text(LevelKindText),
         .icon = ui::VectorImageKey::FromPath("AssetBrowser/Level"),
         .tint = ui::ThemeSlot::AccentOrange,
         .categories = AssetCategoryBit(AssetCategory::Basic),
         .open =
             AssetOpener::CreateLambda([self](AssetId id) noexcept { return self->OpenLevel(id); }),
         .create = AssetCreator::CreateLambda(
             [self](const AssetCreateArgs& args) noexcept { return self->CreateLevel(args); }),
         .lease = {}});
    if (!token) {
        return Result<void>::Failure(token.Error());
    }

    kind_ = Move(token.Value());
    return Result<void>::Success();
}

Result<void> ShellLevels::AttachCommands(ui::Application& app,
                                         const SharedPtr<ui::Element>& scope) noexcept {
    if (!mainFrameCommands_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (app_.Lock()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto weak = app.WeakContext();
    if (!weak) {
        return Result<void>::Failure(weak.Error());
    }

    if (auto added = app.AddWindowCommands(mainFrameCommands_, scope); !added) {
        return added;
    }

    if (auto added = app.AddWindowCommands(genericCommands_, scope); !added) {
        app.RemoveWindowCommands(*mainFrameCommands_);
        return added;
    }

    app_ = Move(weak.Value());
    return Result<void>::Success();
}

void ShellLevels::AttachWindow(ui::UiWindowSet& windows, ui::UiWindow& primary,
                               const SharedPtr<ui::Element>& anchor) noexcept {
    windows_ = &windows;
    primary_ = &primary;
    anchor_ = anchor;
    titled_ = false;
}

void ShellLevels::DetachWindow() noexcept {
    pending_ = {};
    windows_ = nullptr;
    primary_ = nullptr;
    anchor_.Reset();
}

void ShellLevels::Tick() noexcept {
    if (windows_ == nullptr || primary_ == nullptr) {
        return;
    }

    const bool dirty = session_.IsDirty();
    if (titled_ && titleGeneration_ == session_.Generation() && titleDirty_ == dirty) {
        return;
    }

    String title(allocator_);
    if (auto built = BuildTitle(title); !built) {
        Log::Warning(LogEditorFramework, "The window title could not be built ({Error})",
                     ErrorCodeName(built.Error()));
        return;
    }

    // 같은 상태를 다시 묻지 않게 실패해도 상태를 기억한다(원인은 남긴다).
    titled_ = true;
    titleGeneration_ = session_.Generation();
    titleDirty_ = dirty;
    if (titleHandler_.IsBound()) {
        String level(allocator_);
        if (auto named = LevelName(level); !named) {
            Log::Warning(LogEditorFramework, "The level name could not be built ({Error})",
                         ErrorCodeName(named.Error()));
        } else {
            titleHandler_.Execute(level.View(), dirty);
        }
    }

    if (title.View() == title_.View()) {
        return;
    }

    if (auto set = windows_->SetTitle(*primary_, Text::FromValue(title.View())); !set) {
        Log::Warning(LogEditorFramework, "The window title could not be set ({Error})",
                     ErrorCodeName(set.Error()));
        return;
    }

    title_ = Move(title);
}

Result<void> ShellLevels::OpenLevel(AssetId id) noexcept {
    if (session_.IsOpen() && session_.LevelId() == id) {
        RevealLevel();
        return Result<void>::Success();
    }

    if (IsCloseBlocked()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (session_.IsOpen() && session_.IsDirty()) {
        ShellLevels* self = this;
        ConfirmDiscard(Continuation::CreateLambda([self, id]() noexcept {
            // 물음에서 버리기를 골랐거나 저장했다 — 버리고 연다(실패는 OpenLevel이 알린다).
            if (auto closed = self->session_.Close(true); !closed) {
                Log::Warning(LogEditorFramework, "The open level could not be closed ({Error})",
                             ErrorCodeName(closed.Error()));
                return;
            }

            (void)self->OpenLevel(id);
        }));
        return Result<void>::Success();
    }

    AssetDiagnostic failure;
    auto opened = OpenSession(id, &failure);
    if (!opened) {
        Log::Error(LogEditorFramework, "The level could not be opened ({Error}, {Diagnostic})",
                   ErrorCodeName(opened.Error()), AssetDiagnosticName(failure.code));
        ShowError(FailureText(OpenFailedText, opened.Error(), failure));
        return opened;
    }

    NoticeMissingPlugins();
    RevealLevel();

    return Result<void>::Success();
}

Result<void> ShellLevels::OpenLevelQuiet(AssetId id, AssetDiagnostic* failure) noexcept {
    if (session_.IsOpen()) {
        if (session_.LevelId() == id) {
            return Result<void>::Success();
        }

        return Result<void>::Failure(ErrorCode::Busy);
    }

    auto opened = OpenSession(id, failure);
    if (opened) {
        NoticeMissingPlugins();
        RevealLevel();
    }

    return opened;
}

Result<void> ShellLevels::OpenSession(AssetId id, AssetDiagnostic* failure) noexcept {
    EditorPackageSet& set = assets_.Session().Packages();
    const bool wasOpen = set.Find(id) != nullptr;
    auto entry = assets_.Session().Service().Index().FindById(id);
    if (!wasOpen && !entry) {
        // 열리지 않았고 색인에도 없으면 판정할 마운트가 없다 — 세션 열기가 그 오류를 낸다.
        return session_.Open(id, failure);
    }

    const AssetMount mount = wasOpen ? set.Find(id)->mount : entry.Value()->mount;
    if (IsEditableContentMount(set.Layout(), mount)) {
        return session_.Open(id, failure);
    }

    // 열기 전에 열린 id(id 순)를 적어 둔다 — 실패하면 이 호출이 연 패키지(레벨과 그 의존 닫힘)만
    // 닫는다(EditorPackageSet::CloseOpened).
    Array<AssetId> before(allocator_);
    if (auto reserved = before.TryReserve(set.Count()); !reserved) {
        return reserved;
    }

    for (usize at = 0; at < set.Count(); ++at) {
        (void)before.TryPushBack(set.At(at).id);
    }

    const auto closeOpened = [&]() noexcept {
        if (auto closed = set.CloseOpened(before.View()); !closed) {
            Log::Warning(LogEditorFramework,
                         "The packages opened for the level {Id} could not be closed after the "
                         "level failed to open ({Error})",
                         id, ErrorCodeName(closed.Error()));
        }
    };

    if (!wasOpen) {
        if (auto opened = set.Open(id, nullptr, failure); !opened) {
            closeOpened();
            return Result<void>::Failure(opened.Error());
        }
    }

    if (auto marked = MarkReadOnlyContent(set, id); !marked) {
        closeOpened();
        return Result<void>::Failure(marked.Error());
    }

    auto opened = session_.Open(id, failure);
    if (!opened) {
        closeOpened();
        return opened;
    }

    // 저장하지 않은 새 패키지는 논리 경로를, 저장된 패키지는 색인 경로를 쓴다(둘 다 비면 id).
    const EditorPackageInfo* info = set.Find(id);
    const StringView path = entry             ? entry.Value()->path.View()
                            : info != nullptr ? info->logicalPath.View()
                                              : StringView();
    if (path.IsEmpty()) {
        Log::Info(LogEditorFramework, "The level {Id} is engine content and opened read-only", id);
    } else {
        Log::Info(LogEditorFramework, "The level {Path} is engine content and opened read-only",
                  path);
    }

    return opened;
}

Result<AssetId> ShellLevels::CreateLevel(const AssetCreateArgs& args) noexcept {
    AssetOperationReport report(allocator_);
    if (auto created = assets_.Session().CreateLevel(args.path, report, args.choice); !created) {
        Log::Error(LogEditorFramework,
                   "The level '{Path}' could not be created ({Error}, {Diagnostic})", args.path,
                   ErrorCodeName(created.Error()), AssetDiagnosticName(report.diagnostic.code));
        ShowError(FailureText(CreateFailedText, created.Error(), report.diagnostic));
        return Result<AssetId>::Failure(created.Error());
    }

    return Result<AssetId>::Success(report.id);
}

bool ShellLevels::CanOpenLevelDialog() const noexcept {
    return !IsChoosingLevel() && anchor_ && browsing_ != nullptr &&
           browsing_->CanMakeAssetPicker() && !IsTryoutRunning();
}

Result<void> ShellLevels::OpenLevelDialog() noexcept {
    if (IsChoosingLevel()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!CanOpenLevelDialog()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 고른 뒤에 거부하지 않는다.
    if (IsCloseBlocked()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // UE FOpenAssetDialogConfig(World 클래스, 한 개 고르기 — FileHelpers.cpp 2940행)다.
    const TypeId levelType = GeneratedType<LevelAsset>::Id();
    ShellLevels* self = this;
    auto opened = browsing_->OpenAssetPicker(
        *anchor_,
        {.title = Text(OpenLevelTitleText),
         .config = {.types = Span<const TypeId>(&levelType, 1),
                    .selection = AssetPickerSelectionMode::Single},
         .onChosen = AssetPickerCallback::CreateLambda([self](Span<const AssetId> ids) noexcept {
             if (!ids.IsEmpty()) {
                 // 실패는 OpenLevel이 오류 대화상자로 알린다.
                 (void)self->OpenLevel(ids[0]);
             }
         })});
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    choosingLevel_ = Move(opened.Value());
    return Result<void>::Success();
}

bool ShellLevels::SaveLevel() noexcept {
    if (!session_.IsOpen()) {
        return false;
    }

    AssetDiagnostic failure;
    auto saved = session_.Save(&failure);
    if (!saved) {
        Log::Error(LogEditorFramework, "The level could not be saved ({Error}, {Diagnostic})",
                   ErrorCodeName(saved.Error()), AssetDiagnosticName(failure.code));
        ShowError(FailureText(SaveFailedText, saved.Error(), failure));
        return false;
    }

    NoticeMissingReferences(saved.Value().missingReferences);
    saved_.ExecuteIfBound(session_.LevelId());
    return true;
}

void ShellLevels::NoticeMissingPlugins() noexcept {
    if (missingPlugins_ == nullptr || session_.SkippedTypes().IsEmpty()) {
        return;
    }

    String name(allocator_);
    if (auto named = LevelName(name); !named) {
        Log::Warning(LogEditorFramework, "The level name could not be built ({Error})",
                     ErrorCodeName(named.Error()));
        return;
    }

    missingPlugins_->ReportLevel(name.View(), session_.SkippedTypes());
}

void ShellLevels::NoticeMissingReferences(uint32 count) noexcept {
    // 대상마다의 로그는 저장이 남겼다.
    if (count == 0 || notifications_ == nullptr) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = count == 1 ? Text(MissingOneText)
                           : Text::Format(MissingManyText, {{"Count", static_cast<uint64>(count)}});
    if (notifications_->HasShowLog()) {
        (void)notifications_->AddShowLogLink(info);
    }

    // 더하지 못한 까닭은 Add가 Warning으로 남긴다(STD93).
    (void)notifications_->Add(Move(info));
}

void ShellLevels::Undo() noexcept {
    Step(true);
}

void ShellLevels::Redo() noexcept {
    Step(false);
}

void ShellLevels::Step(bool undo) noexcept {
    EditorWorldSource& source = EditedWorld();
    WorldDocument* document = source.Document();
    if (document == nullptr) {
        return;
    }

    const CommandHeader header{.requestId = ++requestId_, .document = document->Id()};
    const CommandResult result =
        undo ? source.Commands().Undo(header) : source.Commands().Redo(header);
    if (result.status != CommandStatus::Success) {
        Log::Warning(LogEditorFramework, "The level {Step} failed ({Error})",
                     StringView(undo ? "undo" : "redo"), ErrorCodeName(result.error));
    }
}

bool ShellLevels::CanSave() const noexcept {
    return session_.IsOpen() && session_.IsDirty() && !session_.IsReadOnly();
}

EditorWorldSource& ShellLevels::EditedWorld() noexcept {
    if (tryout_ != nullptr) {
        return tryout_->PanelWorld();
    }

    return session_;
}

const WorldDocument* ShellLevels::EditedDocument() const noexcept {
    return tryout_ != nullptr ? tryout_->PanelWorld().Document() : session_.Document();
}

bool ShellLevels::CanUndo() const noexcept {
    const WorldDocument* document = EditedDocument();
    return document != nullptr && document->History().CanUndo().allowed;
}

bool ShellLevels::CanRedo() const noexcept {
    const WorldDocument* document = EditedDocument();
    return document != nullptr && document->History().CanRedo().allowed;
}

void ShellLevels::AddEditEntries(ui::MenuBuilder& menu) const noexcept {
    if (!genericCommands_) {
        return;
    }

    const WorldDocument* document = EditedDocument();
    menu.AddEntry(UndoMenuText(document),
                  CommandMenuAction(*genericCommands_, GenericUndoCommand, Text()),
                  CommandShortcut(*genericCommands_, GenericUndoCommand));
    menu.AddEntry(RedoMenuText(document),
                  CommandMenuAction(*genericCommands_, GenericRedoCommand, Text()),
                  CommandShortcut(*genericCommands_, GenericRedoCommand));
}

bool ShellLevels::IsPrompting() const noexcept {
    return prompt_ && prompt_->IsOpen();
}

void ShellLevels::ConfirmDiscard(Continuation&& next) noexcept {
    if (!session_.IsOpen() || !session_.IsDirty()) {
        next.ExecuteIfBound();
        return;
    }

    if (IsPrompting()) {
        Log::Info(LogEditorFramework, "A save prompt is already open; the request is ignored");
        return;
    }

    if (!anchor_) {
        // 물을 창이 없으면 버리지 않는다(창 밖 경로 — 계약 위반).
        Log::Error(LogEditorFramework, "The save prompt has no window; the request is canceled");
        return;
    }

    String name(allocator_);
    Result<void> shown = LevelName(name);
    auto dialog = SharedPtr<ui::CustomDialog>::TryMake(allocator_, allocator_, shaper_);
    if (shown && !dialog) {
        shown = Result<void>::Failure(dialog.Error());
    }

    SharedPtr<ui::TextLabel> body;
    if (shown) {
        auto label = ui::MakePlainLabel(
            allocator_, shaper_,
            Text::Format(PromptMessageText, {{"Name", Text::FromValue(name.View())}}),
            ui::NormalFontSize);
        if (label) {
            body = label.Value();
        } else {
            shown = Result<void>::Failure(label.Error());
        }
    }

    if (shown) {
        ui::CustomDialogButton buttons[] = {
            {.text = PromptSaveText,
             .role = ui::CustomDialogButtonRole::Confirm,
             .primary = true,
             .enabled = !session_.IsReadOnly()},
            {.text = PromptDiscardText},
            {.text = PromptCancelText, .role = ui::CustomDialogButtonRole::Cancel}};
        shown = dialog.Value()->Initialize(
            {.title = PromptTitleText, .content = body, .buttons = buttons});
    }

    if (shown) {
        pending_ = Move(next);
        prompt_ = dialog.Value();
        ShellLevels* self = this;
        shown = prompt_->Show(
            *anchor_, ui::CustomDialog::ClosedCallback::CreateLambda(
                          [self](int32 result) noexcept { self->HandlePromptClosed(result); }));
        if (!shown) {
            pending_ = {};
            prompt_.Reset();
        }
    }

    if (!shown) {
        // 묻지 못한 변경은 버리지 않는다.
        Log::Warning(LogEditorFramework, "The save prompt could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

void ShellLevels::HandlePromptClosed(int32 result) noexcept {
    Continuation next = Move(pending_);
    if (result == PromptSaveButton) {
        if (!SaveLevel()) {
            return;
        }
    } else if (result != PromptDiscardButton) {
        Log::Info(LogEditorFramework, "The save prompt was canceled");
        return;
    }

    next.ExecuteIfBound();
}

void ShellLevels::ShowError(const Text& message) noexcept {
    if (!anchor_) {
        return;
    }

    if (message_ && message_->IsOpen()) {
        (void)message_->Close();
    }

    auto dialog = SharedPtr<ui::MessageDialog>::TryMake(
        allocator_, allocator_, shaper_,
        ui::Platform{.readClipboardText = &platform::ReadClipboardText,
                     .writeClipboardText = &platform::WriteClipboardText});
    Result<void> shown = dialog ? Result<void>::Success() : Result<void>::Failure(dialog.Error());
    if (shown) {
        shown = dialog.Value()->Initialize({.category = ui::AppMessageCategory::Error,
                                            .type = ui::AppMessageType::Ok,
                                            .message = message.Clone(),
                                            .title = ErrorTitleText});
    }

    if (shown) {
        message_ = dialog.Value();
        shown = message_->Show(*anchor_, ui::MessageDialog::ResultCallback::CreateLambda(
                                             [](ui::AppReturnType) noexcept {}));
    }

    if (!shown) {
        Log::Warning(LogEditorFramework, "The level error message could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

Result<void> ShellLevels::BuildTitle(String& out) const noexcept {
    out.Clear();
    if (auto added = out.TryAppend(ShellProductTitle); !added) {
        return added;
    }

    if (!session_.IsOpen()) {
        return Result<void>::Success();
    }

    String name(allocator_);
    if (auto named = LevelName(name); !named) {
        return named;
    }

    auto added = out.TryAppend(TitleSeparator);
    if (added) {
        added = out.TryAppend(name.View());
    }

    if (added && session_.IsDirty()) {
        added = out.TryAppend(TitleDirtyMark);
    }

    return added;
}

Result<void> ShellLevels::LevelName(String& out) const noexcept {
    out.Clear();
    String path(allocator_);
    if (!session_.LevelPath(path)) {
        return Result<void>::Success();
    }

    auto parsed = ParseLogicalPath(allocator_, path.View());
    if (!parsed) {
        // 색인에 있는 경로는 늘 검증한 경로다(계약 위반) — 원인을 남기고 경로 전체를 보인다.
        Log::Warning(LogEditorFramework, "The level path could not be parsed ({Error}): {Path}",
                     ErrorCodeName(parsed.Error()), path.View());
        return out.TryAppend(path.View());
    }

    return out.TryAppend(parsed.Value().Name());
}

} // namespace rocks::editor

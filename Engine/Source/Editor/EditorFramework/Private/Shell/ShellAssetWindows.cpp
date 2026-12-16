#include "ShellAssetWindows.h"

#include "ShellAssetEditing.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <PlatformWindow/Window.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

namespace {

// dirty 에셋 창 제목 끝 표지다(UE 에셋 편집기 탭 "*").
constexpr StringView AssetWindowDirtyMark = "*";
constexpr TextLiteral AssetWindowErrorTitleText = Loc("AssetWindow.Error.Title", "Asset");
constexpr TextLiteral AssetWindowOpenFailedText =
    Loc("AssetWindow.Error.Open", "The asset could not be opened ({Error}, {Diagnostic}).");
constexpr TextLiteral AssetWindowSaveFailedText =
    Loc("AssetWindow.Error.Save", "The asset could not be saved ({Error}, {Diagnostic}).");

Text AssetWindowFailureText(const TextLiteral& pattern, ErrorCode error,
                            const AssetDiagnostic& diagnostic) noexcept {
    return Text::Format(pattern,
                        {{"Error", Text::FromValue(ErrorCodeName(error))},
                         {"Diagnostic", Text::FromValue(AssetDiagnosticName(diagnostic.code))}});
}

} // namespace

ShellAssetWindows::ShellAssetWindows(Allocator& allocator, ShellAssetEditing& editing,
                                     ShellExtensions& extensions, const ui::CommandSet& generic,
                                     const ui::CommandSet& assetEditor,
                                     const ui::BindingManager& bindings,
                                     SharedPtr<ui::TextShaper> shaper, ShellAssetBrowsing* browsing,
                                     bool hidden) noexcept
    : allocator_(allocator), editing_(editing), extensions_(extensions), generic_(generic),
      assetEditor_(assetEditor), bindings_(bindings), shaper_(Move(shaper)), browsing_(browsing),
      entries_(allocator), retired_(allocator), hidden_(hidden) {
}

ShellAssetWindows::~ShellAssetWindows() noexcept {
    Detach();
}

Result<void> ShellAssetWindows::Attach(ui::UiWindowSet& windows, ui::UiWindow& primary,
                                       const SharedPtr<ui::Element>& anchor,
                                       AssetKindRegistry& kinds) noexcept {
    if (windows_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!editing_.IsStarted()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto added = windows.AddListener(*this); !added) {
        return added;
    }

    if (auto added = editing_.Editing().AddListener(*this); !added) {
        windows.RemoveListener(*this);
        return added;
    }

    ShellAssetWindows* self = this;
    auto fallback = kinds.SetFallbackOpener(
        AssetOpener::CreateLambda([self](AssetId id) noexcept { return self->Open(id); }));
    if (!fallback) {
        editing_.Editing().RemoveListener(*this);
        windows.RemoveListener(*this);
        return Result<void>::Failure(fallback.Error());
    }

    fallback_ = Move(fallback.Value());
    kinds_ = &kinds;
    extensions_.SetAssetDetailsListener(this);
    windows_ = &windows;
    primary_ = &primary;
    anchor_ = anchor;
    listening_ = true;
    return Result<void>::Success();
}

void ShellAssetWindows::Detach() noexcept {
    if (windows_ == nullptr) {
        return;
    }

    fallback_.Reset();
    kinds_ = nullptr;
    extensions_.SetAssetDetailsListener(nullptr);
    // 남은 창은 집합이 닫는다 — 내용과 문서를 먼저 놓고 창 명령이 이 객체를 부르지 않게 뗀다.
    for (UniquePtr<Entry>& entry : entries_) {
        ReleaseDocument(*entry);
        if (entry->window != nullptr) {
            ui::Application& app = entry->window->App();
            if (entry->generic) {
                app.RemoveWindowCommands(*entry->generic);
            }

            if (entry->assetEditor) {
                app.RemoveWindowCommands(*entry->assetEditor);
            }
        }
    }

    if (listening_) {
        editing_.Editing().RemoveListener(*this);
        listening_ = false;
    }

    windows_->RemoveListener(*this);
    // 셸 끝이다(창은 곧 집합과 함께 부서지고 기능 모듈은 그 뒤에 내려간다) — lease를 바로 놓는다.
    entries_.Clear();
    retired_.Clear();
    if (message_ && message_->IsOpen()) {
        (void)message_->Close();
    }

    message_.Reset();
    windows_ = nullptr;
    primary_ = nullptr;
    anchor_.Reset();
}

Result<void> ShellAssetWindows::Open(AssetId id) noexcept {
    if (windows_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 하나만 연다: 있는 창을 앞으로 가져온다(UE FAssetEditorManager::OpenEditorForAsset의
    // FocusWindow).
    if (Entry* existing = FindEntry(id)) {
        if (!hidden_) {
            existing->window->NativeWindow().ShowAndActivate();
        }

        return Result<void>::Success();
    }

    // 닫기를 요청했지만 아직 닫히지 않은 창(Close 뒤 Step 전)은 되살린다 — 새 창을 열면 같은 문서를
    // 두 창이 쓰다가 옛 창이 문서를 닫아 새 창까지 닫힌다.
    for (UniquePtr<Entry>& entry : entries_) {
        if (entry->id == id && entry->closing && entry->document != nullptr) {
            entry->closing = false;
            if (!hidden_) {
                entry->window->NativeWindow().ShowAndActivate();
            }

            return Result<void>::Success();
        }
    }

    return OpenNew(id);
}

Result<void> ShellAssetWindows::OpenNew(AssetId id) noexcept {
    // 실패 알림은 여는 쪽 몫이다(AssetOpener 계약).
    AssetDiagnostic failure;
    const auto fail = [this, id, &failure](ErrorCode error, StringView stage) noexcept {
        Log::Error(
            LogEditorFramework,
            "The asset window for {Id} could not be opened at {Stage} ({Error}, {Diagnostic})", id,
            stage, ErrorCodeName(error), AssetDiagnosticName(failure.code));
        ShowError(AssetWindowFailureText(AssetWindowOpenFailedText, error, failure));
        return Result<void>::Failure(error);
    };

    if (!extensions_.HasAssetDetails()) {
        return fail(ErrorCode::NotFound, "the details factory");
    }

    // 이 호출이 연 문서만 실패하면 닫는다(다른 쪽이 연 문서는 그대로).
    const bool hadDocument = editing_.Editing().FindDocument(id) != nullptr;
    auto document = editing_.Open(id, &failure);
    if (!document) {
        return fail(document.Error(), "the document");
    }

    AssetDocument* opened = document.Value();
    const auto undo = [this, opened, hadDocument]() noexcept {
        if (!hadDocument) {
            if (auto closed = editing_.CloseDocument(*opened); !closed) {
                Log::Warning(LogEditorFramework,
                             "The asset document opened for a failed window could not be closed "
                             "({Error})",
                             ErrorCodeName(closed.Error()));
            }
        }
    };

    EditorPackageSet& set = editing_.Assets().Packages();
    auto object = set.Registry().FindChild(set.Access(), opened->Package(), "");
    if (!object) {
        undo();
        return fail(object.Error(), "the asset object");
    }

    auto made = UniquePtr<Entry>::TryMake(allocator_, allocator_);
    if (!made) {
        undo();
        return fail(made.Error(), "the window entry");
    }

    Entry& entry = *made.Value();
    entry.id = id;
    entry.document = opened;
    auto content = extensions_.MakeAssetDetails({.allocator = &allocator_,
                                                 .document = opened,
                                                 .commands = &editing_.Commands(),
                                                 .object = object.Value(),
                                                 .assets = &editing_.Assets(),
                                                 .browsing = browsing_,
                                                 .kinds = kinds_,
                                                 .shaper = shaper_});
    if (!content) {
        undo();
        return fail(content.Error(), "the details content");
    }

    entry.content = Move(content.Value());
    // 문서를 닫기 전에 내용을 놓는다(되돌림 경로 공통).
    const auto undoContent = [&entry, &undo]() noexcept {
        if (entry.content.release.IsBound()) {
            Delegate<void()> release = Move(entry.content.release);
            release.Execute();
        }

        undo();
    };

    // 창을 더한 뒤 목록 넣기가 실패하지 않게 미리 자리를 잡는다.
    Result<void> built = entries_.TryReserve(entries_.Size() + 1);
    if (built) {
        built = MakeCommands(entry);
    }

    if (built) {
        built = BuildTitle(entry, entry.title);
    }
    if (!built) {
        undoContent();
        return fail(built.Error(), "the commands and title");
    }

    platform::WindowDesc desc;
    desc.title = entry.title.View();
    desc.width = AssetWindowWidth;
    desc.height = AssetWindowHeight;
    desc.visible = !hidden_;
    desc.icons = windows_->WindowIcons();
    // 주 창 위의 편집 창이다(owner — 작업 표시줄 단추 없음). 크기를 바꾸고 최소화·최대화한다.
    desc.owner = &primary_->NativeWindow();
    desc.centerOnOwner = true;
    desc.minimizable = true;
    desc.maximizable = true;
    desc.frame = platform::WindowFrame::Custom;
    auto window = platform::Window::Create(allocator_, desc);
    // 직접 그린 테두리를 지원하지 않는 플랫폼은 OS 테두리로 연다(주 창과 같다).
    if (!window && window.Error() == ErrorCode::Unsupported) {
        desc.frame = platform::WindowFrame::System;
        window = platform::Window::Create(allocator_, desc);
    }

    if (!window) {
        undoContent();
        return fail(window.Error(), "the OS window");
    }

    auto added = windows_->Add(Move(window.Value()), entry.content.element,
                               Text::FromValue(entry.title.View()));
    if (!added) {
        undoContent();
        return fail(added.Error(), "the window set");
    }

    entry.window = added.Value();
    ui::Application& app = entry.window->App();
    Result<void> attached = app.AddWindowCommands(entry.generic);
    if (attached) {
        attached = app.AddWindowCommands(entry.assetEditor);
    }

    if (!attached) {
        // 아직 그리지 않은 창이라 바로 뺀다(집합 Remove 계약 — 걸지 않은 목록 떼기는 아무것도 하지
        // 않는다).
        app.RemoveWindowCommands(*entry.generic);
        app.RemoveWindowCommands(*entry.assetEditor);
        ui::UiWindow* removing = entry.window;
        entry.window = nullptr;
        undoContent();
        windows_->Remove(*removing);
        return fail(attached.Error(), "the window commands");
    }

    // 자리를 미리 잡았다(실패하지 않는다).
    (void)entries_.TryPushBack(Move(made.Value()));
    Log::Info(LogEditorFramework, "The asset window for {Asset} is open", entry.title.View());
    return Result<void>::Success();
}

Result<void> ShellAssetWindows::MakeCommands(Entry& entry) noexcept {
    auto generic = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, generic_, bindings_);
    auto assetEditor =
        SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, assetEditor_, bindings_);
    if (!generic || !assetEditor) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 창 명령은 id로 창을 다시 찾는다(창이 닫히는 중이면 아무것도 하지 않는다).
    ShellAssetWindows* self = this;
    const AssetId id = entry.id;
    auto mapped = generic.Value()->Map(
        GenericUndoCommand,
        {.execute = Delegate<void()>::CreateLambda([self, id]() noexcept { self->Step(id, true); }),
         .canExecute = Delegate<bool()>::CreateLambda(
             [self, id]() noexcept { return self->CanStep(id, true); })});
    if (mapped) {
        mapped = generic.Value()->Map(
            GenericRedoCommand, {.execute = Delegate<void()>::CreateLambda(
                                     [self, id]() noexcept { self->Step(id, false); }),
                                 .canExecute = Delegate<bool()>::CreateLambda(
                                     [self, id]() noexcept { return self->CanStep(id, false); })});
    }

    if (mapped) {
        mapped = assetEditor.Value()->Map(
            AssetEditorSaveCommand,
            {.execute = Delegate<void()>::CreateLambda([self, id]() noexcept { self->Save(id); }),
             .canExecute = Delegate<bool()>::CreateLambda(
                 [self, id]() noexcept { return self->CanSave(id); })});
    }

    if (!mapped) {
        return mapped;
    }

    entry.generic = Move(generic.Value());
    entry.assetEditor = Move(assetEditor.Value());
    return Result<void>::Success();
}

Result<void> ShellAssetWindows::Close(AssetId id) noexcept {
    Entry* entry = FindEntry(id);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    entry->closing = true;
    return Result<void>::Success();
}

void ShellAssetWindows::Tick() noexcept {
    // 지난 프레임까지 빠진 창은 집합이 부쉈다 — 내용 코드 lease를 놓는다.
    retired_.Clear();
    for (UniquePtr<Entry>& entry : entries_) {
        if (entry->document != nullptr && !entry->closing) {
            SyncTitle(*entry);
        }
    }
}

ui::UiWindow* ShellAssetWindows::FindWindow(AssetId id) const noexcept {
    const Entry* entry = FindEntry(id);
    return entry != nullptr ? entry->window : nullptr;
}

ui::Element* ShellAssetWindows::FindContent(AssetId id) const noexcept {
    const Entry* entry = FindEntry(id);
    return entry != nullptr ? entry->content.element.Get() : nullptr;
}

AssetDocument* ShellAssetWindows::FindDocument(AssetId id) const noexcept {
    const Entry* entry = FindEntry(id);
    return entry != nullptr ? entry->document : nullptr;
}

StringView ShellAssetWindows::FindTitle(AssetId id) const noexcept {
    const Entry* entry = FindEntry(id);
    return entry != nullptr ? entry->title.View() : StringView();
}

bool ShellAssetWindows::ShouldCloseWindow(ui::UiWindow& window) noexcept {
    const Entry* entry = FindWindowEntry(window);
    return entry != nullptr && entry->closing;
}

Result<void> ShellAssetWindows::OnWindowClosing(ui::UiWindow& window, bool) noexcept {
    // 묻지 않는다(UE 에셋 편집기 — 패키지는 dirty로 남고 나가기 물음이 묻는다).
    if (Entry* entry = FindWindowEntry(window)) {
        ReleaseDocument(*entry);
    }

    return Result<void>::Success();
}

void ShellAssetWindows::OnWindowRemoved(ui::UiWindow& window) noexcept {
    for (usize at = 0; at < entries_.Size(); ++at) {
        Entry& entry = *entries_[at];
        if (entry.window != &window) {
            continue;
        }

        ReleaseDocument(entry);
        // 창(내용)은 이 알림 뒤에 부서진다 — lease는 다음 Tick에 놓는다.
        if (auto kept = retired_.TryPushBack(Move(entry.content.lease)); !kept) {
            Log::Warning(LogEditorFramework,
                         "The asset window content lease could not be kept until the window is "
                         "gone ({Error})",
                         ErrorCodeName(kept.Error()));
        }

        (void)entries_.TryRemoveAt(at);
        return;
    }
}

void ShellAssetWindows::OnDocumentClosing(AssetDocument& document) noexcept {
    // 패키지가 닫히거나 지워졌다: 내용을 놓고 다음 Step에 창을 닫는다(이 콜백 안에서는 편집 기반
    // 연산을 하지 않는다).
    for (UniquePtr<Entry>& entry : entries_) {
        if (entry->document != &document) {
            continue;
        }

        if (entry->content.release.IsBound()) {
            Delegate<void()> release = Move(entry->content.release);
            release.Execute();
        }

        entry->document = nullptr;
        entry->closing = true;
    }
}

void ShellAssetWindows::OnAssetDetailsReleasing() noexcept {
    // 내용을 만든 모듈이 내려간다: 내용을 놓고 문서를 닫고 창을 닫는다.
    for (UniquePtr<Entry>& entry : entries_) {
        ReleaseDocument(*entry);
        entry->closing = true;
    }
}

void ShellAssetWindows::ReleaseDocument(Entry& entry) noexcept {
    if (entry.content.release.IsBound()) {
        Delegate<void()> release = Move(entry.content.release);
        release.Execute();
    }

    AssetDocument* document = entry.document;
    entry.document = nullptr;
    if (document == nullptr) {
        return;
    }

    // 일반 창은 그래프 bracket을 열지 않으므로 취소 실패가 없다(MaterialEditor 5.6절). 닫기가
    // 실패하면 문서는 집합 쪽에 열린 채 남는다.
    if (auto closed = editing_.CloseDocument(*document); !closed) {
        Log::Error(LogEditorFramework,
                   "The asset document of a closed window could not be closed ({Error}); it stays "
                   "open",
                   ErrorCodeName(closed.Error()));
    }
}

ShellAssetWindows::Entry* ShellAssetWindows::FindEntry(AssetId id) const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->id == id && !entry->closing && entry->document != nullptr) {
            return entry.Get();
        }
    }

    return nullptr;
}

ShellAssetWindows::Entry*
ShellAssetWindows::FindWindowEntry(const ui::UiWindow& window) const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->window == &window) {
            return entry.Get();
        }
    }

    return nullptr;
}

Result<void> ShellAssetWindows::BuildTitle(const Entry& entry, String& out) const noexcept {
    const EditorPackageInfo* info = editing_.Assets().Packages().Find(entry.id);
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 색인 경로가 먼저다(이동·이름 바꾸기를 따라간다). 저장하지 않은 새 패키지는 색인에 없고 집합이
    // 첫 저장 경로를 쥔다(EditorLevelSession::LevelPath와 같다).
    EditorAssetSession& assets = editing_.Assets();
    StringView text = info->logicalPath.View();
    if (auto indexed = assets.Service().Index().FindById(entry.id); indexed) {
        text = indexed.Value()->path.View();
    }

    auto path = ParseLogicalPath(allocator_, text);
    if (!path) {
        return Result<void>::Failure(path.Error());
    }

    out.Clear();
    auto added = out.TryAppend(path.Value().Name());
    if (added && info->dirty) {
        added = out.TryAppend(AssetWindowDirtyMark);
    }

    return added;
}

void ShellAssetWindows::SyncTitle(Entry& entry) noexcept {
    String title(allocator_);
    if (auto built = BuildTitle(entry, title); !built) {
        return;
    }

    if (title.View() == entry.title.View()) {
        return;
    }

    if (auto set = windows_->SetTitle(*entry.window, Text::FromValue(title.View())); !set) {
        Log::Warning(LogEditorFramework, "The asset window title could not be set ({Error})",
                     ErrorCodeName(set.Error()));
    }

    // 실패해도 같은 상태를 다시 묻지 않게 기억한다(원인은 남겼다).
    entry.title = Move(title);
}

void ShellAssetWindows::Step(AssetId id, bool undo) noexcept {
    const Entry* entry = FindEntry(id);
    if (entry == nullptr) {
        return;
    }

    const CommandHeader header{.requestId = ++requestId_, .document = entry->document->Id()};
    EditCommands& commands = editing_.Commands();
    const CommandResult result = undo ? commands.Undo(header) : commands.Redo(header);
    if (result.status != CommandStatus::Success) {
        Log::Warning(LogEditorFramework, "The asset {Step} failed ({Error})",
                     StringView(undo ? "undo" : "redo"), ErrorCodeName(result.error));
    }
}

bool ShellAssetWindows::CanStep(AssetId id, bool undo) const noexcept {
    const Entry* entry = FindEntry(id);
    if (entry == nullptr) {
        return false;
    }

    TransactionHistory& history = entry->document->History();
    return undo ? history.CanUndo().allowed : history.CanRedo().allowed;
}

void ShellAssetWindows::Save(AssetId id) noexcept {
    if (FindEntry(id) == nullptr) {
        return;
    }

    AssetDiagnostic failure;
    if (auto saved = editing_.Save(id, &failure); !saved) {
        Log::Error(LogEditorFramework, "The asset {Id} could not be saved ({Error}, {Diagnostic})",
                   id, ErrorCodeName(saved.Error()), AssetDiagnosticName(failure.code));
        ShowError(AssetWindowFailureText(AssetWindowSaveFailedText, saved.Error(), failure));
    }
}

bool ShellAssetWindows::CanSave(AssetId id) const noexcept {
    const Entry* entry = FindEntry(id);
    return entry != nullptr && !entry->document->IsReadOnly();
}

void ShellAssetWindows::ShowError(const Text& message) noexcept {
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
                                            .title = AssetWindowErrorTitleText});
    }

    if (shown) {
        message_ = dialog.Value();
        shown = message_->Show(*anchor_, ui::MessageDialog::ResultCallback::CreateLambda(
                                             [](ui::AppReturnType) noexcept {}));
    }

    if (!shown) {
        Log::Warning(LogEditorFramework,
                     "The asset window error message could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

} // namespace rocks::editor

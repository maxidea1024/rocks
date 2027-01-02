#include "ShellAssetEditors.h"

#include "EditorWindowSize.h"
#include "ShellAssetEditing.h"
#include "ShellAssetReimport.h"
#include "ShellContentMargins.h"
#include "ShellMissingReferences.h"
#include "ShellProgress.h"
#include "ShellReadOnlyBadge.h"
#include "ShellSideDrawer.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <EditorFramework/Shell/ShellPanelIds.h>

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/AssetEditing/EditableContent.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockWindowController.h>
#include <ToolElements/Drawers/DrawerBar.h>
#include <ToolElements/Drawers/DrawerStyle.h>
#include <ToolElements/Drawers/SideDrawerArea.h>
#include <UiCore/Styles/ToolBarStyle.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

namespace {

// dirty 에셋 창 제목 끝 표지다(UE 에셋 편집기 탭 "*").
constexpr StringView AssetEditorDirtyMark = "*";
// 툴바와 내용의 toolBarEnd 사이다(UE AssetEditorToolkit.cpp GenerateToolbar의 MiscWidgets 여백).
constexpr float ToolBarEndGap = 4.0f;
constexpr TextLiteral AssetEditorErrorTitleText = Loc("AssetWindow.Error.Title", "Asset");
constexpr TextLiteral AssetEditorOpenFailedText =
    Loc("AssetWindow.Error.Open", "The asset could not be opened ({Error}, {Diagnostic}).");
constexpr TextLiteral AssetEditorSaveFailedText =
    Loc("AssetWindow.Error.Save", "The asset could not be saved ({Error}, {Diagnostic}).");

// 재임포트가 함께 고쳐 먼저 저장해야 하는 다른 에셋이 실패했다(MeshEditor 10장 MXD20).
constexpr TextLiteral AssetEditorSaveFirstFailedText =
    Loc("AssetWindow.Error.SaveFirst",
        "The asset could not be saved. {Other} must be saved first, but it could not be saved "
        "({Error}, {Diagnostic}).");

Text AssetEditorFailureText(const TextLiteral& pattern, ErrorCode error,
                            const AssetDiagnostic& diagnostic) noexcept {
    return Text::Format(pattern,
                        {{"Error", Text::FromValue(ErrorCodeName(error))},
                         {"Diagnostic", Text::FromValue(AssetDiagnosticName(diagnostic.code))}});
}

Result<UniquePtr<platform::Window>>
CreateAssetEditorWindow(Allocator& allocator, const platform::WindowDesc& desc) noexcept {
    return platform::Window::Create(allocator, desc);
}

} // namespace

ShellAssetEditors::ShellAssetEditors(Allocator& allocator, ShellAssetEditing& editing,
                                     ShellExtensions& extensions, MenuRegistry& menus,
                                     const PanelLabelFactory& makeLabel,
                                     const ui::CommandSet& generic,
                                     const ui::CommandSet& assetEditor,
                                     ui::BindingManager& bindings, SharedPtr<ui::TextShaper> shaper,
                                     ShellAssetBrowsing* browsing, bool hidden,
                                     const AssetEditorPreviewArgs& preview) noexcept
    : allocator_(allocator), editing_(editing), extensions_(extensions), menus_(menus),
      makeLabel_(makeLabel), generic_(generic), assetEditor_(assetEditor), bindings_(bindings),
      shaper_(Move(shaper)), browsing_(browsing), preview_(preview), layoutDirectory_(allocator),
      editorMenus_(allocator), entries_(allocator), retired_(allocator), replaced_(allocator),
      hidden_(hidden) {
}

ShellAssetEditors::~ShellAssetEditors() noexcept {
    Detach();
}

Result<void> ShellAssetEditors::Attach(ui::UiWindowSet& windows, ui::UiWindow& primary,
                                       const SharedPtr<ui::Element>& anchor,
                                       AssetKindRegistry& kinds,
                                       const Services& services) noexcept {
    if (windows_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    // 서랍 재료는 둘 다 있거나 둘 다 없다(하나만이면 서랍이 말없이 꺼진다 — 계약 위반).
    if (services.resources == nullptr ||
        (services.panels == nullptr) != (services.mainFrame == nullptr)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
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

    ShellAssetEditors* self = this;
    auto fallback = kinds.SetFallbackOpener(
        AssetOpener::CreateLambda([self](AssetId id) noexcept { return self->Open(id); }));
    if (!fallback) {
        editing_.Editing().RemoveListener(*this);
        windows.RemoveListener(*this);
        return Result<void>::Failure(fallback.Error());
    }

    fallback_ = Move(fallback.Value());
    kinds_ = &kinds;
    services_ = services;
    extensions_.SetAssetDetailsListener(this);
    extensions_.SetAssetEditorListener(this);
    windows_ = &windows;
    primary_ = &primary;
    anchor_ = anchor;
    listening_ = true;
    return Result<void>::Success();
}

void ShellAssetEditors::Detach() noexcept {
    if (windows_ != nullptr) {
        fallback_.Reset();
        kinds_ = nullptr;
        extensions_.SetAssetDetailsListener(nullptr);
        extensions_.SetAssetEditorListener(nullptr);
        // 남은 창을 집합에서 뺀다: 창 빠짐 알림이 내용·문서를 놓고 메뉴 막대를 창보다 먼저
        // 부순다(UiToolkit 33.21절 4 — 정상 닫기와 같은 길). 빼기가 미뤄지면(OS 끌기 콜백 중)
        // 여기서 놓고 창 명령이 이 객체를 부르지 않게 뗀다.
        while (!entries_.IsEmpty()) {
            const usize last = entries_.Size() - 1;
            Entry& entry = *entries_[last];
            ReleaseDocument(entry);
            RemoveWindowCommands(entry);
            DetachWindowServices(entry);
            if (entry.window != nullptr) {
                // 빼기가 미뤄져도 편집기 모듈의 탭을 독 창 제어가 쥐고 있지 않게 한다.
                if (services_.docks != nullptr) {
                    services_.docks->Detach(*entry.window);
                }

                windows_->Remove(*entry.window);
            }

            if (entries_.Size() > last) {
                (void)entries_.TryRemoveAt(last);
            }
        }

        if (listening_) {
            editing_.Editing().RemoveListener(*this);
            listening_ = false;
        }

        windows_->RemoveListener(*this);
        // 셸 끝이다(창은 이미 부서졌고 기능 모듈은 그 뒤에 내려간다) — lease를 바로 놓는다.
        retired_.Clear();
        replaced_.Clear();
        if (message_ && message_->IsOpen()) {
            (void)message_->Close();
        }

        message_.Reset();
        windows_ = nullptr;
        primary_ = nullptr;
        anchor_.Reset();
        services_ = {};
    }

    editorMenus_.Clear();
    menuOwner_.Reset();
}

Result<void> ShellAssetEditors::EnableLayoutFiles(StringView directory) noexcept {
    if (directory.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 편집기 배치 파일이 폴더 문자열을 가리키므로 한 번만 정한다.
    if (!layoutDirectory_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    return layoutDirectory_.TryAssign(directory);
}

Result<void> ShellAssetEditors::Open(AssetId id) noexcept {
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

Result<void> ShellAssetEditors::OpenNew(AssetId id) noexcept {
    // 실패 알림은 여는 쪽 몫이다(AssetOpener 계약).
    AssetDiagnostic failure;
    const auto fail = [this, id, &failure](ErrorCode error, StringView stage) noexcept {
        Log::Error(LogEditorFramework,
                   "The asset editor window for {Id} could not be opened at {Stage} ({Error}, "
                   "{Diagnostic})",
                   id, stage, ErrorCodeName(error), AssetDiagnosticName(failure.code));
        ShowError(AssetEditorFailureText(AssetEditorOpenFailedText, error, failure));
        return Result<void>::Failure(error);
    };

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

    // 편집기는 대표 객체의 정확한 타입으로 고른다(ME1b2 세부 1 — 색인에 없는 새 패키지도 같다).
    auto type = set.Registry().AcquireType(set.Access(), object.Value());
    if (!type) {
        undo();
        return fail(type.Error(), "the asset type");
    }

    auto made = UniquePtr<Entry>::TryMake(allocator_, allocator_, *this);
    if (!made) {
        undo();
        return fail(made.Error(), "the window entry");
    }

    Entry& entry = *made.Value();
    entry.id = id;
    entry.document = opened;
    const StringView registered = extensions_.AssetEditorName(type.Value().Id());
    if (!registered.IsEmpty()) {
        entry.editorType = type.Value().Id();
        // 표시 이름은 복제해 쥔다(창 메뉴 문맥이 가리킨다 — 등록이 먼저 빠져도 된다).
        if (const Text* display = extensions_.AssetEditorDisplayName(entry.editorType)) {
            entry.displayName = display->Clone();
        }
    } else if (!extensions_.HasAssetDetails()) {
        undo();
        return fail(ErrorCode::NotFound, "the details factory");
    }

    const StringView editorName = registered.IsEmpty() ? GenericAssetEditorName : registered;
    Result<void> named = entry.editorName.TryAssign(editorName);
    if (named) {
        named = NameEditorMenus(entry);
    }

    if (named) {
        named = EnsureEditorMenus(editorName, entry.editorType);
    }

    if (!named) {
        undo();
        return fail(named.Error(), "the editor menus");
    }

    if (auto content = MakeContent(entry, object.Value()); !content) {
        undo();
        return fail(content.Error(), "the editor content");
    }

    // 문서를 닫기 전에 내용을 놓는다(되돌림 경로 공통).
    const auto undoContent = [&entry, &undo]() noexcept {
        if (entry.content.release.IsBound()) {
            Delegate<void()> release = Move(entry.content.release);
            release.Execute();
        }

        RemoveToolBarEnd(entry);
        undo();
    };

    // 창을 더한 뒤 목록 넣기·창 빠짐의 lease 넘기기가 실패하지 않게 미리 자리를 잡는다.
    Result<void> built = entries_.TryReserve(entries_.Size() + 1);
    if (built) {
        built = retired_.TryReserve(retired_.Size() + entries_.Size() + 1);
    }

    if (built) {
        built = MakeCommands(entry);
    }

    if (built) {
        built = MakeMenuBar(entry);
    }

    if (built) {
        built = BuildTitle(entry, entry.title);
    }

    if (!built) {
        undoContent();
        return fail(built.Error(), "the commands and title");
    }

    auto frame = MakeWindowFrame(entry);
    if (!frame) {
        undoContent();
        return fail(frame.Error(), "the window frame");
    }

    platform::WindowDesc desc;
    desc.title = entry.title.View();
    // 크기를 정하지 않은 편집기와 등록이 없는 타입의 창은 모두 작업 영역의 65%다.
    desc.width = 0;
    desc.height = 0;
    if (entry.editorType != TypeId{}) {
        (void)extensions_.AssetEditorWindowSize(entry.editorType, desc.width, desc.height);
    }

    if (desc.width == 0) {
        const Vec2 size = EditorWindowSize(primary_->NativeWindow());
        desc.width = static_cast<uint32>(size.x);
        desc.height = static_cast<uint32>(size.y);
    }

    desc.visible = !hidden_;
    desc.icons = windows_->WindowIcons();
    // 주 창 위의 편집 창이다(owner — 작업 표시줄 단추 없음). 크기를 바꾸고 최소화·최대화한다.
    desc.owner = &primary_->NativeWindow();
    desc.centerOnOwner = true;
    desc.minimizable = true;
    desc.maximizable = true;
    desc.frame = platform::WindowFrame::Custom;
    const WindowMaker& maker = makeWindow_;
    auto window = maker.IsBound() ? maker.Execute(allocator_, desc)
                                  : CreateAssetEditorWindow(allocator_, desc);
    // 직접 그린 테두리를 지원하지 않는 플랫폼은 OS 테두리로 연다(주 창과 같다).
    if (!window && window.Error() == ErrorCode::Unsupported) {
        desc.frame = platform::WindowFrame::System;
        window = maker.IsBound() ? maker.Execute(allocator_, desc)
                                 : CreateAssetEditorWindow(allocator_, desc);
    }

    if (!window) {
        undoContent();
        return fail(window.Error(), "the OS window");
    }

    // 메뉴 막대는 창마다 자기 것이다(UiToolkit 33.21절 — 가속키는 그 창 Application에 붙는다).
    ShellMenuBar* bar = entry.menuBar.Get();
    const StringView mainMenu = entry.mainMenu.View();
    auto added =
        windows_->Add(Move(window.Value()), frame.Value(), Text::FromValue(entry.title.View()),
                      ui::UiWindowSet::MainMenuFactory::CreateLambda(
                          [bar, mainMenu](ui::Application& app, platform::Window&) noexcept {
                              return bar->Build(app, mainMenu);
                          }));
    if (!added) {
        undoContent();
        return fail(added.Error(), "the window set");
    }

    entry.window = added.Value();
    Result<void> attached = AddWindowCommands(entry, *entry.window);
    if (attached) {
        attached = AttachDocks(entry);
    }

    // 저장 배치는 공장의 기본 배치 위에 덮는다(ME1b3 세부 9 — 없거나 거부면 기본 배치가 남는다). 떠
    // 있던 창까지 되살리므로 독 창 제어에 붙인 뒤다(MeshEditor 12.3절 5).
    if (attached) {
        RestoreLayout(entry);
    }

    // 툴바 둘은 그 창 Application으로 짓는다(ME1b2b 세부 6).
    if (attached) {
        attached = BuildWindowBars(entry);
    }

    if (!attached) {
        // 아직 그리지 않은 창이라 바로 뺀다(집합 Remove 계약 — 걸지 않은 목록 떼기는 아무것도 하지
        // 않는다). 막대·툴바는 창보다 먼저 부순다(entry와 함께 — 아래 return).
        RemoveWindowCommands(entry);
        DetachWindowServices(entry);
        ui::UiWindow* removing = entry.window;
        entry.window = nullptr;
        undoContent();
        entry.menuBar.Reset();
        entry.toolBarRow.Reset();
        entry.statusToolBar.Reset();
        entry.drawers.Reset();
        windows_->Remove(*removing);
        return fail(attached.Error(), "the window commands and bars");
    }

    // 자리를 미리 잡았다(실패하지 않는다).
    (void)entries_.TryPushBack(Move(made.Value()));
    // 이름은 entry 복사본이다(공장 안에서 등록이 풀렸을 수 있다). 제목의 dirty 표지는 뺀다.
    StringView assetName = entry.title.View();
    if (assetName.EndsWith(AssetEditorDirtyMark)) {
        assetName =
            assetName.SliceBytes(0, assetName.ByteCount() - AssetEditorDirtyMark.ByteCount());
    }

    Log::Info(LogEditorFramework, "The asset editor '{Editor}' for {Asset} is open",
              entry.editorName.View(), assetName);
    return Result<void>::Success();
}

Result<void> ShellAssetEditors::MakeContent(Entry& entry, ObjectHandle object) noexcept {
    const AssetDetailsArgs details{.allocator = &allocator_,
                                   .document = entry.document,
                                   .commands = &editing_.Commands(),
                                   .object = object,
                                   .assets = &editing_.Assets(),
                                   .browsing = browsing_,
                                   .kinds = kinds_,
                                   .thumbnails = thumbnails_,
                                   .shaper = shaper_};
    if (entry.editorType == TypeId{}) {
        // 기본 공장이다(세부 3 — 창 명령 목록·독 영역 없음).
        auto made = extensions_.MakeAssetDetails(details);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        // 독 영역이 없는 창이라 내용 바탕을 여기서 칠한다(다른 편집기의 Details 탭과 같은 Panel).
        auto panel = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
        Result<void> filled =
            panel ? Result<void>::Success() : Result<void>::Failure(panel.Error());
        if (filled) {
            filled = panel.Value()->SetStyleBrush(ui::StyleBrush::Color(ui::ThemeSlot::Panel));
        }

        if (filled) {
            filled = panel.Value()->TryAddChild(made.Value().element);
        }

        if (!filled) {
            if (made.Value().release.IsBound()) {
                made.Value().release.Execute();
            }

            return filled;
        }

        entry.content = AssetEditorContent{.element = Move(panel.Value()),
                                           .release = Move(made.Value().release),
                                           .lease = Move(made.Value().lease)};
        return Result<void>::Success();
    }

    ShellAssetEditors* self = this;
    auto reimport = UniquePtr<ShellAssetReimport>::TryMake(
        allocator_, allocator_, editing_, entry.id, entry.editorType,
        ShellAssetReimport::ErrorPresenter::CreateLambda(
            [self](const ui::Element& from, const Text& title, const Text& message) noexcept {
                self->ShowErrorOn(from, title, message);
            }));
    if (!reimport) {
        return Result<void>::Failure(reimport.Error());
    }

    entry.reimport = Move(reimport.Value());
    auto made =
        extensions_.MakeAssetEditor(entry.editorType, {.details = details,
                                                       .graphs = editing_.Graphs(),
                                                       .graphCommands = editing_.GraphCommandsOf(),
                                                       .bindings = &bindings_,
                                                       .mainMenu = entry.mainMenu.View(),
                                                       .toolBar = entry.toolBar.View(),
                                                       .window = &entry,
                                                       .reimport = entry.reimport.Get(),
                                                       .assetEvents = assetEvents_,
                                                       .hostProfile = hostProfile_,
                                                       .appliedEdits = appliedEdits_,
                                                       .preview = preview_});
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    entry.content = Move(made.Value());
    entry.reimport->SetElement(entry.content.element);
    // 공장 안에서 청한 다시 만들기는 버린다(지금 값으로 막 만들었다).
    entry.rebuildRequested = false;
    return Result<void>::Success();
}

Result<void> ShellAssetEditors::MakeCommands(Entry& entry) noexcept {
    auto generic = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, generic_, bindings_);
    auto assetEditor =
        SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, assetEditor_, bindings_);
    if (!generic || !assetEditor) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 창 명령은 id로 창을 다시 찾는다(창이 닫히는 중이면 아무것도 하지 않는다).
    ShellAssetEditors* self = this;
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

    if (mapped) {
        mapped = assetEditor.Value()->Map(
            AssetEditorFindInAssetBrowserCommand,
            {.execute = Delegate<void()>::CreateLambda(
                 [self, id]() noexcept { self->FindInAssetBrowser(id); }),
             .canExecute = Delegate<bool()>::CreateLambda(
                 [self, id]() noexcept { return self->CanFindInAssetBrowser(id); })});
    }

    if (!mapped) {
        return mapped;
    }

    entry.generic = Move(generic.Value());
    entry.assetEditor = Move(assetEditor.Value());
    return MakeSharedCommands(entry);
}

Result<void> ShellAssetEditors::MakeMenuBar(Entry& entry) noexcept {
    auto bar = UniquePtr<ShellMenuBar>::TryMake(allocator_, allocator_, menus_, makeLabel_);
    if (!bar) {
        return Result<void>::Failure(bar.Error());
    }

    // 채우기 문맥: 창 명령 목록(Generic·AssetEditor·공장 목록)과 창 메뉴 문맥(세부 6).
    entry.menuContext = AssetEditorMenuContext{
        .asset = entry.id,
        .commands = entry.content.commands.Get(),
        .docks = entry.content.docks.Get(),
        .window = &entry,
        .displayName = entry.displayName.IsValid() ? &entry.displayName : nullptr};
    Result<void> ready = bar.Value()->AddCommands(*entry.generic);
    if (ready) {
        ready = bar.Value()->AddCommands(*entry.assetEditor);
    }

    if (ready && entry.shared) {
        ready = bar.Value()->AddCommands(*entry.shared);
    }

    if (ready && entry.content.commands) {
        ready = bar.Value()->AddCommands(*entry.content.commands);
    }

    // 내용 안 요소 목록은 채우기 문맥에만 단다(창 Application에는 달지 않는다 — ME1c2 세부 4).
    if (ready && entry.content.elementCommands) {
        ready = bar.Value()->AddCommands(*entry.content.elementCommands);
    }

    if (ready) {
        ready = bar.Value()->AddMenuContext(entry.menuContext);
    }

    if (!ready) {
        return ready;
    }

    entry.menuBar = Move(bar.Value());
    return Result<void>::Success();
}

Result<SharedPtr<ui::Element>> ShellAssetEditors::MakeWindowFrame(Entry& entry) noexcept {
    if (services_.resources == nullptr) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    }

    // 창 서랍은 재료(패널 등록부·MainFrame 셋)가 있을 때만이다(ME1b3a 세부 3·5).
    SharedPtr<ui::DrawerBar> drawerBar;
    UniquePtr<ShellDrawers> drawers;
    if (services_.panels != nullptr && services_.mainFrame != nullptr) {
        auto drawerStyle = MakeShellDrawerStyle(*services_.resources);
        if (!drawerStyle) {
            return Result<SharedPtr<ui::Element>>::Failure(drawerStyle.Error());
        }

        auto bar =
            SharedPtr<ui::DrawerBar>::TryMake(allocator_, allocator_, shaper_, drawerStyle.Value());
        if (!bar) {
            return Result<SharedPtr<ui::Element>>::Failure(bar.Error());
        }

        // 에셋 창 서랍은 찾아가기 대체를 걸지 않는다(주 창 몫 — 세부 2).
        auto made = UniquePtr<ShellDrawers>::TryMake(allocator_, allocator_, bar.Value(),
                                                     *services_.panels, nullptr, shaper_);
        if (!made) {
            return Result<SharedPtr<ui::Element>>::Failure(made.Error());
        }

        if (auto log = made.Value()->AddOutputLog(ShellOutputLogPanelId, services_.console); !log) {
            return Result<SharedPtr<ui::Element>>::Failure(log.Error());
        }

        drawerBar = Move(bar.Value());
        drawers = Move(made.Value());
    }

    // 상태 표시줄은 주 창과 같은 구성이다(세부 4).
    auto status =
        BuildShellStatusBar(allocator_, makeLabel_, *services_.resources, shaper_, drawerBar);
    if (!status) {
        return Result<SharedPtr<ui::Element>>::Failure(status.Error());
    }

    auto line = SharedPtr<ui::Overlay>::TryMake(allocator_, allocator_);
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto cell = SharedPtr<ui::Overlay>::TryMake(allocator_, allocator_);
    auto side = SharedPtr<ui::SideDrawerArea>::TryMake(allocator_, allocator_);
    if (!line || !stack || !cell || !side) {
        return Result<SharedPtr<ui::Element>>::Failure(!line    ? line.Error()
                                                       : !stack ? stack.Error()
                                                       : !cell  ? cell.Error()
                                                                : side.Error());
    }

    // 내용 칸은 내용 위에 서랍 층을 겹친다(서랍 아래 끝 = 상태 표시줄 위 끝 — 주 창 독 영역 칸과
    // 같다).
    auto placed = PlaceShellContent(allocator_, entry.content.element, side.Value());
    Result<void> added = placed
                             ? cell.Value()->TryAddSlot(placed.Value(), ShellDrawerCellContentLayer)
                             : Result<void>::Failure(placed.Error());

    if (added && drawerBar) {
        added = drawerBar->Attach(cell.Value(), ShellDrawerCellDrawerLayer);
    }

    // 위에서 아래로 툴바 줄·내용·상태 표시줄이다(세부 6 — UE 에셋 편집기 창).
    if (added) {
        entry.toolBarCell = line.Value();
        added = PlaceToolBarLine(entry);
    }

    if (added) {
        added = stack.Value()->TryAddSlot(line.Value(), ui::Auto);
    }

    if (added) {
        added = stack.Value()->TryAddSlot(cell.Value(), ui::Fill(1));
    }

    if (added) {
        added = stack.Value()->TryAddSlot(status.Value().root, ui::Auto);
    }

    if (!added) {
        return Result<SharedPtr<ui::Element>>::Failure(added.Error());
    }

    entry.status = Move(status.Value());
    entry.drawerBar = Move(drawerBar);
    entry.drawers = Move(drawers);
    entry.side = Move(side.Value());
    return Result<SharedPtr<ui::Element>>::Success(Move(stack.Value()));
}

Result<void> ShellAssetEditors::PlaceToolBarLine(Entry& entry) noexcept {
    auto host = SharedPtr<ui::Overlay>::TryMake(allocator_, allocator_);
    if (!host) {
        return Result<void>::Failure(host.Error());
    }

    // 내용의 toolBarEnd와, 읽기 전용 문서의 Read Only 표시는 툴바 줄 끝에 둔다(MeshEditor 20.5절,
    // ME1b4 세부 3 — 툴바 줄 묶음 수는 그대로다).
    ToolBarLine line;
    SharedPtr<ui::Element> placed(host.Value());
    const bool isReadOnly = entry.document != nullptr && entry.document->IsReadOnly();
    if (isReadOnly || entry.content.toolBarEnd) {
        auto made = MakeToolBarLine(entry, isReadOnly, host.Value());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        line = Move(made.Value());
        placed = SharedPtr<ui::Element>(line.row);
    }

    if (auto added = entry.toolBarCell->TryAddChild(placed); !added) {
        return added;
    }

    entry.toolBarLine = Move(placed);
    entry.toolBarHost = Move(host.Value());
    entry.toolBarEndCell = Move(line.endCell);
    entry.readOnlyBadge = Move(line.badge);
    return Result<void>::Success();
}

Result<ShellAssetEditors::ToolBarLine>
ShellAssetEditors::MakeToolBarLine(const Entry& entry, bool isReadOnly,
                                   const SharedPtr<ui::Overlay>& host) noexcept {
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    if (!row) {
        return Result<ToolBarLine>::Failure(row.Error());
    }

    ToolBarLine line;
    line.row = Move(row.Value());
    // 툴바 자리가 남은 너비를 채우고 나머지는 오른쪽 끝이다(UE AssetEditorToolkit.cpp
    // GenerateToolbar의 가로 상자 — 툴바, 더한 위젯, Read Only).
    Result<void> added = line.row->TryAddSlot(host, ui::Fill(1));
    if (added && entry.content.toolBarEnd) {
        // 툴바와 한 띠로 보이게 같은 바탕의 칸에 넣는다(UE도 더한 위젯을 툴바 바탕으로 감싼다).
        auto cell = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
        if (!cell) {
            return Result<ToolBarLine>::Failure(cell.Error());
        }

        line.endCell = Move(cell.Value());
        line.endCell->SetContentAlignment(ui::StackAlignment::Fill, ui::StackAlignment::Center);
        added = line.endCell->SetStyleBrush(ui::DefaultSlimToolBarStyle().background);
        if (added) {
            added = line.endCell->SetPadding({ToolBarEndGap, 0.0f, 0.0f, 0.0f});
        }

        if (added) {
            added = line.endCell->TryAddChild(entry.content.toolBarEnd);
        }

        if (added) {
            added = line.row->TryAddSlot(line.endCell, ui::Auto);
        }
    }

    if (added && isReadOnly) {
        auto badge =
            BuildReadOnlyBadge(allocator_, makeLabel_, shaper_, ReadOnlyReasonOf(entry.id));
        if (!badge) {
            return Result<ToolBarLine>::Failure(badge.Error());
        }

        line.badge = Move(badge.Value());
        added = line.row->TryAddSlot(line.badge, ui::Auto);
    }

    if (!added) {
        return Result<ToolBarLine>::Failure(added.Error());
    }

    return Result<ToolBarLine>::Success(Move(line));
}

void ShellAssetEditors::RemoveToolBarEnd(Entry& entry) noexcept {
    if (entry.toolBarEndCell && entry.content.toolBarEnd) {
        (void)entry.toolBarEndCell->RemoveChild(*entry.content.toolBarEnd);
    }
}

bool ShellAssetEditors::IsReadOnly(AssetId id) const noexcept {
    const Entry* entry = FindEntry(id);
    return entry != nullptr && entry->document != nullptr && entry->document->IsReadOnly();
}

ui::Element* ShellAssetEditors::FindReadOnlyBadge(AssetId id) const noexcept {
    const Entry* entry = FindEntry(id);
    return entry != nullptr ? entry->readOnlyBadge.Get() : nullptr;
}

Optional<ReadOnlyBadgeReason> ShellAssetEditors::FindReadOnlyReason(AssetId id) const noexcept {
    if (!IsReadOnly(id)) {
        return {};
    }

    return ReadOnlyReasonOf(id);
}

ReadOnlyBadgeReason ShellAssetEditors::ReadOnlyReasonOf(AssetId id) const noexcept {
    // 쓸 수 없는 콘텐츠의 마운트면 Content, 그 밖(패키지 판정)이면 Package다.
    const EditorPackageSet& packages = editing_.Assets().Packages();
    const EditorPackageInfo* info = packages.Find(id);
    return info != nullptr && !IsEditableContentMount(packages.Layout(), info->mount)
               ? ReadOnlyBadgeReason::Content
               : ReadOnlyBadgeReason::Package;
}

Result<void> ShellAssetEditors::BuildToolBar(Entry& entry) noexcept {
    // 툴바 줄은 글도 보인다(UE 에셋 편집기 툴바).
    auto row = UniquePtr<ShellMenuToolBar>::TryMake(allocator_, allocator_, menus_, shaper_, true);
    if (!row) {
        return Result<void>::Failure(row.Error());
    }

    // 툴바 채우기 문맥은 메뉴 막대와 같다(창 명령 목록과 창 메뉴 문맥 — 세부 3).
    ShellMenuToolBar& toolBar = *row.Value();
    Result<void> ready = toolBar.AddCommands(*entry.generic);
    if (ready) {
        ready = toolBar.AddCommands(*entry.assetEditor);
    }

    if (ready && entry.content.commands) {
        ready = toolBar.AddCommands(*entry.content.commands);
    }

    if (ready && entry.content.elementCommands) {
        ready = toolBar.AddCommands(*entry.content.elementCommands);
    }

    if (ready) {
        ready = toolBar.AddMenuContext(entry.menuContext);
    }

    if (ready) {
        ready = toolBar.Build(entry.window->App(), entry.toolBar.View(), entry.toolBarHost);
    }

    if (ready) {
        entry.toolBarRow = Move(row.Value());
    }

    return ready;
}

Result<void> ShellAssetEditors::BuildWindowBars(Entry& entry) noexcept {
    // 상태 표시줄 도구 막대는 아이콘만이다(주 창과 같다).
    auto status =
        UniquePtr<ShellMenuToolBar>::TryMake(allocator_, allocator_, menus_, shaper_, false);
    if (!status) {
        return Result<void>::Failure(status.Error());
    }

    ui::Application& app = entry.window->App();
    Result<void> ready = BuildToolBar(entry);
    if (ready) {
        ready = status.Value()->SetStyleName(ui::StatusBarToolBarStyleName);
    }

    if (ready) {
        ready = status.Value()->Build(app, ShellStatusBarToolBarName, entry.status.toolBar);
    }

    if (!ready) {
        return ready;
    }

    entry.statusToolBar = Move(status.Value());
    // 진행 요약은 모든 창 영역에 옮긴다(ME1b2b 세부 5).
    if (services_.progress != nullptr) {
        if (auto added = services_.progress->AddStatusBar(*entry.status.progress); !added) {
            return added;
        }

        entry.progressAdded = true;
    }

    // 창 서랍 명령(Ctrl+Space·Alt+~ — 그 창 서랍)과 확장 서랍 자리다(ME1b3a 세부 3).
    if (entry.drawers) {
        if (auto commands = entry.drawers->AttachCommands(app, *services_.mainFrame, bindings_);
            !commands) {
            return commands;
        }

        if (auto attached = extensions_.AttachDrawerHost(*entry.drawers); !attached) {
            return attached;
        }

        entry.drawerHostAttached = true;
    }

    if (services_.side != nullptr) {
        Entry* titled = &entry;
        return services_.side->AddWindow(
            {.app = &app,
             .area = entry.side,
             .scope = {},
             .reveal = {},
             .title = Delegate<Text()>::CreateLambda(
                 [titled]() noexcept { return Text::FromValue(titled->title.View()); })});
    }

    return Result<void>::Success();
}

void ShellAssetEditors::DetachWindowServices(Entry& entry) noexcept {
    if (entry.progressAdded && services_.progress != nullptr) {
        services_.progress->RemoveStatusBar(*entry.status.progress);
    }

    entry.progressAdded = false;
    // 옆 칸에 열린 패널은 주 창으로 간다.
    if (services_.side != nullptr && entry.side) {
        services_.side->RemoveWindow(*entry.side);
    }

    // 확장 서랍(모듈 코드 내용)을 이 창 자리에서 뗀다 — 서랍·창 명령은 entry와 함께 놓인다.
    if (entry.drawerHostAttached) {
        extensions_.DetachDrawerHost(*entry.drawers);
    }

    entry.drawerHostAttached = false;
}

Result<void> ShellAssetEditors::Close(AssetId id) noexcept {
    Entry* entry = FindEntry(id);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    entry->closing = true;
    return Result<void>::Success();
}

void ShellAssetEditors::Tick() noexcept {
    // 지난 프레임까지 빠진 창은 집합이 부쉈다 — 내용 코드 lease를 놓는다.
    retired_.Clear();
    replaced_.Clear();
    // 제목의 dirty를 읽기 전에 되돌린 재임포트의 출력이 쓰이는지를 맞춘다. 실패하면 모두 dirty다.
    (void)editing_.Assets().Packages().SyncReferences();
    // 다시 만드는 동안 치던 값이 확정되며 다른 창이 열릴 수 있어 자리 index로 걷는다.
    for (usize at = 0; at < entries_.Size(); ++at) {
        Entry& entry = *entries_[at];
        if (entry.rebuildRequested && entry.document != nullptr && !entry.closing) {
            RebuildContent(entry);
        }

        if (entry.document != nullptr && !entry.closing) {
            SyncTitle(entry);
        }
    }

    DropOrphanEditorMenus();
}

ui::UiWindow* ShellAssetEditors::FindWindow(AssetId id) const noexcept {
    const Entry* entry = FindEntry(id);
    return entry != nullptr ? entry->window : nullptr;
}

ui::Element* ShellAssetEditors::FindContent(AssetId id) const noexcept {
    const Entry* entry = FindEntry(id);
    return entry != nullptr ? entry->content.element.Get() : nullptr;
}

AssetDocument* ShellAssetEditors::FindDocument(AssetId id) const noexcept {
    const Entry* entry = FindEntry(id);
    return entry != nullptr ? entry->document : nullptr;
}

StringView ShellAssetEditors::FindTitle(AssetId id) const noexcept {
    const Entry* entry = FindEntry(id);
    return entry != nullptr ? entry->title.View() : StringView();
}

StringView ShellAssetEditors::FindEditorName(AssetId id) const noexcept {
    const Entry* entry = FindEntry(id);
    return entry != nullptr ? entry->editorName.View() : StringView();
}

StringView ShellAssetEditors::FindMainMenu(AssetId id) const noexcept {
    const Entry* entry = FindEntry(id);
    return entry != nullptr ? entry->mainMenu.View() : StringView();
}

ShellMenuBar* ShellAssetEditors::FindMenuBar(AssetId id) const noexcept {
    const Entry* entry = FindEntry(id);
    return entry != nullptr ? entry->menuBar.Get() : nullptr;
}

ShellMenuToolBar* ShellAssetEditors::FindToolBar(AssetId id) const noexcept {
    const Entry* entry = FindEntry(id);
    return entry != nullptr ? entry->toolBarRow.Get() : nullptr;
}

const ShellStatusBar* ShellAssetEditors::FindStatusBar(AssetId id) const noexcept {
    const Entry* entry = FindEntry(id);
    return entry != nullptr ? &entry->status : nullptr;
}

ShellMenuToolBar* ShellAssetEditors::FindStatusToolBar(AssetId id) const noexcept {
    const Entry* entry = FindEntry(id);
    return entry != nullptr ? entry->statusToolBar.Get() : nullptr;
}

ShellDrawers* ShellAssetEditors::FindDrawers(AssetId id) const noexcept {
    const Entry* entry = FindEntry(id);
    return entry != nullptr ? entry->drawers.Get() : nullptr;
}

bool ShellAssetEditors::ShouldCloseWindow(ui::UiWindow& window) noexcept {
    const Entry* entry = FindWindowEntry(window);
    return entry != nullptr && entry->closing;
}

Result<void> ShellAssetEditors::OnWindowClosing(ui::UiWindow& window,
                                                bool closeRequested) noexcept {
    Entry* entry = FindWindowEntry(window);
    if (entry == nullptr) {
        return Result<void>::Success();
    }

    // 저장은 묻지 않는다(UE 에셋 편집기 — 패키지는 dirty로 남고 나가기 물음이 묻는다). 적용하지
    // 않은 값만 묻는다(Strata 33.15절 2). 이미 닫기로 한 창과 셸 끝은 묻지 않는다.
    if (closeRequested && CommitAndCheckUnapplied(*entry)) {
        // 앱 전체 끝내기(WM_QUIT·Mac Quit)는 모든 창에 닫기를 요청한다. 여기서 이 창만 물으면 주
        // 창의 끝내기가 "이미 묻는 중"으로 버려지므로 주 창 guard의 사슬에 맡긴다(33.15절 2).
        if (primary_ != nullptr && primary_->NativeWindow().IsCloseRequested()) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        if (IsPrompting()) {
            Log::Info(LogEditorFramework,
                      "A close question is already open; the window close request is ignored");
            return Result<void>::Failure(ErrorCode::Busy);
        }

        // 바로 참을 답했으면(물을 것이 없어짐) closing이 켜져 있다 — 이번에 닫는다.
        if (!AskClose(*entry) || !entry->closing) {
            return Result<void>::Failure(ErrorCode::Busy);
        }
    }

    ReleaseDocument(*entry);
    return Result<void>::Success();
}

void ShellAssetEditors::CommitFocus(Entry& entry) noexcept {
    // 치던 칸은 창 밖에 띄운 탭에 있을 수도 있다.
    ui::UiWindow* window = entry.window;
    for (usize index = 0; window != nullptr; ++index) {
        if (auto cleared = window->App().SetFocus(0, SharedPtr<ui::Element>{}); !cleared) {
            Log::Warning(LogEditorFramework,
                         "The focused field could not be committed before its content goes away "
                         "({Error})",
                         ErrorCodeName(cleared.Error()));
        }

        window = FloatingWindow(entry, index);
    }
}

bool ShellAssetEditors::CommitAndCheckUnapplied(Entry& entry) noexcept {
    if (entry.closing || entry.document == nullptr || entry.window == nullptr ||
        !entry.content.hasUnapplied.IsBound()) {
        return false;
    }

    CommitFocus(entry);

    // 확정이 이 창의 문서를 닫게 했을 수 있다.
    return entry.content.hasUnapplied.IsBound() && entry.content.hasUnapplied.Execute();
}

bool ShellAssetEditors::HasUnapplied() noexcept {
    bool found = false;
    // 하나를 찾아도 나머지 창의 치던 칸을 마저 확정한다.
    for (UniquePtr<Entry>& entry : entries_) {
        found = CommitAndCheckUnapplied(*entry) || found;
    }

    return found;
}

void ShellAssetEditors::ConfirmClose(Continuation&& next) noexcept {
    if (IsPrompting()) {
        Log::Info(LogEditorFramework, "A close question is already open; the request is ignored");
        return;
    }

    ++chain_;
    chainOpen_ = true;
    chainNext_ = Move(next);
    AskNextInChain();
}

bool ShellAssetEditors::AskClose(Entry& entry) noexcept {
    const uint64 ticket = ++askTicket_;
    asking_ = &entry;
    ShellAssetEditors* self = this;
    auto asked = entry.content.confirmClose.Execute(AssetEditorCloseReply::CreateLambda(
        [self, ticket](bool close) noexcept { self->AnswerClose(ticket, close); }));
    if (asked) {
        return true;
    }

    Log::Warning(LogEditorFramework,
                 "The asset window could not ask about its unapplied changes ({Error}); it stays "
                 "open",
                 ErrorCodeName(asked.Error()));
    if (askTicket_ == ticket) {
        asking_ = nullptr;
    }

    return false;
}

void ShellAssetEditors::AnswerClose(uint64 ticket, bool close) noexcept {
    // 창이 다른 까닭으로 닫힌 뒤나 두 번째로 온 답은 버린다.
    if (asking_ == nullptr || ticket != askTicket_) {
        return;
    }

    Entry* entry = asking_;
    asking_ = nullptr;
    if (!chainOpen_) {
        entry->closing = entry->closing || close;
        return;
    }

    if (close) {
        AskNextInChain();
    } else {
        StopChain();
    }
}

void ShellAssetEditors::AskNextInChain() noexcept {
    for (usize at = 0; at < entries_.Size(); ++at) {
        Entry& entry = *entries_[at];
        if (entry.askedChain == chain_ || !CommitAndCheckUnapplied(entry)) {
            continue;
        }

        entry.askedChain = chain_;
        if (!hidden_) {
            entry.window->NativeWindow().ShowAndActivate();
        }

        if (!AskClose(entry)) {
            StopChain();
        }

        // 나머지는 답이 온 뒤에 묻는다(AnswerClose).
        return;
    }

    chainOpen_ = false;
    Continuation next = Move(chainNext_);
    next.ExecuteIfBound();
}

void ShellAssetEditors::StopChain() noexcept {
    Log::Info(LogEditorFramework, "Closing was canceled by an asset window");
    chainOpen_ = false;
    chainNext_ = {};
}

void ShellAssetEditors::OnWindowRemoved(ui::UiWindow& window) noexcept {
    for (usize at = 0; at < entries_.Size(); ++at) {
        Entry& entry = *entries_[at];
        if (entry.window != &window) {
            continue;
        }

        ReleaseDocument(entry);
        DetachWindowServices(entry);
        // 창(내용)은 이 알림 뒤에 부서진다 — lease는 다음 Tick에 놓는다. 메뉴 막대·툴바·명령
        // 목록은 entry와 함께 지금 부서진다(lease는 아직 쥐고 있다).
        if (auto kept = retired_.TryPushBack(Move(entry.content.lease)); !kept) {
            Log::Warning(LogEditorFramework,
                         "The asset editor content lease could not be kept until the window is "
                         "gone ({Error})",
                         ErrorCodeName(kept.Error()));
        }

        (void)entries_.TryRemoveAt(at);
        return;
    }
}

void ShellAssetEditors::OnDocumentClosing(AssetDocument& document) noexcept {
    // 패키지가 닫히거나 지워졌다: 내용을 놓고 다음 Step에 창을 닫는다(이 콜백 안에서는 편집 기반
    // 연산을 하지 않는다).
    for (UniquePtr<Entry>& entry : entries_) {
        if (entry->document != &document) {
            continue;
        }

        ReleaseContent(*entry);
        entry->document = nullptr;
        entry->closing = true;
    }
}

void ShellAssetEditors::OnAssetDetailsReleasing() noexcept {
    // 기본 공장 내용을 만든 모듈이 내려간다: 그 창들의 내용을 놓고 문서를 닫고 창을 닫는다.
    for (UniquePtr<Entry>& entry : entries_) {
        if (entry->editorType == TypeId{}) {
            ReleaseDocument(*entry);
            entry->closing = true;
        }
    }
}

void ShellAssetEditors::OnAssetEditorReleasing(Span<const TypeId> types) noexcept {
    // 편집기 등록이 빠진다(세부 2): 그 편집기 창들의 내용을 놓고 문서를 닫고 창을 닫는다. 메뉴는
    // 창이 다 빠진 뒤 Tick이 놓는다(열린 막대가 사라진 메뉴로 다시 짓지 않게).
    for (UniquePtr<Entry>& entry : entries_) {
        for (const TypeId type : types) {
            if (entry->editorType == type) {
                ReleaseDocument(*entry);
                entry->closing = true;
                break;
            }
        }
    }

    // 저장을 마친 배치 파일은 놓는다 — 같은 이름으로 다시 등록하면 그 판으로 새로 만든다(옛 창이
    // 닫히는 중이라 메뉴 기록이 남아 있어도). 이름은 types의 어느 타입으로 찾아도 같다.
    const StringView name = types.IsEmpty() ? StringView() : extensions_.AssetEditorName(types[0]);
    for (UniquePtr<EditorMenus>& menus : editorMenus_) {
        if (menus->name.View() == name) {
            menus->layouts.Clear();
        }
    }
}

void ShellAssetEditors::ReleaseContent(Entry& entry) noexcept {
    // 답을 기다리던 창이 없어진다: 늦은 답을 버리고 끝내기 사슬을 멈춘다(Strata 33.15절 3).
    if (asking_ == &entry) {
        asking_ = nullptr;
        if (chainOpen_) {
            StopChain();
        }
    }

    entry.content.hasUnapplied = {};
    entry.content.confirmClose = {};
    entry.content.confirmSave = {};
    entry.content.saveEnded = {};
    entry.content.companions = {};
    entry.oldSaves = saveTicket_;
    if (askingSave_ == &entry) {
        askingSave_ = nullptr;
    }

    // 배치는 내용을 놓기 전에 한 번 저장한다(창 닫기·패키지 닫기·편집기 등록 놓기·셸 끝).
    SaveLayout(entry);
    if (entry.content.release.IsBound()) {
        Delegate<void()> release = Move(entry.content.release);
        release.Execute();
    }

    RemoveToolBarEnd(entry);
    if (entry.reimport) {
        entry.reimport->Release();
    }

    // 놓은 내용의 독 영역은 메뉴·툴바 문맥에서 뺀다(Window 탭 묶음·모듈 동적 묶음이 놓인 내용의 탭
    // 생성기를 부르지 않게).
    entry.menuContext.docks = nullptr;
    // 놓은 내용의 명령은 단축키로 닿지 않게 창에서 뗀다(메뉴 문맥은 창이 닫힐 때까지 남는다 —
    // AssetEditorContent 계약).
    if (entry.window != nullptr && entry.content.commands) {
        entry.window->App().RemoveWindowCommands(*entry.content.commands);
    }

    // 놓은 내용의 탭이 다른 창에 남지 않게 한다(MeshEditor 12.3절 2). 탭을 닫으며 초점을 잃는 칸이
    // 닫히는 문서를 고치지 않게 내용을 놓은 뒤에 한다.
    CloseFloatingWindows(entry);
}

Result<void> ShellAssetEditors::AddWindowCommands(const Entry& entry,
                                                  ui::UiWindow& window) noexcept {
    ui::Application& app = window.App();
    Result<void> added = app.AddWindowCommands(entry.generic);
    if (added) {
        added = app.AddWindowCommands(entry.assetEditor);
    }

    if (added && entry.shared) {
        added = app.AddWindowCommands(entry.shared);
    }

    if (added && entry.content.commands) {
        added = app.AddWindowCommands(entry.content.commands);
    }

    return added;
}

void ShellAssetEditors::RemoveCommands(const Entry& entry, ui::UiWindow& window) noexcept {
    ui::Application& app = window.App();
    if (entry.generic) {
        app.RemoveWindowCommands(*entry.generic);
    }

    if (entry.assetEditor) {
        app.RemoveWindowCommands(*entry.assetEditor);
    }

    if (entry.shared) {
        app.RemoveWindowCommands(*entry.shared);
    }

    if (entry.content.commands) {
        app.RemoveWindowCommands(*entry.content.commands);
    }
}

Result<void> ShellAssetEditors::AttachDocks(Entry& entry) noexcept {
    if (services_.docks == nullptr || !entry.content.docks) {
        return Result<void>::Success();
    }

    // 띄우면 등록이 그 창으로 옮겨 가므로 Window 메뉴의 순서를 먼저 적는다(12.3절 4).
    if (auto remembered = RememberTabs(entry); !remembered) {
        return remembered;
    }

    // 띄운 창에서도 실행 취소·저장과 편집기 단축키가 이 에셋에 듣는다(MeshEditor 12.3절 3).
    ShellAssetEditors* self = this;
    const AssetId id = entry.id;
    return services_.docks->Attach(*entry.window, entry.content.docks,
                                   ui::DockWindowController::WindowOpened::CreateLambda(
                                       [self, id](ui::UiWindow& window) noexcept {
                                           const Entry* opened = self->FindEntry(id);
                                           return opened != nullptr
                                                      ? self->AddWindowCommands(*opened, window)
                                                      : Result<void>::Failure(ErrorCode::NotReady);
                                       }));
}

ui::UiWindow* ShellAssetEditors::FloatingWindow(const Entry& entry, usize index) const noexcept {
    return services_.docks != nullptr && entry.window != nullptr
               ? services_.docks->FloatingWindow(*entry.window, index)
               : nullptr;
}

void ShellAssetEditors::CloseFloatingWindows(Entry& entry) noexcept {
    if (services_.docks == nullptr || entry.window == nullptr) {
        return;
    }

    for (usize index = 0; ui::UiWindow* window = FloatingWindow(entry, index); ++index) {
        RemoveCommands(entry, *window);
    }

    services_.docks->CloseFloatingWindows(*entry.window);
}

void ShellAssetEditors::ReleaseDocument(Entry& entry) noexcept {
    ReleaseContent(entry);
    AssetDocument* document = entry.document;
    entry.document = nullptr;
    if (document == nullptr) {
        return;
    }

    // 닫기 경로가 그래프 bracket을 먼저 취소한다(ShellAssetEditing::CloseDocument — MaterialEditor
    // 5.6절). 닫기가 실패하면 문서는 집합 쪽에 열린 채 남는다.
    if (auto closed = editing_.CloseDocument(*document); !closed) {
        Log::Error(LogEditorFramework,
                   "The asset document of a closed window could not be closed ({Error}); it stays "
                   "open",
                   ErrorCodeName(closed.Error()));
    }
}

void ShellAssetEditors::RemoveWindowCommands(Entry& entry) noexcept {
    if (entry.window != nullptr) {
        RemoveCommands(entry, *entry.window);
    }
}

ShellAssetEditors::Entry* ShellAssetEditors::FindEntry(AssetId id) const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->id == id && !entry->closing && entry->document != nullptr) {
            return entry.Get();
        }
    }

    return nullptr;
}

ShellAssetEditors::Entry*
ShellAssetEditors::FindWindowEntry(const ui::UiWindow& window) const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->window == &window) {
            return entry.Get();
        }
    }

    return nullptr;
}

Result<void> ShellAssetEditors::AssetName(AssetId id, String& out) const noexcept {
    const EditorPackageInfo* info = editing_.Assets().Packages().Find(id);
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 색인 경로가 먼저다(이동·이름 바꾸기를 따라간다). 저장하지 않은 새 패키지는 색인에 없고 집합이
    // 첫 저장 경로를 쥔다(EditorLevelSession::LevelPath와 같다).
    EditorAssetSession& assets = editing_.Assets();
    StringView text = info->logicalPath.View();
    if (auto indexed = assets.Service().Index().FindById(id); indexed) {
        text = indexed.Value()->path.View();
    }

    auto path = ParseLogicalPath(allocator_, text);
    return path ? out.TryAssign(path.Value().Name()) : Result<void>::Failure(path.Error());
}

Result<void> ShellAssetEditors::BuildTitle(const Entry& entry, String& out) const noexcept {
    const EditorPackageInfo* info = editing_.Assets().Packages().Find(entry.id);
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 딸린 패키지만 고쳤어도 이 창의 Save가 저장할 것이 있다.
    Array<AssetId> companions(allocator_);
    if (!info->dirty) {
        if (auto listed = PendingCompanions(entry, companions); !listed) {
            return listed;
        }
    }

    auto added = AssetName(entry.id, out);
    if (added && (info->dirty || !companions.IsEmpty())) {
        added = out.TryAppend(AssetEditorDirtyMark);
    }

    return added;
}

void ShellAssetEditors::SyncTitle(Entry& entry) noexcept {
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

void ShellAssetEditors::Step(AssetId id, bool undo) noexcept {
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

bool ShellAssetEditors::CanStep(AssetId id, bool undo) const noexcept {
    const Entry* entry = FindEntry(id);
    if (entry == nullptr) {
        return false;
    }

    TransactionHistory& history = entry->document->History();
    return undo ? history.CanUndo().allowed : history.CanRedo().allowed;
}

void ShellAssetEditors::Save(AssetId id) noexcept {
    Entry* entry = FindEntry(id);
    if (entry == nullptr) {
        return;
    }

    if (!entry->content.confirmSave.IsBound()) {
        (void)SaveNow(id);
        return;
    }

    if (IsPrompting() || askingSave_ != nullptr) {
        Log::Info(LogEditorFramework, "A question is already open; the save request is ignored");
        return;
    }

    const uint64 ticket = ++saveTicket_;
    askingSave_ = entry;
    ShellAssetEditors* self = this;
    auto asked = entry->content.confirmSave.Execute(AssetEditorCloseReply::CreateLambda(
        [self, ticket](bool save) noexcept { self->AnswerSave(ticket, save); }));
    if (asked) {
        return;
    }

    if (askingSave_ == entry && saveTicket_ == ticket) {
        askingSave_ = nullptr;
    }

    Log::Error(LogEditorFramework,
               "The asset {Id} is not saved because its editor could not ask first ({Error})", id,
               ErrorCodeName(asked.Error()));
    ShowError(AssetEditorFailureText(AssetEditorSaveFailedText, asked.Error(), {}));
}

void ShellAssetEditors::AnswerSave(uint64 ticket, bool save) noexcept {
    // 창이 닫힌 뒤나 두 번째로 온 답은 버린다.
    if (askingSave_ == nullptr || ticket != saveTicket_) {
        return;
    }

    const AssetId id = askingSave_->id;
    askingSave_ = nullptr;
    if (!save) {
        return;
    }

    if (const SaveResult result = SaveNow(id, {}, {}, ticket); result != SaveResult::Asked) {
        EndSave(id, ticket, result == SaveResult::Saved);
    }
}

void ShellAssetEditors::EndSave(AssetId id, uint64 ticket, bool saved) noexcept {
    const Entry* entry = ticket == 0 ? nullptr : FindEntry(id);
    if (entry != nullptr && ticket > entry->oldSaves) {
        entry->content.saveEnded.ExecuteIfBound(saved);
    }
}

Result<void> ShellAssetEditors::PendingCompanions(const Entry& entry,
                                                  Array<AssetId>& out) const noexcept {
    out.Clear();
    if (!entry.content.companions.IsBound()) {
        return Result<void>::Success();
    }

    Array<AssetId> all(allocator_);
    if (auto listed = entry.content.companions.Execute(all); !listed) {
        return listed;
    }

    const EditorPackageSet& set = editing_.Assets().Packages();
    for (const AssetId id : all) {
        const EditorPackageInfo* info = id == entry.id ? nullptr : set.Find(id);
        if (info == nullptr || !info->dirty || info->readOnly || info->writeProtected) {
            continue;
        }

        bool known = false;
        for (const AssetId each : out) {
            known = known || each == id;
        }

        if (known) {
            continue;
        }

        if (auto pushed = out.TryPushBack(id); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

ShellAssetEditors::SaveResult ShellAssetEditors::AskMissing(const SharedPtr<ui::Element>& from,
                                                            AssetId id, AssetId next,
                                                            const AssetDiagnostic& failure,
                                                            uint64 ticket) noexcept {
    if (!from || missing_ == nullptr || !missing_->IsRefusal(failure)) {
        return SaveResult::Failed;
    }

    ShellAssetEditors* self = this;
    const bool isCompanion = !(next == id);
    auto saveAgain = ShellMissingReferences::SaveCallback::TryCreateLambda(
        allocator_, [self, next, isCompanion, ticket, asker = WeakPtr<ui::Element>(from)](
                        const MissingReferencesAnswer& answer) noexcept {
            // 묻는 동안 물은 창이 닫혔으면 그 에셋의 창을 쓴다.
            const SharedPtr<ui::Element> window = asker.Lock();
            SaveResult result = SaveResult::Failed;
            for (const AssetId asset : answer.assets) {
                const bool isNext = asset == next;
                const SaveResult saved =
                    self->SaveNow(asset, answer.drops, window, isNext ? ticket : 0);
                result = isNext ? saved : result;
            }

            if (isCompanion && answer.isComplete) {
                result = self->SaveNow(next, answer.drops, window, ticket);
            }

            if (result != SaveResult::Asked) {
                self->EndSave(next, ticket, result == SaveResult::Saved);
            }
        });
    if (!saveAgain) {
        return SaveResult::Failed;
    }

    auto asked =
        missing_->Ask(*from, Span<const AssetId>(&id, 1), Move(saveAgain.Value()),
                      ShellMissingReferences::CancelCallback::CreateLambda(
                          [self, next, ticket]() noexcept { self->EndSave(next, ticket, false); }));
    // 이미 이 에셋을 묻는 중이면 그 물음이 답을 받는다. 다른 에셋을 묻는 중이면 오류로 보인다.
    if (asked) {
        return SaveResult::Asked;
    }

    return asked.Error() == ErrorCode::AlreadyExists && missing_->FindAsset(id) != nullptr
               ? SaveResult::Joined
               : SaveResult::Failed;
}

ShellAssetEditors::SaveResult
ShellAssetEditors::SaveNow(AssetId id, Span<const EditorApprovedDrop> approvedDrops,
                           const SharedPtr<ui::Element>& from, uint64 ticket) noexcept {
    const Entry* entry = FindEntry(id);
    const SharedPtr<ui::Element>& asker = from ? from
                                          : entry != nullptr && entry->content.element
                                              ? entry->content.element
                                              : anchor_;
    Text problem;
    const SaveResult result = TrySave(id, approvedDrops, asker, problem, ticket);
    if (result != SaveResult::Failed) {
        return result;
    }

    if (from) {
        ShowErrorOn(*from, AssetEditorErrorTitleText, problem);
    } else {
        ShowError(problem);
    }

    return result;
}

ShellAssetEditors::SaveResult
ShellAssetEditors::TrySave(AssetId id, Span<const EditorApprovedDrop> approvedDrops,
                           const SharedPtr<ui::Element>& from, Text& problem,
                           uint64 ticket) noexcept {
    // 딸린 것의 dirty를 읽기 전이다. 실패하면 모두 dirty라 저장에서 빠지지 않는다.
    (void)editing_.Assets().Packages().SyncReferences();
    // 창이 닫히는 중이면 companions는 이미 비었다.
    Array<AssetId> targets(allocator_);
    Result<void> saved = Result<void>::Success();
    if (const Entry* entry = FindEntry(id); entry != nullptr) {
        saved = PendingCompanions(*entry, targets);
    }

    if (saved) {
        saved = targets.TryPushBack(id);
    }

    // 딸린 것이 먼저다. 앞의 것을 저장하다 함께 저장된 것도 다시 저장하지 않는다.
    AssetDiagnostic failure;
    AssetId failed = id;
    Array<AssetId> done(allocator_);
    for (usize at = 0; saved && at < targets.Size(); ++at) {
        const AssetId target = targets[at];
        const EditorPackageInfo* info = editing_.Assets().Packages().Find(target);
        if (!(target == id) && (info == nullptr || !info->dirty)) {
            continue;
        }

        Array<AssetId> also(allocator_);
        saved = editing_.Save(target, &failure, &also, approvedDrops);
        failed = target;
        if (saved && !(target == id) && !also.TryPushBack(target)) {
            Log::Info(LogEditorFramework, "Asset {Id} was also saved", target);
        }

        for (const AssetId each : also) {
            if (!(each == id) && !done.TryPushBack(each)) {
                Log::Info(LogEditorFramework, "Asset {Id} was also saved", each);
            }
        }
    }

    editing_.ReportAlsoSaved(id, done.View(), static_cast<bool>(saved));
    if (saved) {
        return SaveResult::Saved;
    }

    if (const SaveResult asked = AskMissing(from, failed, id, failure, ticket);
        asked != SaveResult::Failed) {
        return asked;
    }

    StringView other = editing_.FailedFirstPath(id, failure);
    if (other.IsEmpty() && !(failed == id)) {
        other = editing_.PathOf(failed);
    }

    if (!other.IsEmpty()) {
        Log::Error(
            LogEditorFramework,
            "The asset {Id} could not be saved because '{Other}', which must be saved first, "
            "failed ({Error}, {Diagnostic})",
            id, other, ErrorCodeName(saved.Error()), AssetDiagnosticName(failure.code));
        problem =
            Text::Format(AssetEditorSaveFirstFailedText,
                         {{"Other", Text::FromValue(other)},
                          {"Error", Text::FromValue(ErrorCodeName(saved.Error()))},
                          {"Diagnostic", Text::FromValue(AssetDiagnosticName(failure.code))}});
        return SaveResult::Failed;
    }

    Log::Error(LogEditorFramework, "The asset {Id} could not be saved ({Error}, {Diagnostic})", id,
               ErrorCodeName(saved.Error()), AssetDiagnosticName(failure.code));
    problem = AssetEditorFailureText(AssetEditorSaveFailedText, saved.Error(), failure);
    return SaveResult::Failed;
}

bool ShellAssetEditors::CanSave(AssetId id) const noexcept {
    const Entry* entry = FindEntry(id);
    return entry != nullptr && !entry->document->IsReadOnly();
}

void ShellAssetEditors::FindInAssetBrowser(AssetId id) noexcept {
    if (!CanFindInAssetBrowser(id)) {
        return;
    }

    // 주 창 Asset Browser(없으면 서랍)에서 고른다(Outliner Browse to Asset과 같은 길 — 세부 8).
    if (auto shown = browsing_->ShowAsset(id); !shown) {
        Log::Warning(LogEditorFramework,
                     "The asset {Id} could not be shown in the Asset Browser ({Error})", id,
                     ErrorCodeName(shown.Error()));
    }
}

bool ShellAssetEditors::CanFindInAssetBrowser(AssetId id) const noexcept {
    return browsing_ != nullptr && FindEntry(id) != nullptr;
}

void ShellAssetEditors::ShowError(const Text& message) noexcept {
    if (anchor_) {
        ShowErrorOn(*anchor_, AssetEditorErrorTitleText, message);
    }
}

void ShellAssetEditors::Entry::ShowError(const Text& errorTitle, const Text& message) noexcept {
    if (!content.element) {
        Log::Warning(LogEditorFramework,
                     "The error message of an asset window could not be shown: the window has no "
                     "content");
        return;
    }

    owner.ShowErrorOn(*content.element, errorTitle, message);
}

void ShellAssetEditors::Entry::Notify(ui::NotificationInfo&& notice, bool showLog) noexcept {
    EditorNotifications* notifications = owner.editing_.Notifications();
    if (notifications == nullptr) {
        return;
    }

    if (showLog && notifications->HasShowLog()) {
        (void)notifications->AddShowLogLink(notice);
    }

    // 더하지 못한 까닭은 Add가 Warning으로 남긴다(RocksStrata STD93).
    (void)notifications->Add(Move(notice));
}

void ShellAssetEditors::Entry::SetStatusMessage(const Text& message) noexcept {
    if (auto shown = ShowShellStatusText(status, message, owner.shaper_); !shown) {
        Log::Warning(LogEditorFramework,
                     "The status text of an asset window could not be changed ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

bool ShellAssetEditors::Entry::SaveAsset(AssetId asset) noexcept {
    Text problem;
    const SaveResult result = owner.TrySave(asset, {}, content.element, problem);
    if (result == SaveResult::Failed) {
        ShowError(Text(AssetEditorErrorTitleText), problem);
    }

    return result == SaveResult::Saved;
}

bool ShellAssetEditors::Entry::CanSaveAsset(AssetId asset) const noexcept {
    const EditorPackageInfo* const info = owner.editing_.Assets().Packages().Find(asset);
    return info != nullptr && !info->readOnly && !info->writeProtected;
}

void ShellAssetEditors::ShowErrorOn(const ui::Element& from, const Text& title,
                                    const Text& message) noexcept {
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
                                            .title = title.Clone()});
    }

    if (shown) {
        message_ = dialog.Value();
        shown = message_->Show(from, ui::MessageDialog::ResultCallback::CreateLambda(
                                         [](ui::AppReturnType) noexcept {}));
    }

    if (!shown) {
        Log::Warning(LogEditorFramework,
                     "The asset window error message could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

} // namespace rocks::editor

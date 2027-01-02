#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/ShellExtensions.h>

#include <Core/Diagnostics/Log.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

ShellExtensions::ShellExtensions(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator), pages_(allocator), galleryListeners_(allocator),
      drawerHosts_(allocator), editors_(allocator), windowCommands_(allocator),
      detaching_(allocator), preSaveHooks_(allocator), preSaves_(allocator),
      inlineInitializers_(allocator), inlineEntries_(allocator), thumbnails_(allocator),
      frames_(allocator), unsaved_(allocator), elementHelp_(allocator), commandlets_(allocator),
      tryouts_(allocator) {
}

ShellExtensions::~ShellExtensions() noexcept {
    // 토큰은 이 객체보다 먼저 놓여야 한다(기능 모듈이 셸 모듈보다 먼저 내려간다).
    const uint32 factories =
        (detailsHandle_ != 0 ? 1u : 0u) + (pickerHandle_ != 0 ? 1u : 0u) +
        (pathPickerHandle_ != 0 ? 1u : 0u) + (referenceViewerHandle_ != 0 ? 1u : 0u) +
        (textPickerHandle_ != 0 ? 1u : 0u) + (activeViewportHandle_ != 0 ? 1u : 0u);
    if (!entries_.IsEmpty() || !pages_.IsEmpty() || factories != 0 || !preSaves_.IsEmpty() ||
        !inlineEntries_.IsEmpty() || !editors_.IsEmpty() || !windowCommands_.IsEmpty() ||
        !thumbnails_.IsEmpty() || stageHandle_ != 0 || !frames_.IsEmpty() || !unsaved_.IsEmpty() ||
        !elementHelp_.IsEmpty() || !commandlets_.IsEmpty() || !tryouts_.IsEmpty()) {
        Log::Error(
            LogEditorFramework,
            "The shell extension registry is destroyed with {Count} panel extension(s), "
            "{Pages} gallery page(s), {Factories} asset details, picker, path picker, "
            "reference viewer, text picker or active viewport registrations, {Editors} asset "
            "editor(s), {Commands} "
            "window command "
            "list(s), {PreSaves} pre-save hook(s), {Inline} inline object initializer(s), "
            "{Thumbnails} asset thumbnail(s), {Frames} "
            "frame extension(s), {Unsaved} unsaved work question(s), {Help} element help "
            "extension(s), {Commandlets} commandlet(s) and {Tryouts} Tryout extension(s) still "
            "registered",
            entries_.Size(), pages_.Size(), factories, editors_.Size(), windowCommands_.Size(),
            preSaves_.Size(), inlineEntries_.Size(),
            thumbnails_.Size() + (stageHandle_ != 0 ? 1 : 0), frames_.Size(), unsaved_.Size(),
            elementHelp_.Size(), commandlets_.Size(), tryouts_.Size());
    }

    // 남은 hook 등록을 표보다 먼저 놓는다(테이블 소멸자는 남은 등록을 Fatal로 막는다). 원소마다
    // token(hook Delegate)이 lease보다 먼저 부서진다(PreSaveEntry 선언 순서).
    preSaves_.Clear();
    while (!inlineEntries_.IsEmpty()) {
        ReleaseInlineInitializer(inlineEntries_.Size() - 1);
    }
}

void ShellExtensions::ReleaseInlineInitializer(usize at) noexcept {
    // 함수를 먼저 부수고 그 코드를 지키는 lease를 놓는다.
    inlineInitializers_.Unregister(inlineEntries_[at].tableHandle);
    (void)inlineEntries_.TryRemoveAt(at);
}

Result<ShellExtensionToken> ShellExtensions::RegisterInlineObjectInitializer(
    InlineObjectInitializerExtension&& extension) noexcept {
    if (auto reserved = inlineEntries_.TryEnsureCapacity(inlineEntries_.Size() + 1); !reserved) {
        return Result<ShellExtensionToken>::Failure(reserved.Error());
    }

    auto added = inlineInitializers_.Register(extension.type, Move(extension.initializer));
    if (!added) {
        return Result<ShellExtensionToken>::Failure(added.Error());
    }

    const uint64 handle = nextHandle_++;
    // 위에서 확보했으므로 실패하지 않는다.
    (void)inlineEntries_.TryPushBack({handle, added.Value(), Move(extension.lease)});
    return Result<ShellExtensionToken>::Success(ShellExtensionToken(*this, handle));
}

Result<ShellExtensionToken>
ShellExtensions::RegisterAssetPreSave(AssetPreSaveExtension&& extension) noexcept {
    if (auto reserved = preSaves_.TryEnsureCapacity(preSaves_.Size() + 1); !reserved) {
        return Result<ShellExtensionToken>::Failure(reserved.Error());
    }

    auto token = preSaveHooks_.Register(extension.type, Move(extension.hook));
    if (!token) {
        return Result<ShellExtensionToken>::Failure(token.Error());
    }

    const uint64 handle = nextHandle_++;
    // 위에서 확보했으므로 실패하지 않는다.
    (void)preSaves_.TryPushBack({handle, Move(extension.lease), Move(token.Value())});
    return Result<ShellExtensionToken>::Success(ShellExtensionToken(*this, handle));
}

ShellExtensions::Entry* ShellExtensions::FindHandle(uint64 handle) noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->handle == handle) {
            return entry.Get();
        }
    }

    return nullptr;
}

StringView ShellExtensions::PanelIdAt(usize index) const noexcept {
    return index < entries_.Size() ? entries_[index]->extension.panel.id : StringView();
}

Result<void> ShellExtensions::OpenPanel(StringView id) noexcept {
    if (panels_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return panels_->Open(id);
}

Result<void> ShellExtensions::ClosePanel(StringView id) noexcept {
    if (panels_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return panels_->Close(id);
}

Result<void> ShellExtensions::TogglePanel(StringView id) noexcept {
    if (panels_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return panels_->IsShownInUsedWindow(id) ? panels_->Close(id) : panels_->Open(id);
}

bool ShellExtensions::IsPanelShown(StringView id) const noexcept {
    return panels_ != nullptr && panels_->IsShown(id);
}

Result<void> ShellExtensions::SetPanelTitle(StringView id, Text&& title) noexcept {
    if (panels_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return panels_->SetTitle(id, Move(title));
}

const PanelServices* ShellExtensions::Services() const noexcept {
    return panels_ != nullptr ? &panels_->Services() : nullptr;
}

void ShellExtensions::CloseTransientPanels() noexcept {
    if (panels_ == nullptr) {
        return;
    }

    // 번호로 돈다 — 닫히는 내용(모듈 코드)이 목록을 바꿔도 된다.
    for (usize at = 0; at < entries_.Size(); ++at) {
        const PanelExtension& extension = entries_[at]->extension;
        if (!extension.transient || !entries_[at]->published ||
            !panels_->IsOpen(extension.panel.id)) {
            continue;
        }

        if (auto closed = panels_->Close(extension.panel.id); !closed) {
            Log::Warning(LogEditorFramework,
                         "Panel extension '{Panel}' could not be closed ({Error})",
                         extension.panel.id, ErrorCodeName(closed.Error()));
        }
    }
}

Result<ShellExtensionToken>
ShellExtensions::RegisterWindowCommands(SharedPtr<ui::CommandList> commands,
                                        ModuleLease lease) noexcept {
    if (!commands) {
        return Result<ShellExtensionToken>::Failure(ErrorCode::InvalidArgument);
    }

    for (const WindowCommandsEntry& entry : windowCommands_) {
        if (entry.commands.Get() == commands.Get()) {
            return Result<ShellExtensionToken>::Failure(ErrorCode::AlreadyExists);
        }
    }

    if (auto reserved = windowCommands_.TryEnsureCapacity(windowCommands_.Size() + 1); !reserved) {
        return Result<ShellExtensionToken>::Failure(reserved.Error());
    }

    if (commandWindow_ != nullptr) {
        if (auto added = commandWindow_->AddWindowCommands(commands, commandScope_.Lock());
            !added) {
            return Result<ShellExtensionToken>::Failure(added.Error());
        }
    }

    const uint64 handle = nextHandle_++;
    // 위에서 확보했으므로 실패하지 않는다.
    (void)windowCommands_.TryPushBack({handle, Move(lease), Move(commands)});
    return Result<ShellExtensionToken>::Success(ShellExtensionToken(*this, handle));
}

void ShellExtensions::AttachWindowCommands(ui::Application& app,
                                           const SharedPtr<ui::Element>& scope) noexcept {
    commandWindow_ = &app;
    commandScope_ = WeakPtr<ui::Element>(scope);
    for (const WindowCommandsEntry& entry : windowCommands_) {
        if (auto added = app.AddWindowCommands(entry.commands, scope); !added) {
            Log::Error(LogEditorFramework,
                       "An extension's window commands could not be attached ({Error}); their "
                       "shortcuts do not work",
                       ErrorCodeName(added.Error()));
        }
    }
}

bool ShellExtensions::ReleaseWindowCommands(uint64 handle) noexcept {
    for (usize at = 0; at < windowCommands_.Size(); ++at) {
        if (windowCommands_[at].handle != handle) {
            continue;
        }

        if (commandWindow_ != nullptr) {
            commandWindow_->RemoveWindowCommands(*windowCommands_[at].commands);
        }

        (void)windowCommands_.TryRemoveAt(at);
        return true;
    }

    return false;
}

Result<void> ShellExtensions::RequestRestart() noexcept {
    if (!restart_.IsBound()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return restart_.Execute();
}

void ShellExtensions::AttachRestart(RestartAction&& restart) noexcept {
    restart_ = Move(restart);
}

Result<ShellExtensionToken> ShellExtensions::RegisterPanel(PanelExtension&& extension) noexcept {
    const PanelDesc& panel = extension.panel;
    if (panel.id.IsEmpty() || panel.displayName.IsEmpty() || !panel.makeContent.IsBound()) {
        return Result<ShellExtensionToken>::Failure(ErrorCode::InvalidArgument);
    }

    if (!extension.drawer.id.IsEmpty() && extension.drawer.buttonText.IsEmpty()) {
        return Result<ShellExtensionToken>::Failure(ErrorCode::InvalidArgument);
    }

    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->extension.panel.id == panel.id) {
            return Result<ShellExtensionToken>::Failure(ErrorCode::AlreadyExists);
        }
    }

    auto made = UniquePtr<Entry>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<ShellExtensionToken>::Failure(made.Error());
    }

    made.Value()->handle = nextHandle_;
    made.Value()->extension = Move(extension);
    Entry* entry = made.Value().Get();
    if (auto stored = entries_.TryPushBack(Move(made.Value())); !stored) {
        return Result<ShellExtensionToken>::Failure(stored.Error());
    }

    if (panels_ != nullptr) {
        if (auto published = Publish(*entry); !published) {
            (void)entries_.TryPopBack();
            return Result<ShellExtensionToken>::Failure(published.Error());
        }
    }

    return Result<ShellExtensionToken>::Success(ShellExtensionToken(*this, nextHandle_++));
}

Result<void> ShellExtensions::Publish(Entry& entry) noexcept {
    const PanelDesc& panel = entry.extension.panel;
    // 등록부 항목의 내용 함수는 이 등록부 중계다(뺀 확장은 NotFound — 뺀 모듈 코드를 부르지
    // 않는다).
    ShellExtensions* extensions = this;
    const uint64 handle = entry.handle;
    PanelDesc desc{.id = panel.id,
                   .displayName = panel.displayName.Clone(),
                   .toolTip = panel.toolTip.Clone(),
                   .owner = panel.owner,
                   .makeContent = PanelContentFactory::CreateLambda(
                       [extensions, handle](
                           const PanelContext& context) noexcept -> Result<SharedPtr<ui::Element>> {
                           Entry* found = extensions->FindHandle(handle);
                           if (found == nullptr) {
                               return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotFound);
                           }

                           return found->extension.panel.makeContent.Execute(context);
                       }),
                   .windowSize = panel.windowSize,
                   .icon = panel.icon,
                   .side = panel.side,
                   .menu = panel.menu};
    if (auto registered = panels_->Register(Move(desc)); !registered) {
        Log::Error(LogEditorFramework,
                   "Panel extension '{Panel}' could not be registered ({Error})", panel.id,
                   ErrorCodeName(registered.Error()));
        return registered;
    }

    // 등록부 항목이 이 확장 것이다(뺄 때 이 마커가 있는 것만 등록부에서 뺀다 — 같은 id의 셸 패널을
    // 건드리지 않는다).
    entry.published = true;
    AddDrawers(entry);
    // 열지 않는 확장은 등록만 한다(Window 메뉴로 연다 — 22.4절 4). placement가 있으면 그 자리가
    // 닫힌 자리다(UE 기본 배치의 ClosedTab — 20.12절 STD168). 없으면 열 때 새 창이다.
    if (!entry.extension.openOnRegister) {
        const PanelPlacement& closedPlace = entry.extension.placement;
        if (closedPlace.edge) {
            if (auto declared =
                    panels_->SetClosedEdge(panel.id, closedPlace.side, closedPlace.share);
                !declared) {
                Log::Warning(LogEditorFramework,
                             "Panel extension '{Panel}' has no closed place at the edge of the "
                             "dock area ({Error}); it opens in a new window",
                             panel.id, ErrorCodeName(declared.Error()));
            }
        } else if (closedPlace.relativeTo.IsEmpty()) {
            if (closedPlace.side != ui::DockSide::Center) {
                Log::Warning(LogEditorFramework,
                             "Panel extension '{Panel}' names a side but no panel or edge to "
                             "dock to; it opens in a new window",
                             panel.id);
            }
        } else {
            if (auto declared = panels_->SetClosedPlace(panel.id, closedPlace.relativeTo,
                                                        closedPlace.side, closedPlace.share);
                !declared) {
                Log::Warning(LogEditorFramework,
                             "Panel extension '{Panel}' has no closed place next to '{Target}' "
                             "({Error}); it opens in a new window",
                             panel.id, closedPlace.relativeTo, ErrorCodeName(declared.Error()));
            }
        }

        return Result<void>::Success();
    }

    const PanelPlacement& placement = entry.extension.placement;
    Result<void> placed = Result<void>::Success();
    if (placement.edge) {
        placed = panels_->DockAtEdge(panel.id, placement.side, placement.share);
    } else if (!placement.relativeTo.IsEmpty() && panels_->IsOpen(placement.relativeTo)) {
        placed = panels_->Dock(panel.id, placement.relativeTo, placement.side, placement.share);
    } else {
        if (!placement.relativeTo.IsEmpty()) {
            Log::Warning(LogEditorFramework,
                         "Panel extension '{Panel}' opens on its own: '{Target}' is not open",
                         panel.id, placement.relativeTo);
        }

        placed = panels_->Open(panel.id);
    }

    if (!placed) {
        Log::Warning(LogEditorFramework, "Panel extension '{Panel}' could not be opened ({Error})",
                     panel.id, ErrorCodeName(placed.Error()));
    }

    return Result<void>::Success();
}

void ShellExtensions::AddDrawer(Entry& entry, PanelDrawerHost& host) noexcept {
    PanelDrawer& drawer = entry.extension.drawer;
    if (drawer.id.IsEmpty()) {
        return;
    }

    for (const PanelDrawerHost* added : entry.drawerHosts) {
        if (added == &host) {
            return;
        }
    }

    if (auto reserved = entry.drawerHosts.TryReserve(entry.drawerHosts.Size() + 1); !reserved) {
        Log::Error(
            LogEditorFramework,
            "Panel extension '{Panel}' drawer '{Drawer}' could not be tracked ({Error}); the "
            "drawer is not added",
            entry.extension.panel.id, drawer.id, ErrorCodeName(reserved.Error()));
        return;
    }

    if (auto added = host.AddPanelDrawer(entry.extension.panel.id, drawer); !added) {
        Log::Error(LogEditorFramework,
                   "Panel extension '{Panel}' drawer '{Drawer}' could not be added ({Error}); the "
                   "panel opens only in the layout",
                   entry.extension.panel.id, drawer.id, ErrorCodeName(added.Error()));
        return;
    }

    // 위에서 자리를 잡았다(실패하지 않는다).
    (void)entry.drawerHosts.TryPushBack(&host);
}

void ShellExtensions::RemoveDrawer(Entry& entry, PanelDrawerHost& host) noexcept {
    for (usize at = 0; at < entry.drawerHosts.Size(); ++at) {
        if (entry.drawerHosts[at] == &host) {
            // 목록에서 먼저 뺀 뒤 자리를 부른다(서랍 내용 — 모듈 코드 — 가 부서지는 동안 목록이
            // 바뀌어도 낡은 번호를 쓰지 않게).
            (void)entry.drawerHosts.TryRemoveAt(at);
            host.RemovePanelDrawer(entry.extension.drawer.id);
            return;
        }
    }
}

void ShellExtensions::AddDrawers(Entry& entry) noexcept {
    for (PanelDrawerHost* host : drawerHosts_) {
        AddDrawer(entry, *host);
    }
}

void ShellExtensions::RemoveDrawers(Entry& entry) noexcept {
    while (!entry.drawerHosts.IsEmpty()) {
        RemoveDrawer(entry, *entry.drawerHosts[entry.drawerHosts.Size() - 1]);
    }
}

Result<void> ShellExtensions::AttachDrawerHost(PanelDrawerHost& host) noexcept {
    for (const PanelDrawerHost* attached : drawerHosts_) {
        if (attached == &host) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    if (auto pushed = drawerHosts_.TryPushBack(&host); !pushed) {
        return pushed;
    }

    // 올라간 확장만 단다(아직 올라가지 않은 확장은 Publish가 단다).
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->published) {
            AddDrawer(*entry, host);
        }
    }

    return Result<void>::Success();
}

void ShellExtensions::DetachDrawerHost(PanelDrawerHost& host) noexcept {
    for (usize at = 0; at < drawerHosts_.Size(); ++at) {
        if (drawerHosts_[at] != &host) {
            continue;
        }

        // 목록에서 먼저 빼고 확장마다 뗀다(번호로 돈다 — 떼는 동안 확장 목록이 바뀌어도 된다).
        (void)drawerHosts_.TryRemoveAt(at);
        for (usize index = 0; index < entries_.Size(); ++index) {
            RemoveDrawer(*entries_[index], host);
        }

        return;
    }
}

void ShellExtensions::Attach(PanelRegistry& panels, PanelDrawerHost* drawers) noexcept {
    panels_ = &panels;
    // 주 창 자리는 목록의 첫 자리다(에셋 편집기 창 자리는 뒤에 붙는다 — 이미 목록에 있으면 첫
    // 자리로 옮긴다).
    if (drawers != nullptr) {
        for (usize at = 0; at < drawerHosts_.Size(); ++at) {
            if (drawerHosts_[at] == drawers) {
                (void)drawerHosts_.TryRemoveAt(at);
                break;
            }
        }

        // 뺀 자리가 있으면 용량이 남아 실패하지 않는다.
        if (auto inserted = drawerHosts_.TryInsert(drawers, 0); !inserted) {
            Log::Error(LogEditorFramework,
                       "The main window drawer host could not be attached ({Error}); extension "
                       "drawers are not shown",
                       ErrorCodeName(inserted.Error()));
        }
    }

    // 등록 순서가 아니라 배치 기준 순서로 올린다(22장 22.4절 4): relativeTo가 아직 올리지 않은 다른
    // 확장이면 그 뒤다(모듈 시작 순서가 바뀌어도 같은 배치 — UE 선언형 FLayout). 실패 원인은
    // Publish가 Error로 남겼다 — 그 확장만 빠진다.
    for (const UniquePtr<Entry>& entry : entries_) {
        entry->attachPending = true;
    }

    for (;;) {
        bool progressed = false;
        for (const UniquePtr<Entry>& entry : entries_) {
            if (entry->attachPending && !WaitsForPendingTarget(*entry)) {
                entry->attachPending = false;
                progressed = true;
                (void)Publish(*entry);
            }
        }

        if (progressed) {
            continue;
        }

        // 남은 것은 모두 기준을 기다린다 — 순환이 있다. 순환에 든 것 중 등록이 가장 앞선 하나만
        // 올려 끊고 다시 돈다(순환 밖 확장은 제 기준 뒤에 오른다). 자리가 없으면 Publish가
        // Warning이다.
        Entry* first = nullptr;
        for (const UniquePtr<Entry>& entry : entries_) {
            if (entry->attachPending && InPendingPlacementCycle(*entry)) {
                first = entry.Get();
                break;
            }
        }

        // 진행이 없으면 남은 것은 모두 남은 것을 기다리므로 순환이 늘 있다. 없으면 남은 것이 없다.
        if (first == nullptr) {
            break;
        }

        first->attachPending = false;
        (void)Publish(*first);
    }
}

bool ShellExtensions::WaitsForPendingTarget(const Entry& entry) const noexcept {
    return PendingTargetOf(entry) != nullptr;
}

const ShellExtensions::Entry* ShellExtensions::PendingTargetOf(const Entry& entry) const noexcept {
    const PanelPlacement& placement = entry.extension.placement;
    if (placement.edge || placement.relativeTo.IsEmpty()) {
        return nullptr;
    }

    for (const UniquePtr<Entry>& other : entries_) {
        if (other.Get() != &entry && other->attachPending &&
            other->extension.panel.id == placement.relativeTo) {
            return other.Get();
        }
    }

    return nullptr;
}

bool ShellExtensions::InPendingPlacementCycle(const Entry& entry) const noexcept {
    // 기다리는 기준을 따라간다(확장 수만큼 가면 순환이 있어도 끝난다).
    const Entry* step = PendingTargetOf(entry);
    for (usize walked = 0; step != nullptr && walked < entries_.Size(); ++walked) {
        if (step == &entry) {
            return true;
        }

        step = PendingTargetOf(*step);
    }

    return false;
}

void ShellExtensions::Detach() noexcept {
    detaching_.Broadcast();
    // 프레임 확장이 셸 에셋 세션을 쓰는 일을 끝낸다(세션을 떼기 전, 등록 역순).
    for (usize left = panels_ != nullptr ? frames_.Size() : 0; left > 0; --left) {
        ShellFrameExtension& extension = frames_[left - 1].extension;
        if (extension.detach.IsBound()) {
            extension.detach.Execute();
        }
    }

    for (const UniquePtr<Entry>& entry : entries_) {
        RemoveDrawers(*entry);
        entry->published = false;
    }

    if (commandWindow_ != nullptr) {
        for (const WindowCommandsEntry& entry : windowCommands_) {
            commandWindow_->RemoveWindowCommands(*entry.commands);
        }

        commandWindow_ = nullptr;
        commandScope_ = {};
    }

    panels_ = nullptr;
    drawerHosts_.Clear();
    restart_ = RestartAction{};
    graphs_ = nullptr;
    assetSession_ = nullptr;
    engineContext_ = {};
}

bool ShellExtensions::RunSelfChecks(ui::DockManager& area,
                                    const PanelSelfCheckContext& context) noexcept {
    if (panels_ == nullptr) {
        Log::Error(LogEditorFramework, "Shell extension self-checks ran without a panel registry");
        return false;
    }

    // 검사 문맥에 등록부를 채운다(캡처 함수는 복사할 수 없어 받은 문맥의 것에 위임한다).
    PanelSelfCheckContext checkContext{.scratchProject = context.scratchProject,
                                       .panels =
                                           context.panels != nullptr ? context.panels : panels_,
                                       .selfTestType = context.selfTestType,
                                       .hasScripts = context.hasScripts};
    const PanelSelfCheckContext* source = &context;
    if (context.capture.IsBound()) {
        checkContext.capture = PanelSelfCheckCapture::CreateLambda(
            [source](StringView fileName) noexcept { return source->capture.Execute(fileName); });
    }

    if (context.captureModal.IsBound()) {
        checkContext.captureModal =
            PanelSelfCheckCapture::CreateLambda([source](StringView fileName) noexcept {
                return source->captureModal.Execute(fileName);
            });
    }

    if (context.sendModalKey.IsBound()) {
        checkContext.sendModalKey =
            PanelSelfCheckModalKey::CreateLambda([source](const input::InputEvent& key) noexcept {
                return source->sendModalKey.Execute(key);
            });
    }

    if (context.drawFrames.IsBound()) {
        checkContext.drawFrames = PanelSelfCheckDrawFrames::CreateLambda(
            [source]() noexcept { return source->drawFrames.Execute(); });
    }

    if (context.assetEditorOpen.IsBound() && context.closeAssetEditor.IsBound()) {
        checkContext.assetEditorOpen = PanelSelfCheckAssetEditor::CreateLambda(
            [source](AssetId asset) noexcept { return source->assetEditorOpen.Execute(asset); });
        checkContext.closeAssetEditor = PanelSelfCheckAssetEditor::CreateLambda(
            [source](AssetId asset) noexcept { return source->closeAssetEditor.Execute(asset); });
    }

    bool passed = true;
    for (const UniquePtr<Entry>& entry : entries_) {
        const StringView id = entry->extension.panel.id;
        if (!entry->published) {
            Log::Error(LogEditorFramework,
                       "Shell self-test check failed: panel extension '{Panel}' is registered in "
                       "the panel registry",
                       id);
            passed = false;
            continue;
        }

        // 열지 않는 확장은 처음 닫혀 있다(self-test는 사용자 배치 파일을 읽지 않는다). selfCheck가
        // 있으면 메뉴 항목과 같은 길(등록부 Open)로 열어 검사하고 닫는다(31장 세부 15).
        if (!entry->extension.openOnRegister) {
            if (panels_->IsOpen(id)) {
                Log::Error(LogEditorFramework,
                           "Shell self-test check failed: panel extension '{Panel}' starts closed",
                           id);
                passed = false;
                continue;
            }

            if (entry->extension.selfCheck.IsBound()) {
                passed = CheckClosedExtension(*entry, checkContext) && passed;
            }

            continue;
        }

        // 기본 배치 자리(Center는 relativeTo와 같은 탭 묶음 — 한 묶음은 앞 탭이 하나다)에 있다.
        // self-test는 사용자 배치 파일을 읽지 않으므로 기본 배치다(20장 STD36).
        const PanelPlacement& placement = entry->extension.placement;
        if (placement.side == ui::DockSide::Center && !placement.relativeTo.IsEmpty() &&
            panels_->IsOpen(id)) {
            const bool targetFront = area.ActivateTab(placement.relativeTo).IsOk() &&
                                     area.IsActive(placement.relativeTo) && !area.IsActive(id);
            const bool panelFront = area.ActivateTab(id).IsOk() && area.IsActive(id) &&
                                    !area.IsActive(placement.relativeTo);
            if (!targetFront || !panelFront) {
                Log::Error(LogEditorFramework,
                           "Shell self-test check failed: panel '{Panel}' shares the tab group of "
                           "'{Target}'",
                           id, placement.relativeTo);
                passed = false;
            }
        }

        // 앞으로 해야 내용이 만들어진다(탭 묶음의 뒤 탭은 아직 만들지 않았다).
        if (!panels_->IsOpen(id) || !area.ActivateTab(id)) {
            Log::Error(LogEditorFramework, "Shell self-test check failed: panel '{Panel}' is open",
                       id);
            passed = false;
            continue;
        }

        const SharedPtr<ui::Element> content = panels_->Content(id);
        if (!content) {
            Log::Error(LogEditorFramework,
                       "Shell self-test check failed: panel '{Panel}' has content", id);
            passed = false;
            continue;
        }

        if (entry->extension.selfCheck.IsBound() &&
            !entry->extension.selfCheck.Execute(*content, checkContext)) {
            passed = false;
        }
    }

    return passed;
}

bool ShellExtensions::RunSelfCheck(StringView id, const PanelSelfCheckContext& context) noexcept {
    const Entry* found = nullptr;
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->published && entry->extension.panel.id == id) {
            found = entry.Get();
            break;
        }
    }

    const SharedPtr<ui::Element> content =
        panels_ != nullptr && panels_->IsOpen(id) ? panels_->Content(id) : SharedPtr<ui::Element>();
    if (found == nullptr || !found->extension.selfCheck.IsBound() || !content) {
        Log::Error(LogEditorFramework,
                   "Shell self-test check failed: panel extension '{Panel}' is open with a "
                   "self-check",
                   id);
        return false;
    }

    checkSubject_ = content.Get();
    const bool passed = found->extension.selfCheck.Execute(*content, context);
    checkSubject_ = nullptr;
    return passed;
}

bool ShellExtensions::CheckClosedExtension(const Entry& entry,
                                           const PanelSelfCheckContext& context) noexcept {
    const StringView id = entry.extension.panel.id;
    // 등록부 Open은 닫힌 자리(주 독 영역)나 새 창에 연다(20.12절 STD167 — 열린 곳은 상관없다).
    if (auto opened = panels_->Open(id); !opened || !panels_->IsOpen(id)) {
        Log::Error(LogEditorFramework,
                   "Shell self-test check failed: panel extension '{Panel}' opens ({Error})", id,
                   ErrorCodeName(opened ? ErrorCode::NotFound : opened.Error()));
        return false;
    }

    const SharedPtr<ui::Element> content = panels_->Content(id);
    bool passed = true;
    if (!content) {
        Log::Error(LogEditorFramework, "Shell self-test check failed: panel '{Panel}' has content",
                   id);
        passed = false;
    } else {
        checkSubject_ = content.Get();
        passed = entry.extension.selfCheck.Execute(*content, context);
        checkSubject_ = nullptr;
    }

    if (auto closed = panels_->Close(id); !closed || panels_->IsOpen(id)) {
        Log::Error(LogEditorFramework,
                   "Shell self-test check failed: panel extension '{Panel}' closes after its "
                   "check ({Error})",
                   id, ErrorCodeName(closed ? ErrorCode::InvalidArgument : closed.Error()));
        passed = false;
    }

    return passed;
}

Result<ShellExtensionToken>
ShellExtensions::RegisterAssetDetails(AssetDetailsExtension&& extension) noexcept {
    if (!extension.make.IsBound()) {
        return Result<ShellExtensionToken>::Failure(ErrorCode::InvalidArgument);
    }

    if (detailsHandle_ != 0) {
        return Result<ShellExtensionToken>::Failure(ErrorCode::AlreadyExists);
    }

    details_ = Move(extension);
    detailsHandle_ = nextHandle_++;
    return Result<ShellExtensionToken>::Success(ShellExtensionToken(*this, detailsHandle_));
}

Result<AssetDetailsContent>
ShellExtensions::MakeAssetDetails(const AssetDetailsArgs& args) noexcept {
    if (!details_.make.IsBound()) {
        return Result<AssetDetailsContent>::Failure(ErrorCode::NotFound);
    }

    auto made = details_.make.Execute(args);
    if (!made) {
        return made;
    }

    if (!made.Value().element) {
        Log::Error(LogEditorFramework,
                   "The asset details factory returned no content; the asset window is not "
                   "opened");
        if (made.Value().release.IsBound()) {
            made.Value().release.Execute();
        }

        return Result<AssetDetailsContent>::Failure(ErrorCode::InvalidArgument);
    }

    made.Value().lease = details_.lease;
    return made;
}

Result<ShellExtensionToken>
ShellExtensions::RegisterAssetPicker(AssetPickerExtension&& extension) noexcept {
    if (!extension.make.IsBound()) {
        return Result<ShellExtensionToken>::Failure(ErrorCode::InvalidArgument);
    }

    if (pickerHandle_ != 0) {
        return Result<ShellExtensionToken>::Failure(ErrorCode::AlreadyExists);
    }

    picker_ = Move(extension);
    pickerHandle_ = nextHandle_++;
    return Result<ShellExtensionToken>::Success(ShellExtensionToken(*this, pickerHandle_));
}

Result<SharedPtr<ui::Element>>
ShellExtensions::MakeAssetPicker(AssetPickerArgs args, AssetPickerConfig&& config) noexcept {
    if (!picker_.make.IsBound()) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotFound);
    }

    args.lease = picker_.lease;
    auto made = picker_.make.Execute(args, Move(config));
    if (made && !made.Value()) {
        Log::Error(LogEditorFramework, "The asset picker factory returned no element");
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::InvalidArgument);
    }

    return made;
}

Result<ShellExtensionToken>
ShellExtensions::RegisterPathPicker(PathPickerExtension&& extension) noexcept {
    if (!extension.make.IsBound()) {
        return Result<ShellExtensionToken>::Failure(ErrorCode::InvalidArgument);
    }

    if (pathPickerHandle_ != 0) {
        return Result<ShellExtensionToken>::Failure(ErrorCode::AlreadyExists);
    }

    pathPicker_ = Move(extension);
    pathPickerHandle_ = nextHandle_++;
    return Result<ShellExtensionToken>::Success(ShellExtensionToken(*this, pathPickerHandle_));
}

Result<SharedPtr<ui::Element>> ShellExtensions::MakePathPicker(AssetPickerArgs args,
                                                               PathPickerConfig&& config) noexcept {
    if (!pathPicker_.make.IsBound()) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotFound);
    }

    args.lease = pathPicker_.lease;
    auto made = pathPicker_.make.Execute(args, Move(config));
    if (made && !made.Value()) {
        Log::Error(LogEditorFramework, "The path picker factory returned no element");
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::InvalidArgument);
    }

    return made;
}

Result<ShellExtensionToken>
ShellExtensions::RegisterReferenceViewer(ReferenceViewerExtension&& extension) noexcept {
    if (!extension.show.IsBound()) {
        return Result<ShellExtensionToken>::Failure(ErrorCode::InvalidArgument);
    }

    if (referenceViewerHandle_ != 0) {
        return Result<ShellExtensionToken>::Failure(ErrorCode::AlreadyExists);
    }

    referenceViewer_ = Move(extension);
    referenceViewerHandle_ = nextHandle_++;
    return Result<ShellExtensionToken>::Success(ShellExtensionToken(*this, referenceViewerHandle_));
}

Result<void> ShellExtensions::ShowReferences(Span<const AssetId> assets) noexcept {
    if (!referenceViewer_.show.IsBound()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (assets.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return referenceViewer_.show.Execute(assets);
}

Result<ShellExtensionToken>
ShellExtensions::RegisterFrameExtension(ShellFrameExtension&& extension) noexcept {
    if (extension.owner.IsEmpty() || !extension.update.IsBound()) {
        return Result<ShellExtensionToken>::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 handle = nextHandle_++;
    if (auto pushed = frames_.TryPushBack({.handle = handle, .extension = Move(extension)});
        !pushed) {
        return Result<ShellExtensionToken>::Failure(pushed.Error());
    }

    return Result<ShellExtensionToken>::Success(ShellExtensionToken(*this, handle));
}

void ShellExtensions::TickFrameExtensions() noexcept {
    if (panels_ == nullptr) {
        return;
    }

    for (FrameEntry& entry : frames_) {
        entry.extension.update.Execute();
    }
}

bool ShellExtensions::FrameExtensionsNeedFrames() const noexcept {
    if (panels_ == nullptr) {
        return false;
    }

    for (const FrameEntry& entry : frames_) {
        if (entry.extension.needsFrames.IsBound() && entry.extension.needsFrames.Execute()) {
            return true;
        }
    }

    return false;
}

Result<ShellExtensionToken>
ShellExtensions::RegisterUnsavedWork(UnsavedWorkExtension&& extension) noexcept {
    if (extension.owner.IsEmpty() || !extension.question.IsBound() || !extension.save.IsBound()) {
        return Result<ShellExtensionToken>::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 handle = nextHandle_++;
    if (auto pushed = unsaved_.TryPushBack({.handle = handle, .extension = Move(extension)});
        !pushed) {
        return Result<ShellExtensionToken>::Failure(pushed.Error());
    }

    return Result<ShellExtensionToken>::Success(ShellExtensionToken(*this, handle));
}

Result<ShellExtensionToken>
ShellExtensions::RegisterElementHelp(ElementHelpExtension&& extension) noexcept {
    if (extension.owner.IsEmpty() || !extension.explain.IsBound()) {
        return Result<ShellExtensionToken>::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 handle = nextHandle_++;
    if (auto pushed = elementHelp_.TryPushBack({.handle = handle, .extension = Move(extension)});
        !pushed) {
        return Result<ShellExtensionToken>::Failure(pushed.Error());
    }

    return Result<ShellExtensionToken>::Success(ShellExtensionToken(*this, handle));
}

void ShellExtensions::ExplainElement(const ElementHelpSubject& subject) noexcept {
    if (!elementHelp_.IsEmpty()) {
        elementHelp_[0].extension.explain.Execute(subject);
    }
}

uint64 ShellExtensions::NextUnsavedWork(uint64 after) const noexcept {
    for (const UnsavedEntry& entry : unsaved_) {
        if (entry.handle > after && !entry.extension.question.Execute().IsEmpty()) {
            return entry.handle;
        }
    }

    return 0;
}

const UnsavedWorkExtension* ShellExtensions::FindUnsavedWork(uint64 handle) const noexcept {
    for (const UnsavedEntry& entry : unsaved_) {
        if (entry.handle == handle) {
            return &entry.extension;
        }
    }

    return nullptr;
}

Result<ShellExtensionToken>
ShellExtensions::RegisterTextPicker(TextPickerExtension&& extension) noexcept {
    if (extension.owner.IsEmpty() || !extension.pick.IsBound()) {
        return Result<ShellExtensionToken>::Failure(ErrorCode::InvalidArgument);
    }

    if (textPickerHandle_ != 0) {
        return Result<ShellExtensionToken>::Failure(ErrorCode::AlreadyExists);
    }

    textPicker_ = Move(extension);
    textPickerHandle_ = nextHandle_++;
    return Result<ShellExtensionToken>::Success(ShellExtensionToken(*this, textPickerHandle_));
}

void ShellExtensions::PickText(const TextPick& pick) const noexcept {
    if (!textPicker_.pick.IsBound()) {
        Log::Info(LogEditorFramework, "No panel is registered to translate the picked text");
        return;
    }

    textPicker_.pick.Execute(pick);
}

Result<ShellExtensionToken>
ShellExtensions::RegisterActiveViewport(ActiveViewportExtension&& extension) noexcept {
    if (extension.owner.IsEmpty() || !extension.renderTarget.IsBound()) {
        return Result<ShellExtensionToken>::Failure(ErrorCode::InvalidArgument);
    }

    if (activeViewportHandle_ != 0) {
        return Result<ShellExtensionToken>::Failure(ErrorCode::AlreadyExists);
    }

    activeViewport_ = Move(extension);
    activeViewportHandle_ = nextHandle_++;
    return Result<ShellExtensionToken>::Success(ShellExtensionToken(*this, activeViewportHandle_));
}

ui::UiTextureId ShellExtensions::ActiveViewportTarget() const noexcept {
    return activeViewport_.renderTarget.IsBound() ? activeViewport_.renderTarget.Execute()
                                                  : ui::NoUiTexture;
}

Optional<SceneViewCamera> ShellExtensions::ActiveViewportShownCamera() const noexcept {
    return activeViewport_.shownCamera.IsBound() ? activeViewport_.shownCamera.Execute()
                                                 : Optional<SceneViewCamera>();
}

bool ShellExtensions::ReadActiveViewportCamera(render::ViewDesc& view) const noexcept {
    return activeViewport_.camera.IsBound() && activeViewport_.camera.Execute(view);
}

void ShellExtensions::Release(uint64 handle) noexcept {
    if (handle != 0 &&
        (ReleaseEditor(handle) || ReleaseWindowCommands(handle) || ReleaseThumbnail(handle) ||
         ReleaseCommandlet(handle) || ReleaseTryout(handle))) {
        return;
    }

    for (usize at = 0; handle != 0 && at < frames_.Size(); ++at) {
        if (frames_[at].handle == handle) {
            if (panels_ != nullptr && frames_[at].extension.detach.IsBound()) {
                frames_[at].extension.detach.Execute();
            }

            (void)frames_.TryRemoveAt(at);
            return;
        }
    }

    for (usize at = 0; handle != 0 && at < unsaved_.Size(); ++at) {
        if (unsaved_[at].handle == handle) {
            (void)unsaved_.TryRemoveAt(at);
            return;
        }
    }

    for (usize at = 0; handle != 0 && at < elementHelp_.Size(); ++at) {
        if (elementHelp_[at].handle == handle) {
            (void)elementHelp_.TryRemoveAt(at);
            return;
        }
    }

    for (usize at = 0; handle != 0 && at < preSaves_.Size(); ++at) {
        if (preSaves_[at].handle == handle) {
            // 테이블 등록(토큰)을 먼저 놓고 lease를 놓는다(원소 소멸도 선언 역순이라 같은 순서다).
            preSaves_[at].token.Reset();
            (void)preSaves_.TryRemoveAt(at);
            return;
        }
    }

    for (usize at = 0; handle != 0 && at < inlineEntries_.Size(); ++at) {
        if (inlineEntries_[at].handle == handle) {
            ReleaseInlineInitializer(at);
            return;
        }
    }

    if (handle != 0 && handle == referenceViewerHandle_) {
        referenceViewer_ = {};
        referenceViewerHandle_ = 0;
        return;
    }

    if (handle != 0 && handle == activeViewportHandle_) {
        activeViewport_ = {};
        activeViewportHandle_ = 0;
        return;
    }

    if (handle != 0 && handle == textPickerHandle_) {
        textPicker_ = {};
        textPickerHandle_ = 0;
        return;
    }

    if (handle != 0 && handle == pickerHandle_) {
        picker_ = {};
        pickerHandle_ = 0;
        return;
    }

    if (handle != 0 && handle == pathPickerHandle_) {
        pathPicker_ = {};
        pathPickerHandle_ = 0;
        return;
    }

    if (handle != 0 && handle == detailsHandle_) {
        // 창이 이 공장의 내용을 먼저 놓는다(내용은 lease 사본으로 코드를 보존한다).
        if (detailsListener_ != nullptr) {
            detailsListener_->OnAssetDetailsReleasing();
        }

        details_ = {};
        detailsHandle_ = 0;
        return;
    }

    for (usize at = 0; at < entries_.Size(); ++at) {
        if (entries_[at]->handle != handle) {
            continue;
        }

        // 서랍 내용(모듈 코드)을 모든 자리에서 먼저 놓는다.
        RemoveDrawers(*entries_[at]);
        if (panels_ != nullptr && entries_[at]->published) {
            if (auto removed = panels_->Unregister(entries_[at]->extension.panel.id);
                !removed && removed.Error() != ErrorCode::NotFound) {
                Log::Warning(LogEditorFramework,
                             "Panel extension '{Panel}' could not be unregistered ({Error})",
                             entries_[at]->extension.panel.id, ErrorCodeName(removed.Error()));
            }
        }

        // 항목(그 lease)은 등록부에서 뺀 뒤에 놓는다.
        (void)entries_.TryRemoveAt(at);
        return;
    }

    for (usize at = 0; at < pages_.Size(); ++at) {
        if (pages_[at]->handle != handle) {
            continue;
        }

        // 갤러리가 그 쪽 내용을 놓은 뒤에 항목(그 lease)을 놓는다.
        UniquePtr<PageEntry> removed = Move(pages_[at]);
        (void)pages_.TryRemoveAt(at);
        NotifyGallery();
        return;
    }
}

Result<ShellExtensionToken>
ShellExtensions::RegisterGalleryPage(GalleryPageExtension&& page) noexcept {
    if (page.id.IsEmpty() || page.displayName.IsEmpty() || !page.makeContent.IsBound()) {
        return Result<ShellExtensionToken>::Failure(ErrorCode::InvalidArgument);
    }

    if (FindPage(page.id) != nullptr) {
        return Result<ShellExtensionToken>::Failure(ErrorCode::AlreadyExists);
    }

    auto made = UniquePtr<PageEntry>::TryMake(allocator_);
    if (!made) {
        return Result<ShellExtensionToken>::Failure(made.Error());
    }

    made.Value()->handle = nextHandle_;
    made.Value()->page = Move(page);
    if (auto stored = pages_.TryPushBack(Move(made.Value())); !stored) {
        return Result<ShellExtensionToken>::Failure(stored.Error());
    }

    NotifyGallery();
    return Result<ShellExtensionToken>::Success(ShellExtensionToken(*this, nextHandle_++));
}

ShellExtensions::PageEntry* ShellExtensions::FindPage(StringView id) noexcept {
    for (const UniquePtr<PageEntry>& entry : pages_) {
        if (entry->page.id == id) {
            return entry.Get();
        }
    }

    return nullptr;
}

StringView ShellExtensions::GalleryPageIdAt(usize index) const noexcept {
    return index < pages_.Size() ? pages_[index]->page.id : StringView();
}

const Text& ShellExtensions::GalleryPageNameAt(usize index) const noexcept {
    static const Text None;
    return index < pages_.Size() ? pages_[index]->page.displayName : None;
}

Result<SharedPtr<ui::Element>>
ShellExtensions::MakeGalleryPage(StringView id, const PanelContext& context) noexcept {
    PageEntry* entry = FindPage(id);
    if (entry == nullptr) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotFound);
    }

    return entry->page.makeContent.Execute(context);
}

bool ShellExtensions::RunGalleryPageCheck(StringView id, ui::Element& content,
                                          const PanelSelfCheckContext& context) noexcept {
    PageEntry* entry = FindPage(id);
    if (entry == nullptr) {
        Log::Error(LogEditorFramework,
                   "Shell self-test check failed: gallery page '{Page}' is registered", id);
        return false;
    }

    return !entry->page.selfCheck.IsBound() || entry->page.selfCheck.Execute(content, context);
}

Result<void> ShellExtensions::AddGalleryListener(ShellGalleryListener& listener) noexcept {
    for (const ShellGalleryListener* each : galleryListeners_) {
        if (each == &listener) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return galleryListeners_.TryPushBack(&listener);
}

void ShellExtensions::RemoveGalleryListener(ShellGalleryListener& listener) noexcept {
    for (usize at = 0; at < galleryListeners_.Size(); ++at) {
        if (galleryListeners_[at] == &listener) {
            (void)galleryListeners_.TryRemoveAt(at);
            return;
        }
    }
}

void ShellExtensions::NotifyGallery() noexcept {
    // 알림 중 받는 쪽이 목록을 바꾸지 않는다(갤러리는 쪽 목록만 다시 읽는다).
    for (ShellGalleryListener* listener : galleryListeners_) {
        listener->OnGalleryPagesChanged();
    }
}

} // namespace rocks::editor

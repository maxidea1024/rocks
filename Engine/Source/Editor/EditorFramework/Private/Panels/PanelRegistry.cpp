#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Panels/PanelRegistry.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/PlainLabel.h>

namespace rocks::editor {

namespace {

// 패널이 놓이는 Window 메뉴 묶음 이름이다(독 영역 spawner 묶음).
constexpr StringView PanelGroup = "Panels";
// 패널은 Window 메뉴 목록에 보이고 닫을 수 있다.
constexpr bool PanelListed = true;
constexpr bool PanelClosable = true;
// 옆 칸으로 옮기는 단추 줄 둘레의 여백이다.
constexpr float SideRowGap = 4.0f;

} // namespace

PanelRegistry::PanelRegistry(Allocator& allocator, ui::DockManager& area,
                             PanelLabelFactory&& makeLabel, PanelServices services) noexcept
    : allocator_(allocator), area_(area), makeLabel_(Move(makeLabel)), services_(Move(services)),
      entries_(allocator), spawned_(allocator) {
}

PanelRegistry::Entry* PanelRegistry::Find(StringView id) noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->id.View() == id) {
            return entry.Get();
        }
    }

    return nullptr;
}

const PanelRegistry::Entry* PanelRegistry::Find(StringView id) const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->id.View() == id) {
            return entry.Get();
        }
    }

    return nullptr;
}

Result<void> PanelRegistry::Register(PanelDesc&& desc) noexcept {
    if (desc.id.IsEmpty() || desc.displayName.IsEmpty() || !desc.makeContent.IsBound() ||
        !math::IsFinite(desc.windowSize.x) || !math::IsFinite(desc.windowSize.y) ||
        ((desc.windowSize.x <= 0 || desc.windowSize.y <= 0) &&
         desc.windowSize != PanelEditorWindowSize)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Find(desc.id) != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto made = UniquePtr<Entry>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    Entry& entry = *made.Value();
    Result<void> copied = entry.id.TryAssign(desc.id);
    entry.displayName = Move(desc.displayName);
    entry.toolTip = Move(desc.toolTip);
    if (copied) {
        copied = entry.owner.TryAssign(desc.owner);
    }

    if (!copied) {
        return copied;
    }

    entry.makeContent = Move(desc.makeContent);
    entry.windowSize = desc.windowSize;
    entry.icon = desc.icon;
    entry.side = desc.side;
    entry.menu = desc.menu;
    // 이 id의 spawner가 이미 독 영역에 있으면(뺐다가 다시 등록) 그대로 쓴다.
    const String* spawnedId = nullptr;
    for (const UniquePtr<String>& spawned : spawned_) {
        if (spawned->View() == desc.id) {
            spawnedId = spawned.Get();
            break;
        }
    }

    if (spawnedId == nullptr) {
        auto text = UniquePtr<String>::TryMake(allocator_, allocator_);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        if (auto assigned = text.Value()->TryAssign(desc.id); !assigned) {
            return assigned;
        }

        // spawner는 등록부 중계다(id로 항목을 찾는다 — 뺀 패널은 NotFound). 문자열은 UniquePtr라
        // 주소가 바뀌지 않는다.
        const String* id = text.Value().Get();
        PanelRegistry* registry = this;
        auto registered = area_.RegisterSpawner(
            entry.id.View(), entry.displayName, PanelGroup, ui::DockRole::Panel, PanelListed,
            PanelClosable,
            ui::DockTabSpawner::CreateLambda(
                [registry, id](Allocator& allocator) noexcept -> Result<ui::DockTabViews> {
                    return registry->Spawn(id->View(), allocator);
                }));
        if (!registered) {
            return registered;
        }

        if (auto stored = spawned_.TryPushBack(Move(text.Value())); !stored) {
            // 독 영역은 이미 이 id를 안다 — 다음 등록이 spawner를 다시 올리려다 AlreadyExists가
            // 된다(원인을 남긴다).
            Log::Error(LogEditorFramework,
                       "Panel '{Panel}' spawner could not be recorded ({Error}); registering it "
                       "again fails",
                       desc.id, ErrorCodeName(stored.Error()));
            return stored;
        }
    }

    if (auto set = area_.SetTabIcon(desc.id, desc.icon); !set) {
        Log::Error(LogEditorFramework, "The icon of panel '{Panel}' could not be set ({Error})",
                   desc.id, ErrorCodeName(set.Error()));
        return set;
    }

    return entries_.TryPushBack(Move(made.Value()));
}

Result<ui::DockTabViews> PanelRegistry::Spawn(StringView id, Allocator& allocator) noexcept {
    Entry* entry = Find(id);
    if (entry == nullptr) {
        Log::Warning(LogEditorFramework, "Panel '{Panel}' is no longer registered", id);
        return Result<ui::DockTabViews>::Failure(ErrorCode::NotFound);
    }

    auto header = makeLabel_.IsBound()
                      ? makeLabel_.Execute(entry->TabName(), ui::FontStyle{})
                      : Result<SharedPtr<ui::TextLabel>>::Failure(ErrorCode::NotReady);
    if (!header) {
        Log::Error(LogEditorFramework, "Panel '{Panel}' could not be created ({Error})", id,
                   ErrorCodeName(header.Error()));
        return Result<ui::DockTabViews>::Failure(header.Error());
    }

    // 탭이 좁아지면 이름 끝을 줄인다(UE SDockTab LabelOverflowPolicy 기본값 Ellipsis). 실패해도
    // 탭은 뜬다.
    if (services_.shaper) {
        if (auto shortened = ui::EnableEllipsis(*header.Value(), allocator, services_.shaper,
                                                ui::FontStyle{}.size);
            !shortened) {
            Log::Warning(LogEditorFramework,
                         "The tab name of panel '{Panel}' cannot be shortened ({Error})", id,
                         ErrorCodeName(shortened.Error()));
        }
    }

    // 옆 칸에 열려 있던 내용은 새로 만들지 않고 옮긴다(20.13절 5).
    SharedPtr<ui::Element> moved =
        sideHost_ != nullptr ? sideHost_->TakeFromSide(id) : SharedPtr<ui::Element>();
    // 탭 내용은 등록부가 든 자리다(id는 spawner가 쥔 고정 문자열이다).
    auto content = moved ? Result<SharedPtr<ui::Element>>::Success(Move(moved))
                         : MakeHosted(*entry, allocator, id);
    if (!content) {
        return Result<ui::DockTabViews>::Failure(content.Error());
    }

    entry->header = WeakPtr<ui::TextLabel>(header.Value());
    return Result<ui::DockTabViews>::Success(ui::DockTabViews{header.Value(), content.Value()});
}

Result<SharedPtr<ui::Element>>
PanelRegistry::MakeContent(StringView id, Allocator& allocator, PanelHost* host, StringView panel,
                           const SharedPtr<ui::Element>& barEnd) noexcept {
    Entry* entry = Find(id);
    if (entry == nullptr) {
        Log::Warning(LogEditorFramework, "Panel '{Panel}' is not registered", id);
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotFound);
    }

    return Build(*entry, allocator, host, panel, barEnd);
}

Result<SharedPtr<ui::Element>> PanelRegistry::Build(Entry& entry, Allocator& allocator,
                                                    PanelHost* host, StringView panel,
                                                    const SharedPtr<ui::Element>& barEnd) noexcept {
    const PanelContext context{.allocator = allocator,
                               .shaper = services_.shaper,
                               .assets = services_.assets,
                               .assetEvents = services_.assetEvents,
                               .types = services_.types,
                               .kinds = services_.kinds,
                               .levels = services_.levels,
                               .worldView = services_.worldView,
                               .menus = services_.menus,
                               .commands = services_.commands,
                               .mainFrameCommands = services_.mainFrameCommands,
                               .tryout = services_.tryout,
                               .lighting = services_.lighting,
                               .lightingViews = services_.lightingViews,
                               .navigation = services_.navigation,
                               .notifications = services_.notifications,
                               .assetBrowsing = services_.assetBrowsing,
                               .saving = services_.saving,
                               .settings = services_.settings,
                               .modules = services_.modules,
                               .sourceCode = services_.sourceCode,
                               .sparks = services_.sparks,
                               .messageLogs = services_.messageLogs,
                               .scenes = services_.scenes,
                               .startupProject = services_.startupProject,
                               .levelKeys = services_.levelKeys,
                               .tryoutViewports = services_.tryoutViewports,
                               .thumbnails = services_.thumbnails,
                               .renderer = services_.renderer,
                               .host = host,
                               .panel = panel,
                               .barEnd = barEnd};
    auto content = entry.makeContent.Execute(context);
    if (!content) {
        Log::Error(LogEditorFramework, "Panel '{Panel}' could not be created ({Error})",
                   entry.id.View(), ErrorCodeName(content.Error()));
    }

    return content;
}

StringView PanelRegistry::StableId(StringView id) const noexcept {
    for (const UniquePtr<String>& spawned : spawned_) {
        if (spawned->View() == id) {
            return spawned->View();
        }
    }

    return {};
}

Result<SharedPtr<ui::Element>> PanelRegistry::MakeHosted(Entry& entry, Allocator& allocator,
                                                         StringView id) noexcept {
    SharedPtr<ui::Element> button;
    if (sideHost_ != nullptr && entry.side.IsUsed()) {
        auto made = sideHost_->MakeMoveToSideButton(id);
        if (!made) {
            Log::Error(LogEditorFramework,
                       "The side panel button of '{Panel}' could not be created ({Error})", id,
                       ErrorCodeName(made.Error()));
            return made;
        }

        button = Move(made.Value());
    }

    auto content = Build(entry, allocator, this, id, button);
    if (!content) {
        return content;
    }

    entry.content = WeakPtr<ui::Element>(content.Value());
    if (button && button->Parent() == nullptr) {
        content = AddButtonRow(allocator, id, button, content.Value());
    }

    if (content) {
        entry.hosted = WeakPtr<ui::Element>(content.Value());
    }

    return content;
}

Result<SharedPtr<ui::Element>>
PanelRegistry::AddButtonRow(Allocator& allocator, StringView id,
                            const SharedPtr<ui::Element>& button,
                            const SharedPtr<ui::Element>& content) noexcept {
    auto row = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto column = SharedPtr<ui::VerticalStack>::TryMake(allocator, allocator);
    if (!row || !column) {
        return Result<SharedPtr<ui::Element>>::Failure(!row ? row.Error() : column.Error());
    }

    // 여백도 단추와 함께 사라진다. 단추의 보이기를 읽지 않고 같은 조건을 직접 본다: 부모의 묶음을
    // 자식보다 먼저 평가하고, 접힌 줄의 자식은 평가하지 않아 단추의 값은 지난 것일 수 있다.
    const PanelSideHost* host = sideHost_;
    row.Value()->SetContentAlignment(ui::StackAlignment::End, ui::StackAlignment::Center);
    const Result<void> steps[] = {
        row.Value()->SetStyleBrush(ui::StyleBrush::None()),
        row.Value()->SetPadding({SideRowGap, SideRowGap, SideRowGap, SideRowGap}),
        row.Value()->TryAddChild(button),
        row.Value()->BindVisibility(Delegate<ui::Visibility()>::CreateLambda([host, id]() noexcept {
            return host->IsOpenInSide(id) ? ui::Visibility::Collapsed : ui::Visibility::Visible;
        })),
        column.Value()->TryAddSlot(row.Value(), {}),
        column.Value()->TryAddSlot(content, ui::Fill(1)),
    };
    for (const Result<void>& step : steps) {
        if (!step) {
            return Result<SharedPtr<ui::Element>>::Failure(step.Error());
        }
    }

    return Result<SharedPtr<ui::Element>>::Success(Move(column.Value()));
}

SharedPtr<ui::Element> PanelRegistry::Content(StringView id) const noexcept {
    const Entry* entry = Find(id);
    return entry != nullptr ? entry->content.Lock() : SharedPtr<ui::Element>();
}

Result<void> PanelRegistry::Unregister(StringView id) noexcept {
    usize index = entries_.Size();
    for (usize at = 0; at < entries_.Size(); ++at) {
        if (entries_[at]->id.View() == id) {
            index = at;
            break;
        }
    }

    if (index == entries_.Size()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    ClosePanel(id);
    (void)entries_.TryRemoveAt(index);
    return Result<void>::Success();
}

Result<void> PanelRegistry::Close(StringView id) noexcept {
    if (Find(id) == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (area_.IsOpen(id)) {
        return area_.CloseTab(id);
    }

    if (sideHost_ != nullptr && sideHost_->IsOpenInSide(id)) {
        (void)sideHost_->TakeFromSide(id);
        return Result<void>::Success();
    }

    if (windowHost_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto closed = windowHost_->CloseInWindow(id);
    if (!closed) {
        return Result<void>::Failure(closed.Error());
    }

    return closed.Value() ? Result<void>::Success() : Result<void>::Failure(ErrorCode::NotFound);
}

void PanelRegistry::ClosePanel(StringView id) noexcept {
    if (area_.IsOpen(id)) {
        if (auto closed = area_.CloseTab(id); !closed) {
            Log::Warning(LogEditorFramework, "Panel '{Panel}' could not be closed ({Error})", id,
                         ErrorCodeName(closed.Error()));
        }

        return;
    }

    if (sideHost_ != nullptr && sideHost_->IsOpenInSide(id)) {
        (void)sideHost_->TakeFromSide(id);
        return;
    }

    // 떠 있는 창의 패널은 창 자리가 닫는다(창이 비면 닫힌다 — 20.12절 STD167).
    if (windowHost_ != nullptr) {
        if (auto closed = windowHost_->CloseInWindow(id); !closed) {
            Log::Warning(LogEditorFramework,
                         "Panel '{Panel}' could not be closed in its floating window ({Error})", id,
                         ErrorCodeName(closed.Error()));
        }

        return;
    }

    // 창 자리가 없으면 띄운 패널은 그 창이 닫힐 때까지 남는다(등록이 그 창 영역으로 옮겨 가 주 영역
    // 목록에 없다).
    for (usize at = 0; at < area_.RegisteredCount(); ++at) {
        auto info = area_.TabInfo(at);
        if (info && info.Value().id == id) {
            return;
        }
    }

    Log::Warning(LogEditorFramework,
                 "Panel '{Panel}' is in a floating window and stays open until that window closes",
                 id);
}

Result<void> PanelRegistry::Open(StringView id) noexcept {
    Entry* entry = Find(id);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 옆 칸은 열린 탭과 떠 있는 창 다음이고 닫힌 자리보다 앞이다(20.13절 4).
    const bool isPlaced =
        area_.IsOpen(id) || (windowHost_ != nullptr && windowHost_->IsOpenInWindow(id));
    if (sideHost_ != nullptr && entry->side.IsUsed() && !isPlaced) {
        if (sideHost_->IsOpenInSide(id)) {
            return sideHost_->RevealInSide(id);
        }

        if (sideHost_->PrefersSide(id)) {
            return OpenInSide(*entry, {});
        }
    }

    return OpenInLayout(*entry);
}

Result<void> PanelRegistry::OpenInSide(Entry& entry, SharedPtr<ui::Element> hosted) noexcept {
    const StringView id = StableId(entry.id.View());
    if (!hosted) {
        auto made = MakeHosted(entry, allocator_, id);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        hosted = Move(made.Value());
    }

    auto name = makeLabel_.IsBound()
                    ? makeLabel_.Execute(entry.TabName(), ui::FontStyle{})
                    : Result<SharedPtr<ui::TextLabel>>::Failure(ErrorCode::NotReady);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    // 이름을 바꾸면 이 레이블도 바뀐다(SetTitle).
    entry.header = WeakPtr<ui::TextLabel>(name.Value());
    return sideHost_->OpenInSide(id, entry.side, entry.icon, name.Value(), hosted);
}

Result<void> PanelRegistry::MoveToTab(StringView id) noexcept {
    const Entry* entry = Find(id);
    if (entry == nullptr || sideHost_ == nullptr || !sideHost_->IsOpenInSide(id)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 탭을 만드는 쪽(Spawn)이 옆 칸의 내용을 가져간다.
    sideHost_->SetPrefersSide(id, false);
    auto opened = OpenInLayout(*entry);
    if (!opened) {
        sideHost_->SetPrefersSide(id, true);
    }

    return opened;
}

Result<void> PanelRegistry::MoveToSide(StringView id) noexcept {
    Entry* entry = Find(id);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (sideHost_ == nullptr || !entry->side.IsUsed()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (sideHost_->IsOpenInSide(id)) {
        return sideHost_->RevealInSide(id);
    }

    SharedPtr<ui::Element> hosted;
    if (IsOpen(id)) {
        // 탭이 닫히는 동안 내용을 쥔다.
        hosted = entry->hosted.Lock();
        if (auto closed = Close(id); !closed) {
            return closed;
        }

        // 자리가 아직 놓지 않은 내용은 옮길 수 없다. 새로 만든다.
        if (hosted && hosted->Parent() != nullptr) {
            hosted.Reset();
        }
    }

    sideHost_->SetPrefersSide(id, true);
    return OpenInSide(*entry, Move(hosted));
}

StringView PanelRegistry::FirstSidePanel() const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->side.IsUsed()) {
            return entry->id.View();
        }
    }

    return {};
}

Result<void> PanelRegistry::OpenInLayout(const Entry& entry) noexcept {
    const StringView id = entry.id.View();
    // UE FTabManager::InvokeTab 순서다(20.12절 STD167): 열린 탭 앞으로 → 떠 있는 창의 탭과 창
    // 앞으로 → 닫힌 자리 되살림 → 새 창.
    if (area_.IsOpen(id)) {
        areaRevealer_.ExecuteIfBound();
        return area_.ActivateTab(id);
    }

    if (windowHost_ == nullptr) {
        areaRevealer_.ExecuteIfBound();
        return area_.OpenTab(id);
    }

    auto revealed = windowHost_->RevealInWindow(id);
    if (!revealed || revealed.Value()) {
        return revealed ? Result<void>::Success() : Result<void>::Failure(revealed.Error());
    }

    if (area_.CanRestoreTab(id)) {
        areaRevealer_.ExecuteIfBound();
        return area_.OpenTab(id);
    }

    return windowHost_->OpenInNewWindow(id, entry.windowSize);
}

Result<void> PanelRegistry::OpenWithAttention(StringView id) noexcept {
    if (auto opened = Open(id); !opened) {
        return opened;
    }

    // 옆 칸은 여는 것으로 창과 초점이 온다(깜빡일 탭이 없다).
    if (sideHost_ != nullptr && sideHost_->IsOpenInSide(id)) {
        return Result<void>::Success();
    }

    if (windowHost_ == nullptr) {
        (void)area_.FlashTab(id);
        return Result<void>::Success();
    }

    auto drawn = windowHost_->DrawAttention(id);
    return drawn ? Result<void>::Success() : Result<void>::Failure(drawn.Error());
}

Result<void> PanelRegistry::SetClosedPlace(StringView id, StringView relativeTo, ui::DockSide side,
                                           float share) noexcept {
    if (Find(id) == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return area_.SetClosedPlace(id, relativeTo, side, share);
}

Result<void> PanelRegistry::SetClosedEdge(StringView id, ui::DockSide side, float share) noexcept {
    if (Find(id) == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return area_.SetClosedEdge(id, side, share);
}

Result<void> PanelRegistry::SetTitle(StringView id, Text&& title) noexcept {
    Entry* entry = Find(id);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 열린 탭의 레이블은 만들 때와 같은 양식으로 다시 묶는다.
    if (const SharedPtr<ui::TextLabel> header = entry->header.Lock()) {
        const Text& shown = title.IsEmpty() ? entry->displayName : title;
        if (auto bound = header->BindText(shown, services_.shaper, ui::FontStyle{}); !bound) {
            return bound;
        }
    }

    entry->title = Move(title);
    return Result<void>::Success();
}

Result<void> PanelRegistry::Reveal(StringView panel) noexcept {
    return Open(panel);
}

Result<void> PanelRegistry::Dock(StringView id, StringView relativeTo, ui::DockSide side,
                                 float share) noexcept {
    if (Find(id) == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return area_.Dock(id, relativeTo, side, share);
}

Result<void> PanelRegistry::DockAtEdge(StringView id, ui::DockSide side, float share) noexcept {
    if (Find(id) == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return area_.DockAtEdge(id, side, share);
}

bool PanelRegistry::IsOpen(StringView id) const noexcept {
    return Find(id) != nullptr &&
           (area_.IsOpen(id) || (sideHost_ != nullptr && sideHost_->IsOpenInSide(id)) ||
            (windowHost_ != nullptr && windowHost_->IsOpenInWindow(id)));
}

bool PanelRegistry::IsShown(StringView id) const noexcept {
    return Find(id) != nullptr &&
           (area_.IsActive(id) || (sideHost_ != nullptr && sideHost_->IsOpenInSide(id)));
}

bool PanelRegistry::IsShownInUsedWindow(StringView id) const noexcept {
    if (Find(id) == nullptr) {
        return false;
    }

    if (sideHost_ == nullptr) {
        return area_.IsActive(id);
    }

    return sideHost_->IsShownInUsedWindow(id) ||
           (area_.IsActive(id) && sideHost_->IsMainWindowInUse());
}

bool PanelRegistry::IsRegistered(StringView id) const noexcept {
    return Find(id) != nullptr;
}

void PanelRegistry::CloseOwner(StringView owner) noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->owner.View() == owner && IsOpen(entry->id.View())) {
            ClosePanel(entry->id.View());
        }
    }
}

StringView PanelRegistry::IdAt(usize index) const noexcept {
    return index < entries_.Size() ? entries_[index]->id.View() : StringView();
}

const Text& PanelRegistry::DisplayNameAt(usize index) const noexcept {
    static const Text None;
    return index < entries_.Size() ? entries_[index]->displayName : None;
}

const Text& PanelRegistry::ToolTipAt(usize index) const noexcept {
    static const Text None;
    return index < entries_.Size() ? entries_[index]->toolTip : None;
}

ui::VectorImageKey PanelRegistry::IconAt(usize index) const noexcept {
    return index < entries_.Size() ? entries_[index]->icon : ui::VectorImageKey();
}

PanelMenuPlace PanelRegistry::MenuPlaceAt(usize index) const noexcept {
    return index < entries_.Size() ? entries_[index]->menu : PanelMenuPlace::Hidden;
}

} // namespace rocks::editor

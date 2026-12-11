#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Panels/PanelRegistry.h>

#include <Core/Diagnostics/Log.h>

namespace rocks::editor {

namespace {

// 패널이 놓이는 Window 메뉴 묶음 이름이다(독 영역 spawner 묶음).
constexpr StringView PanelGroup = "Panels";
// 패널은 Window 메뉴 목록에 보이고 닫을 수 있다.
constexpr bool PanelListed = true;
constexpr bool PanelClosable = true;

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
    if (desc.id.IsEmpty() || desc.displayName.IsEmpty() || !desc.makeContent.IsBound()) {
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
    if (copied) {
        copied = entry.owner.TryAssign(desc.owner);
    }

    if (!copied) {
        return copied;
    }

    entry.makeContent = Move(desc.makeContent);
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

    return entries_.TryPushBack(Move(made.Value()));
}

Result<ui::DockTabViews> PanelRegistry::Spawn(StringView id, Allocator& allocator) noexcept {
    Entry* entry = Find(id);
    if (entry == nullptr) {
        Log::Warning(LogEditorFramework, "Panel '{Panel}' is no longer registered", id);
        return Result<ui::DockTabViews>::Failure(ErrorCode::NotFound);
    }

    auto header = makeLabel_.IsBound()
                      ? makeLabel_.Execute(entry->displayName, ui::FontStyle{})
                      : Result<SharedPtr<ui::TextLabel>>::Failure(ErrorCode::NotReady);
    if (!header) {
        Log::Error(LogEditorFramework, "Panel '{Panel}' could not be created ({Error})", id,
                   ErrorCodeName(header.Error()));
        return Result<ui::DockTabViews>::Failure(header.Error());
    }

    // 탭 내용은 등록부가 든 자리다(id는 spawner가 쥔 고정 문자열이다).
    auto content = Build(*entry, allocator, this, id);
    if (!content) {
        return Result<ui::DockTabViews>::Failure(content.Error());
    }

    entry->content = WeakPtr<ui::Element>(content.Value());
    return Result<ui::DockTabViews>::Success(ui::DockTabViews{header.Value(), content.Value()});
}

Result<SharedPtr<ui::Element>> PanelRegistry::MakeContent(StringView id, Allocator& allocator,
                                                          PanelHost* host,
                                                          StringView panel) noexcept {
    Entry* entry = Find(id);
    if (entry == nullptr) {
        Log::Warning(LogEditorFramework, "Panel '{Panel}' is not registered", id);
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotFound);
    }

    return Build(*entry, allocator, host, panel);
}

Result<SharedPtr<ui::Element>> PanelRegistry::Build(Entry& entry, Allocator& allocator,
                                                    PanelHost* host, StringView panel) noexcept {
    const PanelContext context{.allocator = allocator,
                               .shaper = services_.shaper,
                               .assets = services_.assets,
                               .assetEvents = services_.assetEvents,
                               .types = services_.types,
                               .kinds = services_.kinds,
                               .levels = services_.levels,
                               .menus = services_.menus,
                               .commands = services_.commands,
                               .notifications = services_.notifications,
                               .assetBrowsing = services_.assetBrowsing,
                               .settings = services_.settings,
                               .modules = services_.modules,
                               .host = host,
                               .panel = panel};
    auto content = entry.makeContent.Execute(context);
    if (!content) {
        Log::Error(LogEditorFramework, "Panel '{Panel}' could not be created ({Error})",
                   entry.id.View(), ErrorCodeName(content.Error()));
    }

    return content;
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

    // 띄운 패널은 등록이 그 창 영역으로 옮겨 가 주 영역 목록에 없다.
    bool inMainArea = false;
    for (usize at = 0; at < area_.RegisteredCount(); ++at) {
        auto info = area_.TabInfo(at);
        if (info && info.Value().id == id) {
            inMainArea = true;
            break;
        }
    }

    if (!inMainArea) {
        Log::Warning(LogEditorFramework,
                     "Panel '{Panel}' is in a floating window and stays open until that window "
                     "closes",
                     id);
    } else if (area_.IsOpen(id)) {
        if (auto closed = area_.CloseTab(id); !closed) {
            Log::Warning(LogEditorFramework, "Panel '{Panel}' could not be closed ({Error})", id,
                         ErrorCodeName(closed.Error()));
        }
    }

    (void)entries_.TryRemoveAt(index);
    return Result<void>::Success();
}

Result<void> PanelRegistry::Open(StringView id) noexcept {
    if (Find(id) == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return area_.OpenTab(id);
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
    return Find(id) != nullptr && area_.IsOpen(id);
}

bool PanelRegistry::IsRegistered(StringView id) const noexcept {
    return Find(id) != nullptr;
}

void PanelRegistry::CloseOwner(StringView owner) noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->owner.View() != owner || !area_.IsOpen(entry->id.View())) {
            continue;
        }

        if (auto closed = area_.CloseTab(entry->id.View()); !closed) {
            Log::Warning(LogEditorFramework, "Panel '{Panel}' could not be closed ({Error})",
                         entry->id.View(), ErrorCodeName(closed.Error()));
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

} // namespace rocks::editor

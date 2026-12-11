#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Panels/PanelRegistry.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/TextContext.h>

namespace rocks::editor {

namespace {

// 패널이 놓이는 Window 메뉴 묶음 이름이다(독 영역 spawner 묶음).
constexpr StringView PanelGroup = "Panels";
// 패널은 Window 메뉴 목록에 보이고 닫을 수 있다.
constexpr bool PanelListed = true;
constexpr bool PanelClosable = true;

// 독 영역 spawner 이름(독 자신의 목록·떠 있는 창 제목 — 아직 글자)을 셸 문맥으로 푼다(Docs/Design/
// Localization 9.2c절 LZ2c2 — 탭 등록이 Text를 받는 LZ2d에서 지운다). 해석 실패는 Error 로그와
// 원문 패턴이고 할당 실패만 오류다(ResolveDisplayText와 같은 규칙).
Result<void> ResolveSpawnerName(StringView id, const Text& name, const TextContextSnapshot& context,
                                String& out) noexcept {
    auto resolved = ResolveText(name, context);
    if (resolved) {
        out = Move(resolved.Value().value);
        return Result<void>::Success();
    }

    if (resolved.Error() == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(resolved.Error());
    }

    Log::Error(LogEditorFramework,
               "Panel '{Panel}' name could not be resolved ({Error}); showing the source text", id,
               ErrorCodeName(resolved.Error()));
    return out.TryAssign(name.SourcePattern());
}

} // namespace

PanelRegistry::PanelRegistry(Allocator& allocator, ui::DockManager& area,
                             const TextContextSnapshot& context, PanelLabelFactory&& makeLabel,
                             PanelServices services) noexcept
    : allocator_(allocator), area_(area), context_(context), makeLabel_(Move(makeLabel)),
      services_(Move(services)), entries_(allocator), spawned_(allocator) {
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

        String spawnerName(allocator_);
        if (auto named = ResolveSpawnerName(desc.id, entry.displayName, context_, spawnerName);
            !named) {
            return named;
        }

        // spawner는 등록부 중계다(id로 항목을 찾는다 — 뺀 패널은 NotFound). 문자열은 UniquePtr라
        // 주소가 바뀌지 않는다.
        const String* id = text.Value().Get();
        PanelRegistry* registry = this;
        auto registered = area_.RegisterSpawner(
            entry.id.View(), spawnerName.View(), PanelGroup, ui::DockRole::Panel, PanelListed,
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
    const PanelContext context{.allocator = allocator,
                               .shaper = services_.shaper,
                               .texts = context_,
                               .assets = services_.assets,
                               .assetEvents = services_.assetEvents,
                               .types = services_.types,
                               .openers = services_.openers,
                               .levels = services_.levels,
                               .menus = services_.menus,
                               .commands = services_.commands,
                               .notifications = services_.notifications,
                               .assetBrowsing = services_.assetBrowsing,
                               .settings = services_.settings,
                               .modules = services_.modules};
    auto content = entry->makeContent.Execute(context);
    if (!header || !content) {
        const ErrorCode error = !header ? header.Error() : content.Error();
        Log::Error(LogEditorFramework, "Panel '{Panel}' could not be created ({Error})", id,
                   ErrorCodeName(error));
        return Result<ui::DockTabViews>::Failure(error);
    }

    entry->content = WeakPtr<ui::Element>(content.Value());
    return Result<ui::DockTabViews>::Success(ui::DockTabViews{header.Value(), content.Value()});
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

Result<void> PanelRegistry::Dock(StringView id, StringView relativeTo, ui::DockSide side,
                                 float share) noexcept {
    if (Find(id) == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return area_.Dock(id, relativeTo, side, share);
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

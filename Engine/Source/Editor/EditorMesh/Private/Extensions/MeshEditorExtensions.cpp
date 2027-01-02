#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshEditorExtensions.h"

#include "../EditorMeshLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <ToolElements/Docking/DockManager.h>

namespace rocks::editor {

namespace mesh_editor_extensions_file {

// docks에 등록된 탭의 id를 out에 모은다.
Result<void> CollectTabs(Allocator& allocator, const ui::DockManager& docks,
                         Array<String>& out) noexcept {
    for (usize index = 0; index < docks.RegisteredCount(); ++index) {
        auto info = docks.TabInfo(index);
        if (!info) {
            return Result<void>::Failure(info.Error());
        }

        String id(allocator);
        if (auto copied = id.TryAssign(info.Value().id); !copied) {
            return copied;
        }

        if (auto added = out.TryPushBack(Move(id)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace mesh_editor_extensions_file

using namespace mesh_editor_extensions_file;

MeshEditorExtensions::MeshEditorExtensions(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator) {
}

MeshEditorExtensions::~MeshEditorExtensions() noexcept {
    Release();
}

Result<void> MeshEditorExtensions::Add(uint64 handle, ModuleLease lease,
                                       UniquePtr<MeshEditorHost>&& host,
                                       UniquePtr<MeshEditorExtension>&& extension,
                                       ui::DockManager* docks) noexcept {
    auto made = UniquePtr<Entry>::TryMake(allocator_, allocator_);
    if (!made) {
        // 확장은 자기 host를 쓰면서 부서진다.
        extension.Reset();
        host.Reset();
        return Result<void>::Failure(made.Error());
    }

    Entry& entry = *made.Value();
    entry.lease = Move(lease);
    entry.handle = handle;
    entry.host = Move(host);
    entry.extension = Move(extension);
    if (docks != nullptr) {
        Array<String> before(allocator_);
        if (auto listed = CollectTabs(allocator_, *docks, before); !listed) {
            return listed;
        }

        Result<void> registered = entry.extension->RegisterTabs(*docks);
        // 도중에 실패했어도 이미 더한 것은 뺀다.
        Result<void> found = FindAddedTabs(*docks, before.View(), entry);
        if (!registered || !found) {
            RemoveTabs(entry, *docks);
            return registered ? Move(found) : Move(registered);
        }
    }

    if (auto added = entries_.TryReserve(entries_.Size() + 1); !added) {
        if (docks != nullptr) {
            RemoveTabs(entry, *docks);
        }

        return added;
    }

    return entries_.TryPushBack(Move(made.Value()));
}

Result<void> MeshEditorExtensions::FindAddedTabs(const ui::DockManager& docks,
                                                 Span<const String> before,
                                                 Entry& entry) const noexcept {
    Array<String> after(allocator_);
    if (auto listed = CollectTabs(allocator_, docks, after); !listed) {
        return listed;
    }

    for (String& id : after) {
        bool known = false;
        for (const String& old : before) {
            known = known || old.View() == id.View();
        }

        if (known) {
            continue;
        }

        if (auto added = entry.tabs.TryPushBack(Move(id)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void MeshEditorExtensions::RemoveTabs(Entry& entry, ui::DockManager& docks) noexcept {
    for (const String& tab : entry.tabs) {
        if (auto removed = docks.UnregisterInGroup(tab.View()); !removed) {
            Log::Warning(LogEditorMesh,
                         "The tab {Tab} of a mesh editor extension could not be removed ({Error})",
                         tab.View(), ErrorCodeName(removed.Error()));
        }
    }

    entry.tabs.Clear();
}

void MeshEditorExtensions::Remove(uint64 handle, ui::DockManager* docks) noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index]->handle != handle) {
            continue;
        }

        // 부서지는 동안의 물음이 이 확장에 닿지 않게 목록에서 먼저 뺀다.
        const UniquePtr<Entry> removed = Move(entries_[index]);
        (void)entries_.TryRemoveAt(index, 1);
        if (docks != nullptr) {
            RemoveTabs(*removed, *docks);
        }

        return;
    }
}

void MeshEditorExtensions::Release() noexcept {
    while (!entries_.IsEmpty()) {
        const UniquePtr<Entry> removed = Move(entries_[entries_.Size() - 1]);
        (void)entries_.TryRemoveAt(entries_.Size() - 1, 1);
    }
}

EditorPreviewViewportTool* MeshEditorExtensions::ViewportTool() const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (EditorPreviewViewportTool* const tool = entry->extension->ViewportTool()) {
            return tool;
        }
    }

    return nullptr;
}

void MeshEditorExtensions::Tick(double seconds) noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        entry->extension->Tick(seconds);
    }
}

bool MeshEditorExtensions::NeedsTick() const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->extension->NeedsTick()) {
            return true;
        }
    }

    return false;
}

bool MeshEditorExtensions::IsToolActive() const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->extension->IsToolActive()) {
            return true;
        }
    }

    return false;
}

bool MeshEditorExtensions::HasUnapplied() const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->extension->HasUnapplied()) {
            return true;
        }
    }

    return false;
}

Result<void> MeshEditorExtensions::BeforeMeshEdit(StringView command) noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (auto ready = entry->extension->BeforeMeshEdit(); !ready) {
            Log::Warning(LogEditorMesh,
                         "{Command} was not run because the edited mesh could not be applied "
                         "first ({Error})",
                         command, ErrorCodeName(ready.Error()));
            return ready;
        }
    }

    return Result<void>::Success();
}

Result<void> MeshEditorExtensions::BeforeSave() noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        auto ready = entries_[index]->extension->BeforeSave();
        if (ready) {
            continue;
        }

        for (usize undone = 0; undone < index; ++undone) {
            entries_[undone]->extension->AfterSave();
        }

        return ready;
    }

    return Result<void>::Success();
}

void MeshEditorExtensions::AfterSave() noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        entry->extension->AfterSave();
    }
}

Result<void> MeshEditorExtensions::ApplyBeforeClose() noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (!entry->extension->HasUnapplied()) {
            continue;
        }

        if (auto applied = entry->extension->ApplyBeforeClose(); !applied) {
            return applied;
        }
    }

    return Result<void>::Success();
}

bool MeshEditorExtensions::SelfCheck(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    for (const UniquePtr<Entry>& entry : entries_) {
        passed = entry->extension->SelfCheck(context) && passed;
    }

    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

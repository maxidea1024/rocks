#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/ShellExtensions.h>

#include <Core/Diagnostics/Log.h>

namespace rocks::editor {

ShellExtensions::ShellExtensions(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator) {
}

ShellExtensions::~ShellExtensions() noexcept {
    // 토큰은 이 객체보다 먼저 놓여야 한다(기능 모듈이 셸 모듈보다 먼저 내려간다).
    if (!entries_.IsEmpty()) {
        Log::Error(LogEditorFramework,
                   "The shell extension registry is destroyed with {Count} panel extension(s) "
                   "still registered",
                   entries_.Size());
    }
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

Result<ShellExtensionToken> ShellExtensions::RegisterPanel(PanelExtension&& extension) noexcept {
    const PanelDesc& panel = extension.panel;
    if (panel.id.IsEmpty() || panel.displayName.key.IsEmpty() || !panel.makeContent.IsBound()) {
        return Result<ShellExtensionToken>::Failure(ErrorCode::InvalidArgument);
    }

    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->extension.panel.id == panel.id) {
            return Result<ShellExtensionToken>::Failure(ErrorCode::AlreadyExists);
        }
    }

    auto made = UniquePtr<Entry>::TryMake(allocator_);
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
                   .displayName = panel.displayName,
                   .owner = panel.owner,
                   .makeContent = PanelContentFactory::CreateLambda(
                       [extensions, handle](
                           const PanelContext& context) noexcept -> Result<SharedPtr<ui::Element>> {
                           Entry* found = extensions->FindHandle(handle);
                           if (found == nullptr) {
                               return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotFound);
                           }

                           return found->extension.panel.makeContent.Execute(context);
                       })};
    if (auto registered = panels_->Register(Move(desc)); !registered) {
        Log::Error(LogEditorFramework,
                   "Panel extension '{Panel}' could not be registered ({Error})", panel.id,
                   ErrorCodeName(registered.Error()));
        return registered;
    }

    const PanelPlacement& placement = entry.extension.placement;
    Result<void> placed = Result<void>::Success();
    if (!placement.relativeTo.IsEmpty() && panels_->IsOpen(placement.relativeTo)) {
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

void ShellExtensions::Attach(PanelRegistry& panels) noexcept {
    panels_ = &panels;
    for (const UniquePtr<Entry>& entry : entries_) {
        // 실패 원인은 Publish가 Error로 남겼다 — 그 확장만 빠진다.
        (void)Publish(*entry);
    }
}

void ShellExtensions::Detach() noexcept {
    panels_ = nullptr;
}

bool ShellExtensions::RunSelfChecks(ui::DockManager& area) noexcept {
    if (panels_ == nullptr) {
        Log::Error(LogEditorFramework, "Shell extension self-checks ran without a panel registry");
        return false;
    }

    bool passed = true;
    for (const UniquePtr<Entry>& entry : entries_) {
        const StringView id = entry->extension.panel.id;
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

        if (entry->extension.selfCheck.IsBound() && !entry->extension.selfCheck.Execute(*content)) {
            passed = false;
        }
    }

    return passed;
}

void ShellExtensions::Release(uint64 handle) noexcept {
    for (usize at = 0; at < entries_.Size(); ++at) {
        if (entries_[at]->handle != handle) {
            continue;
        }

        if (panels_ != nullptr) {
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
}

} // namespace rocks::editor

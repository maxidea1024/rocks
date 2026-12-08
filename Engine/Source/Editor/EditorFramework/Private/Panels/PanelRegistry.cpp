#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Panels/PanelRegistry.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/LocalizedTextDesc.h>

namespace rocks::editor {

namespace {

// 패널이 놓이는 Window 메뉴 묶음 이름이다(독 영역 spawner 묶음).
constexpr StringView PanelGroup = "Panels";
// 패널은 Window 메뉴 목록에 보이고 닫을 수 있다.
constexpr bool PanelListed = true;
constexpr bool PanelClosable = true;

} // namespace

PanelRegistry::PanelRegistry(Allocator& allocator, ui::DockManager& area,
                             const TextContextSnapshot& context,
                             PanelLabelFactory&& makeLabel) noexcept
    : allocator_(allocator), area_(area), context_(context), makeLabel_(Move(makeLabel)),
      entries_(allocator) {
}

Result<void> PanelRegistry::Register(PanelDesc&& desc) noexcept {
    if (desc.id.IsEmpty() || desc.displayName.key.IsEmpty() || !desc.makeContent.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->id.View() == desc.id) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    auto made = UniquePtr<Entry>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    Entry& entry = *made.Value();
    Result<void> copied = entry.id.TryAssign(desc.id);
    if (copied) {
        auto resolved = ResolveLocalizedText(desc.displayName, context_);
        if (!resolved) {
            Log::Error(LogEditorFramework, "Panel '{Panel}' name could not be resolved ({Error})",
                       desc.id, ErrorCodeName(resolved.Error()));
            return Result<void>::Failure(resolved.Error());
        }

        entry.displayName = Move(resolved.Value());
    }

    if (copied) {
        copied = entry.owner.TryAssign(desc.owner);
    }

    if (!copied) {
        return copied;
    }

    entry.makeContent = Move(desc.makeContent);
    if (auto stored = entries_.TryPushBack(Move(made.Value())); !stored) {
        return stored;
    }

    // 탭을 처음 열 때 머리 글자와 내용을 만든다(Entry는 UniquePtr라 주소가 바뀌지 않는다).
    Entry* source = &entry;
    PanelLabelFactory* labels = &makeLabel_;
    auto registered = area_.RegisterSpawner(
        entry.id.View(), entry.displayName.View(), PanelGroup, ui::DockRole::Panel, PanelListed,
        PanelClosable,
        ui::DockTabSpawner::CreateLambda(
            [source, labels](Allocator& allocator) noexcept -> Result<ui::DockTabViews> {
                auto header = labels->IsBound()
                                  ? labels->Execute(source->displayName.View(), ui::FontStyle{})
                                  : Result<SharedPtr<ui::TextLabel>>::Failure(ErrorCode::NotReady);
                auto content = source->makeContent.Execute(allocator);
                if (!header || !content) {
                    const ErrorCode error = !header ? header.Error() : content.Error();
                    Log::Error(LogEditorFramework, "Panel '{Panel}' could not be created ({Error})",
                               source->id.View(), ErrorCodeName(error));
                    return Result<ui::DockTabViews>::Failure(error);
                }

                return Result<ui::DockTabViews>::Success(
                    ui::DockTabViews{header.Value(), content.Value()});
            }));
    if (!registered) {
        (void)entries_.TryPopBack();
        return registered;
    }

    return Result<void>::Success();
}

Result<void> PanelRegistry::Open(StringView id) noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->id.View() == id) {
            return area_.OpenTab(id);
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> PanelRegistry::Dock(StringView id, StringView relativeTo, ui::DockSide side,
                                 float share) noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->id.View() == id) {
            return area_.Dock(id, relativeTo, side, share);
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

bool PanelRegistry::IsOpen(StringView id) const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->id.View() == id) {
            return area_.IsOpen(id);
        }
    }

    return false;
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

StringView PanelRegistry::DisplayNameAt(usize index) const noexcept {
    return index < entries_.Size() ? entries_[index]->displayName.View() : StringView();
}

} // namespace rocks::editor

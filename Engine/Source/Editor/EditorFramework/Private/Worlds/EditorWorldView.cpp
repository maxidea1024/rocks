#include <EditorFramework/Worlds/EditorWorldView.h>

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/EditorFrameworkLog.h>

namespace rocks::editor {

EditorWorldView::EditorWorldView(Allocator& allocator, EditorWorldSource& editor,
                                 EditorWorldSource& tryout) noexcept
    : EditorWorldSource(allocator), editor_(editor), tryout_(tryout), current_(&editor) {
}

EditorWorldView::~EditorWorldView() {
    if (initialized_) {
        editor_.RemoveListener(*this);
        tryout_.RemoveListener(*this);
    }
}

Result<void> EditorWorldView::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto added = editor_.AddListener(*this); !added) {
        return added;
    }

    if (auto added = tryout_.AddListener(*this); !added) {
        editor_.RemoveListener(*this);
        return added;
    }

    initialized_ = true;
    current_ = &Pick();
    return Result<void>::Success();
}

void EditorWorldView::Choose(EditorWorldChoice choice) noexcept {
    if (choice == EditorWorldChoice::Tryout && !tryout_.IsOpen()) {
        return;
    }

    choice_ = choice;
    if (EditorWorldSource& next = Pick(); &next != current_) {
        Show(next);
    }
}

EditorWorldSource& EditorWorldView::Pick() const noexcept {
    if (choice_ == EditorWorldChoice::TryoutOnly) {
        return tryout_;
    }

    return choice_ != EditorWorldChoice::Editor && tryout_.IsOpen() ? tryout_ : editor_;
}

void EditorWorldView::Show(EditorWorldSource& next) noexcept {
    if (!releasing_) {
        NotifyWorldReleasing();
        // 패널이 버린 끌기를 취소한다(EditorWorldSourceListener::OnWorldReleasing의 약속).
        if (const WorldDocument* document = current_->Document(); document != nullptr) {
            if (auto canceled = current_->Commands().CancelDocumentDrags(document->Id());
                !canceled) {
                Log::Warning(LogEditorFramework,
                             "Open drags on the hidden World could not be cancelled ({Error})",
                             ErrorCodeName(canceled.Error()));
            }
        }
    }

    releasing_ = false;
    current_ = &next;
    ++generation_;
    NotifyWorldChanged();
}

void EditorWorldView::OnWorldReleasing(EditorWorldSource& source) noexcept {
    if (&source == current_) {
        releasing_ = true;
        NotifyWorldReleasing();
    }
}

void EditorWorldView::OnWorldChanged(EditorWorldSource& source) noexcept {
    // 고정한 Tryout이 끝나면 다음 Tryout은 저절로 보인다(UE는 고른 World가 사라지면 Auto다).
    if (choice_ == EditorWorldChoice::Tryout && !tryout_.IsOpen()) {
        choice_ = EditorWorldChoice::Auto;
    }

    if (EditorWorldSource& next = Pick(); &next != current_ || &source == current_) {
        // 보던 소스의 World가 새로 열렸으면 놓는다는 알림이 앞서 없었어도 된다.
        releasing_ = releasing_ || &next == current_;
        Show(next);
    }
}

void EditorWorldView::OnFrameRequested(EditorWorldSource& source,
                                       Span<const ObjectHandle> objects) noexcept {
    if (&source == current_) {
        EditorWorldSource::RequestFrame(objects);
    }
}

void EditorWorldView::OnWorldAdvanced(EditorWorldSource& source, bool structureChanged) noexcept {
    if (&source == current_) {
        NotifyWorldAdvanced(structureChanged);
    }
}

} // namespace rocks::editor

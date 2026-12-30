#include <EditorFramework/Worlds/EditorWorldView.h>

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/EditorFrameworkLog.h>

namespace rocks::editor {

EditorWorldView::EditorWorldView(Allocator& allocator, EditorWorldSource& editor,
                                 EditorWorldSource& tryout) noexcept
    : EditorWorldSource(allocator), editor_(editor), tryout_(tryout), others_(allocator),
      current_(&editor) {
}

EditorWorldView::~EditorWorldView() {
    if (initialized_) {
        editor_.RemoveListener(*this);
        for (usize player = 0; player < TryoutCount(); ++player) {
            TryoutSourceAt(player).RemoveListener(*this);
        }
    }
}

Result<void> EditorWorldView::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto added = editor_.AddListener(*this); !added) {
        return added;
    }

    for (usize player = 0; player < TryoutCount(); ++player) {
        auto added = TryoutSourceAt(player).AddListener(*this);
        if (added) {
            continue;
        }

        while (player > 0) {
            TryoutSourceAt(--player).RemoveListener(*this);
        }

        editor_.RemoveListener(*this);
        return added;
    }

    initialized_ = true;
    current_ = &Pick();
    return Result<void>::Success();
}

Result<void> EditorWorldView::AddTryout(EditorWorldSource& tryout) noexcept {
    for (usize player = 0; player < TryoutCount(); ++player) {
        if (&TryoutSourceAt(player) == &tryout) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    if (auto added = others_.TryPushBack(&tryout); !added) {
        return added;
    }

    if (!initialized_) {
        return Result<void>::Success();
    }

    auto listening = tryout.AddListener(*this);
    if (!listening) {
        (void)others_.TryPopBack();
    }

    return listening;
}

usize EditorWorldView::ShownPlayer() const noexcept {
    for (usize player = 0; player < TryoutCount(); ++player) {
        if (&TryoutSourceAt(player) == current_) {
            return player;
        }
    }

    return 0;
}

void EditorWorldView::Choose(EditorWorldChoice choice, usize player) noexcept {
    if (choice == EditorWorldChoice::Tryout) {
        if (player >= TryoutCount() || !TryoutSourceAt(player).IsOpen()) {
            return;
        }

        chosenPlayer_ = player;
    }

    choice_ = choice;
    if (EditorWorldSource& next = Pick(); &next != current_) {
        Show(next);
    }
}

EditorWorldSource& EditorWorldView::Pick() const noexcept {
    switch (choice_) {
    case EditorWorldChoice::Editor:
        return editor_;
    case EditorWorldChoice::Tryout:
        return TryoutSourceAt(chosenPlayer_);
    case EditorWorldChoice::TryoutOnly:
        return tryout_;
    case EditorWorldChoice::Auto:
        break;
    }

    return tryout_.IsOpen() ? tryout_ : editor_;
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
    // 고정한 Tryout이 끝나면 다음 Tryout은 저절로 보인다(UE는 고른 World가 사라지면 Auto다). 다른
    // 게임의 알림에는 풀지 않는다. 고른 게임이 다음 맵으로 옮겨 가는 사이일 수 있다.
    if (choice_ == EditorWorldChoice::Tryout && &source == &TryoutSourceAt(chosenPlayer_) &&
        !source.IsOpen()) {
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

void EditorWorldView::OnInspectRequested(EditorWorldSource& source,
                                         Span<const ObjectHandle> objects) noexcept {
    if (&source == current_) {
        EditorWorldSource::RequestInspect(objects);
    }
}

void EditorWorldView::OnWorldAdvanced(EditorWorldSource& source, bool structureChanged) noexcept {
    if (&source == current_) {
        NotifyWorldAdvanced(structureChanged);
    }
}

} // namespace rocks::editor

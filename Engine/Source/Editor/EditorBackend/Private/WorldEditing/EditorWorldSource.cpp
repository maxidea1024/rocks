#include <EditorBackend/WorldEditing/EditorWorldSource.h>

#include <EditorBackend/WorldEditing/WorldDocument.h>

namespace rocks::editor {

EditorWorldSource::EditorWorldSource(Allocator& allocator) noexcept : worldListeners_(allocator) {
}

Result<void> EditorWorldSource::AddListener(EditorWorldSourceListener& listener) noexcept {
    for (const EditorWorldSourceListener* existing : worldListeners_) {
        if (existing == &listener) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return worldListeners_.TryPushBack(&listener);
}

void EditorWorldSource::RemoveListener(EditorWorldSourceListener& listener) noexcept {
    for (usize at = 0; at < worldListeners_.Size(); ++at) {
        if (worldListeners_[at] == &listener) {
            (void)worldListeners_.TryRemoveAt(at);
            return;
        }
    }
}

void EditorWorldSource::RequestFrame(Span<const ObjectHandle> objects) noexcept {
    if (!IsOpen()) {
        return;
    }

    for (usize at = 0; at < worldListeners_.Size(); ++at) {
        worldListeners_[at]->OnFrameRequested(*this, objects);
    }
}

void EditorWorldSource::RequestFrameSelection() noexcept {
    if (const WorldDocument* document = Document(); document != nullptr) {
        RequestFrame(document->Selection().Elements());
    }
}

void EditorWorldSource::RequestInspect(Span<const ObjectHandle> objects) noexcept {
    if (!IsOpen()) {
        return;
    }

    for (usize at = 0; at < worldListeners_.Size(); ++at) {
        worldListeners_[at]->OnInspectRequested(*this, objects);
    }
}

void EditorWorldSource::NotifyWorldReleasing() noexcept {
    for (usize at = 0; at < worldListeners_.Size(); ++at) {
        worldListeners_[at]->OnWorldReleasing(*this);
    }
}

void EditorWorldSource::NotifyWorldChanged() noexcept {
    for (usize at = 0; at < worldListeners_.Size(); ++at) {
        worldListeners_[at]->OnWorldChanged(*this);
    }
}

void EditorWorldSource::NotifyWorldAdvanced(bool structureChanged) noexcept {
    for (usize at = 0; at < worldListeners_.Size(); ++at) {
        worldListeners_[at]->OnWorldAdvanced(*this, structureChanged);
    }
}

} // namespace rocks::editor

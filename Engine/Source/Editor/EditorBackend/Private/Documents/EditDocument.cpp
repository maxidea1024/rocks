#include <EditorBackend/Documents/EditDocument.h>

#include <EditorBackend/EditorBackendLog.h>

#include <Core/Diagnostics/Log.h>

namespace rocks::editor {

EditDocument::EditDocument(Allocator& allocator, RegistryEditing& editing) noexcept
    : editing_(editing), listeners_(allocator) {
}

EditDocument::~EditDocument() {
    if (id_.IsValid()) {
        Log::Error(LogEditorBackend,
                   "Edit document #{Id} is destroyed while still registered; unregister it first",
                   id_.value);
    }

    Stop();
}

Result<void> EditDocument::Start() noexcept {
    if (started_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto added = editing_.Observers().Add(*this); !added) {
        return added;
    }

    if (auto listened = editing_.History().AddListener(*this); !listened) {
        editing_.Observers().Remove(*this);
        return listened;
    }

    started_ = true;
    return Result<void>::Success();
}

void EditDocument::Stop() noexcept {
    if (!started_) {
        return;
    }

    editing_.History().RemoveListener(*this);
    editing_.Observers().Remove(*this);
    started_ = false;
}

Result<void> EditDocument::AddListener(DocumentListener& listener) noexcept {
    for (const DocumentListener* each : listeners_) {
        if (each == &listener) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return listeners_.TryPushBack(&listener);
}

void EditDocument::RemoveListener(DocumentListener& listener) noexcept {
    for (usize index = 0; index < listeners_.Size(); ++index) {
        if (listeners_[index] != &listener) {
            continue;
        }

        // 발행 중이면 자리를 비워 두고 발행이 끝난 뒤 지운다(뒤 구독자의 색인이 밀리지 않게).
        if (emitting_ > 0) {
            listeners_[index] = nullptr;
            listenerRemoved_ = true;
        } else {
            (void)listeners_.TryRemoveAt(index, 1);
        }

        return;
    }
}

void EditDocument::OnBeforeEdit(const EditBatch& batch) noexcept {
    (void)batch;
}

void EditDocument::OnAfterEdit(const EditBatch& batch) noexcept {
    for (const EditObjectResult& result : batch.results) {
        if (result.changed && Contains(result.object)) {
            Bump();
            return;
        }
    }
}

void EditDocument::OnEditCancelled(const EditBatch& batch) noexcept {
    // 끌기 취소는 시작 값을 되쓴다. BeforeEdit 실패의 취소는 쓰지 않았지만 둘을 가르지 않는다(한
    // 번 더 오를 뿐이다).
    for (const ObjectHandle object : batch.objects) {
        if (Contains(object)) {
            Bump();
            return;
        }
    }
}

void EditDocument::OnUndoApplied(const EditBatch& batch) noexcept {
    for (const EditObjectResult& result : batch.results) {
        if (result.write != EditWriteState::NotWritten && Contains(result.object)) {
            Bump();
            return;
        }
    }
}

void EditDocument::OnTransactionEvent(const TransactionEvent& event) noexcept {
    if (event.contentChanged) {
        Bump();
    }
}

void EditDocument::Bump() noexcept {
    ++revision_;
    // 발행 중 추가된 구독자는 이번 발행을 받지 않는다.
    const usize count = listeners_.Size();
    ++emitting_;
    for (usize index = 0; index < count; ++index) {
        if (DocumentListener* listener = listeners_[index]) {
            listener->OnRevisionChanged(*this, revision_);
        }
    }

    if (--emitting_ == 0 && listenerRemoved_) {
        listenerRemoved_ = false;
        for (usize index = listeners_.Size(); index > 0; --index) {
            if (listeners_[index - 1] == nullptr) {
                (void)listeners_.TryRemoveAt(index - 1, 1);
            }
        }
    }
}

EditDocuments::EditDocuments(Allocator& allocator) noexcept : documents_(allocator) {
}

EditDocuments::~EditDocuments() {
    for (EditDocument* document : documents_) {
        document->id_ = {};
    }
}

Result<DocumentId> EditDocuments::Register(EditDocument& document) noexcept {
    if (document.id_.IsValid()) {
        return Result<DocumentId>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto pushed = documents_.TryPushBack(&document); !pushed) {
        return Result<DocumentId>::Failure(pushed.Error());
    }

    document.id_ = DocumentId{nextId_++};
    return Result<DocumentId>::Success(document.id_);
}

void EditDocuments::Unregister(EditDocument& document) noexcept {
    for (usize index = 0; index < documents_.Size(); ++index) {
        if (documents_[index] == &document) {
            (void)documents_.TryRemoveAt(index, 1);
            document.id_ = {};
            return;
        }
    }
}

EditDocument* EditDocuments::Find(DocumentId id) const noexcept {
    if (!id.IsValid()) {
        return nullptr;
    }

    for (EditDocument* document : documents_) {
        if (document->id_ == id) {
            return document;
        }
    }

    return nullptr;
}

} // namespace rocks::editor

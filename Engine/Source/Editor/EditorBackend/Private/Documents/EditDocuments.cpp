#include <EditorBackend/Documents/EditDocuments.h>

namespace rocks::editor {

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

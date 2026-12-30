#pragma once

#include <Core/Containers/Array.h>
#include <EditorBackend/Documents/EditDocument.h>

namespace rocks::editor {

// 열린 문서 표다(18.3절). 등록이 DocumentId를 주고 명령이 번호로 문서를 찾는다. 등록한 문서는
// 해제 전에 Unregister해야 한다. 소유 스레드 전용이다.
class ROCKS_EDITORBACKEND_API EditDocuments {
public:
    explicit EditDocuments(Allocator& allocator) noexcept;
    ~EditDocuments();

    EditDocuments(const EditDocuments&) = delete;
    EditDocuments& operator=(const EditDocuments&) = delete;

    // 등록하고 번호를 준다(1부터 오르고 다시 쓰지 않는다). 오류: 이미 등록된 문서 InvalidArgument,
    // 할당 실패 OutOfMemory.
    Result<DocumentId> Register(EditDocument& document) noexcept;

    // 표에서 떼고 번호를 지운다(등록되지 않았으면 아무것도 하지 않는다).
    void Unregister(EditDocument& document) noexcept;

    // 번호의 문서다(없으면 null).
    EditDocument* Find(DocumentId id) const noexcept;

    usize Count() const noexcept {
        return documents_.Size();
    }

private:
    Array<EditDocument*> documents_;
    uint64 nextId_ = 1;
};

} // namespace rocks::editor

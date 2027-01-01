#pragma once

#include <Base/Types.h>

namespace rocks::editor {

class EditDocument;

// 문서 revision 구독자다(Inspector·Outliner 갱신). 소유 스레드에서 revision이 오를 때마다 불린다.
// 발행 중 추가는 다음 발행부터, 제거는 즉시다(EditObservers와 같은 규칙).
class DocumentListener {
public:
    virtual void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept = 0;

    // 문서 내용이 아닌 표시 상태(Actor 임시 숨김 — WorldCommands::SetActorsHidden과 그 undo·redo)가
    // 바뀐 뒤 불린다. revision은 그대로다. 기록 단계를 적용하는 도중이므로 문서를 고치지 않는다
    // (읽기·다시 그리기 요청만). 기본은 아무것도 하지 않는다.
    virtual void OnVisibilityChanged(const EditDocument& document) noexcept {
        (void)document;
    }

    // 새 Actor가 들어갈 현재 폴더가 바뀐 뒤 불린다(WorldDocument::CurrentFolder — 명령과 그
    // undo·redo). 내용이 아니라 revision은 그대로다. 문서를 고치지 않는 규칙은
    // OnVisibilityChanged와 같다. 기본은 아무것도 하지 않는다.
    virtual void OnCurrentFolderChanged(const EditDocument& document) noexcept {
        (void)document;
    }

    // 있던 Actor가 목록에서 빠지거나 다시 들었다(Actor::SetListedInOutliner). 내용이 아니라
    // revision은 그대로다. 문서를 고치지 않는 규칙은 OnVisibilityChanged와 같다. 기본은 아무것도
    // 하지 않는다.
    virtual void OnActorListChanged(const EditDocument& document) noexcept {
        (void)document;
    }

protected:
    ~DocumentListener() = default;
};

} // namespace rocks::editor

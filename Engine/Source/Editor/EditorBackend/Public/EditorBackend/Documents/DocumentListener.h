#pragma once

#include <Base/Types.h>

namespace rocks::editor {

class EditDocument;

// 문서 revision 구독자다(Inspector·Outliner 갱신). 소유 스레드에서 revision이 오를 때마다 불린다.
// 발행 중 추가는 다음 발행부터, 제거는 즉시다(EditObservers와 같은 규칙).
class DocumentListener {
public:
    virtual void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept = 0;

protected:
    ~DocumentListener() = default;
};

} // namespace rocks::editor

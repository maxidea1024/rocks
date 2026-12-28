#pragma once

#include <Core/Text/StringView.h>

namespace rocks::editor {

// 여러 묶음을 차례로 처리하는 동안의 진행이다. 화면이 구현한다.
class MeshBatchProgress {
public:
    // 묶음 하나를 시작하기 전에 부른다. 거짓이면 그 묶음부터 하지 않는다(사용자가 그만둠).
    virtual bool Enter(StringView name) noexcept = 0;
    // 들어간 묶음을 마쳤다.
    virtual void Leave() noexcept = 0;

protected:
    ~MeshBatchProgress() = default;
};

} // namespace rocks::editor

#pragma once

#include <Base/Types.h>
#include <Core/Delegate.h>

namespace rocks {

// 식생 도구가 사람에게 먼저 묻는 창이다. 편집기는 FoliageEditDialogPrompter를, 시험은 바로 답하는
// 것을 준다.
class FoliageEditPrompter {
public:
    virtual ~FoliageEditPrompter() = default;

    // count그루를 놓을지 묻는다. 그러겠다고 답하면 accept를 한 번 부른다. 창이 닫히기 전에
    // 돌아온다. accept는 도구가 없어진 뒤에 불려도 된다.
    virtual void AskFill(uint64 count, Delegate<void()>&& accept) noexcept = 0;
};

} // namespace rocks

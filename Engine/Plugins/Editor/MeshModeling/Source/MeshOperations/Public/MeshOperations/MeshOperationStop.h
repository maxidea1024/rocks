#pragma once

namespace rocks {

// 도는 계산에게 그만두라고 했는지 묻는 자리다(Docs/Design/MeshModeling 2.6절 — UE
// FProgressCancel).
class MeshOperationStop {
public:
    // 참이면 결과를 쓰지 않는다. 계산은 되도록 빨리 돌아온다. 계산하는 스레드에서 부른다.
    virtual bool IsRequested() const noexcept = 0;

protected:
    ~MeshOperationStop() = default;
};

} // namespace rocks

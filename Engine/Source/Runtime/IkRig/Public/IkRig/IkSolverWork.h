#pragma once

namespace rocks {

// 솔버가 캐릭터마다 갖는 작업 메모리와 기억이다. 솔버마다 자기 종류를 만든다.
class IkSolverWork {
public:
    IkSolverWork() noexcept = default;
    IkSolverWork(const IkSolverWork&) = delete;
    IkSolverWork& operator=(const IkSolverWork&) = delete;
    virtual ~IkSolverWork() noexcept = default;

    // 앞 프레임에서 기억한 것을 지운다. 순간 이동하거나 그래프가 다시 시작할 때 부른다.
    virtual void Forget() noexcept {
    }
};

} // namespace rocks

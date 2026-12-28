#pragma once

#include <Base/Types.h>

namespace rocks {

// 노드가 실행 중에 새로 만드는 이름의 수를 센다(Docs/Design/ControlRig 10.7절). 이름 풀의 이름은
// 지워지지 않고 엔진 전체가 함께 쓴다. 매 프레임 새 이름을 만드는 잘못된 rig가 풀을 채우지 못하게
// 한다. 여러 스레드가 함께 써도 된다.
class ROCKS_CONTROLRIG_API RigNameBudget {
public:
    static constexpr uint32 DefaultLimit = 16384;

    explicit constexpr RigNameBudget(uint32 limit = DefaultLimit) noexcept : limit_(limit) {
    }

    RigNameBudget(const RigNameBudget&) = delete;
    RigNameBudget& operator=(const RigNameBudget&) = delete;

    // 이름 하나를 만들 몫을 얻는다. 거짓이면 한도에 닿았다.
    bool TryTake() noexcept;

    // 얻은 몫으로 이름을 만들지 못했을 때 돌려준다.
    void GiveBack() noexcept;

    // 지금까지 만든 이름의 수다.
    uint32 Count() const noexcept;

private:
    uint32 limit_;
    uint32 count_ = 0;
};

// 엔진의 모든 rig가 함께 쓰는 것이다.
ROCKS_CONTROLRIG_API RigNameBudget& EngineRigNameBudget() noexcept;

} // namespace rocks

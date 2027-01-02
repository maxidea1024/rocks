#pragma once

#include <Core/Containers/Array.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 사는 동안 World의 이동이 막는 hit과 overlap의 시작·끝을 알리지 않게
// 한다(Docs/Design/PhysicsModule 11.3.9절). 네트워크 예측이 이미 알린 움직임을 다시 돌릴 때 쓴다.
// 물리 body와 transform은 바로 움직이므로 sweep과 질의의 결과는 쥐지 않았을 때와 같다.
//
// 끝나면 그동안 옮긴 컴포넌트마다 마지막 자리에서 overlap을 한 번 견주어 처음과 달라진 것만
// 알린다. 그사이의 hit과 지나치기만 한 overlap은 알리지 않는다. 물리 볼륨도 그때 한 번 고른다.
//
// 게임 스레드의 스택에만 두고, World보다 먼저 끝낸다. 겹쳐 만들면 안쪽 것은 아무것도 하지 않는다.
//
// 사용 예:
//   {
//       MovementEventHold held(world);
//       RunStepsAgain();
//       held.Release();      // 이제부터의 이동은 보통대로 알린다
//       NotifyFields();      // 게임 코드가 돈다
//   }                        // 달라진 overlap을 알린다
class ROCKS_WORLD_API MovementEventHold {
public:
    explicit MovementEventHold(World& world) noexcept;
    ~MovementEventHold();

    MovementEventHold(const MovementEventHold&) = delete;
    MovementEventHold& operator=(const MovementEventHold&) = delete;

    // 쥐기를 그친다. 옮긴 것의 overlap은 소멸자가 견준다.
    void Release() noexcept;

private:
    friend class World;

    // component의 overlap을 끝에 견준다. 메모리가 모자라면 다음에 움직일 때 견주어진다.
    void Note(ObjectHandle component) noexcept;

    World& world_;
    Array<ObjectHandle> moved_;
    bool isHolding_ = false;
};

} // namespace rocks

#pragma once

#include <Base/Types.h>

namespace rocks {

class World;

// 셀을 World에서 내리기 전에 물어보는 쪽이다(Docs/Design/Hlod 6.4절). 내려갈 셀을 대신 그릴 것이
// 준비될 때까지 셀을 남겨 두는 데 쓴다. WorldStreamingSubsystem::SetCellHold로 하나를 단다.
//
// 사용 예:
//   bool Transition::ShouldHold(World& world, uint32 cell) noexcept {
//       return !IsStandInReady(world, cell) && !HasWaitedTooLong(cell);
//   }
//
// 모든 함수는 World의 게임 스레드에서 불린다. 그 안에서 Level을 더하거나 내리지 않고, 이 창을 떼지
// 않는다.
class IStreamingCellHold {
public:
    virtual ~IStreamingCellHold() = default;

    // 맵의 셀 표를 열었다(WorldStreamingSubsystem::Cells). 셀을 읽기 전이다.
    virtual void OnStreamingStarted(World& world) noexcept = 0;

    // 편입한 셀을 모두 내렸고 셀 표를 곧 버린다. World가 끝날 때는 불리지 않는다.
    virtual void OnStreamingStopped(World& world) noexcept = 0;

    // 편입된 cell을 더 바라지 않는다. 참이면 이번에는 내리지 않고 다음 판정에서 다시 묻는다. 다시
    // 바라게 된 셀은 묻지 않는다. 한 프레임에 같은 셀을 여러 번 물을 수 있다.
    virtual bool ShouldHold(World& world, uint32 cell) noexcept = 0;

    // 이 프레임의 내리기와 편입을 마쳤다. 스트리밍이 도는 동안 일시정지와 상관없이 World Tick마다
    // 한 번 불린다. World::BlockTillStreamed는 이 뒤에 돈다.
    virtual void OnStreamingAdvanced(World& world) noexcept = 0;
};

} // namespace rocks

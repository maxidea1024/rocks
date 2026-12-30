#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <StateTree/Debugger/StateTreeDebugObserver.h>
#include <StateTree/Debugger/StateTreeTraceRecorder.h>
#include <World/World.h>

namespace rocks {

class StateTreeInstanceData;

// World 하나에서 도는 모든 StateTree의 실행 사건을 듣는 곳이다(Docs/Design/StateTree 14.7절).
// StateTreeComponent와 behavior tree의 task가 여기에 사건을 준다. trace 채널 `state_tree`가 켜져
// 있으면 trace에도 쓴다. Game·Tryout·Preview World에 생기고 Release 구성에는 없다.
//
// 사용 예:
//   auto* debug = world.GetSubsystem<StateTreeDebugSubsystem>();
//   if (debug != nullptr && debug->AddObserver(recorder)) { ... }
//   ...
//   debug->RemoveObserver(recorder);   // recorder나 World가 사라지기 전에
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_GAMEPLAYSTATETREE_API StateTreeDebugSubsystem final : public WorldSubsystem,
                                                                  private StateTreeDebugObserver {
public:
    explicit StateTreeDebugSubsystem(Allocator& allocator) noexcept;
    ~StateTreeDebugSubsystem() noexcept override;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "StateTreeDebug").
    static WorldSubsystemType Type() noexcept;

    Result<void> Initialize(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;

    // observer가 사건을 받는다. 도는 실행은 다음에 불릴 때 듣는 쪽 모두에게 Instance Push와 활성
    // 경로를 다시 알린다. observer는 RemoveObserver까지 살아야 한다. 이미 있으면 그대로 성공이다.
    // 사건을 받는 중에는 부르지 않는다. 오류: 할당 실패.
    Result<void> AddObserver(StateTreeDebugObserver& observer) noexcept;

    // 없으면 아무 일도 없다. 사건을 받는 중에는 부르지 않는다.
    void RemoveObserver(StateTreeDebugObserver& observer) noexcept;

    // 실행 data를 부르기 전에 관찰자와 World 시각을 맞춘다. StateTree를 돌리는 쪽이 Start·Tick·
    // Stop·SendEvent 앞에 부른다. listeners는 부르는 쪽이 data와 함께 두는 값이고 0에서 시작한다.
    // 노드가 일하는 중이면 아무 일도 없다.
    static void Attach(World& world, StateTreeInstanceData& data, uint64& listeners) noexcept;

private:
    void OnStateTreeEvent(const StateTreeDebugEvent& event) noexcept override;

    // 지금 듣는 쪽 묶음의 번호다. 듣는 쪽이 없으면 0이다. 새로 듣는 쪽이 생기면 바뀐다.
    uint64 Listeners() noexcept;

    Allocator& allocator_;
    // 더한 순서다.
    Array<StateTreeDebugObserver*> observers_;
    UniquePtr<StateTreeTraceRecorder> trace_;
    uint64 listeners_ = 1;
    bool tracing_ = false;
    bool notifying_ = false;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::StateTreeDebugSubsystem, ROCKS_GAMEPLAYSTATETREE_API)

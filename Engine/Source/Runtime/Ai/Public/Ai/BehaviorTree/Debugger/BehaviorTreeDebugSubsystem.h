#pragma once

#include <Ai/BehaviorTree/Debugger/BehaviorTreeStepObserver.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <World/World.h>

namespace rocks {

// World 하나에서 도는 모든 behavior tree의 단계를 듣는 곳이다(Docs/Design/AiRuntime 17.2절).
// Game·Tryout·Preview World에 생기고 Release 구성에는 없다.
//
// 사용 예:
//   auto* debug = world.GetSubsystem<BehaviorTreeDebugSubsystem>();
//   if (debug != nullptr && debug->AddObserver(recorder)) { ... }
//   ...
//   debug->RemoveObserver(recorder);   // recorder나 World가 사라지기 전에
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_AI_API BehaviorTreeDebugSubsystem final : public WorldSubsystem {
public:
    explicit BehaviorTreeDebugSubsystem(Allocator& allocator) noexcept;
    ~BehaviorTreeDebugSubsystem() noexcept override;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "BehaviorTreeDebug").
    static WorldSubsystemType Type() noexcept;

    Result<void> Initialize(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;

    // observer가 단계를 받는다. 도는 트리는 다음 Tick부터 모은다. observer는 RemoveObserver까지
    // 살아야 한다. 이미 있으면 그대로 성공이다. 단계를 받는 중에는 부르지 않는다. 오류: 할당 실패.
    Result<void> AddObserver(BehaviorTreeStepObserver& observer) noexcept;

    // 없으면 아무 일도 없다. 단계를 받는 중에는 부르지 않는다.
    void RemoveObserver(BehaviorTreeStepObserver& observer) noexcept;

    bool HasObservers() const noexcept {
        return !observers_.IsEmpty();
    }

    // tree의 단계를 더한 차례로 나눠 준다. BehaviorTreeComponent가 부른다.
    void Notify(const BehaviorTreeComponent& tree,
                const SharedPtr<const BehaviorTreeStep>& step) noexcept;

private:
    Array<BehaviorTreeStepObserver*> observers_;
    bool isNotifying_ = false;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::BehaviorTreeDebugSubsystem, ROCKS_AI_API)

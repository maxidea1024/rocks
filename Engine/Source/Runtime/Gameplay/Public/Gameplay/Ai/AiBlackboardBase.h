#pragma once

#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <World/Component.h>

namespace rocks {

class BlackboardLayout;

// AiController가 보는 blackboard 몫이다(Docs/Design/AiRuntime 6.7절, AID29). Gameplay는 Ai 모듈을
// 모르므로(ERD122) UE AAIController가 UBlackboardComponent에 부르는 일 가운데 Possess에 필요한
// 것만 여기 둔다. Ai BlackboardComponent가 상속해 덮어쓴다. 기본은 에셋 없음·무동작이다.
//
// 사용 예(AiController 안):
//   (void)world.With<AiBlackboardBase>(Blackboard(), [&](AiBlackboardBase& board) noexcept {
//       if (board.HasBlackboardAsset()) {
//           board.SetSelfActor(pawn);
//       }
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_GAMEPLAY_API AiBlackboardBase : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit AiBlackboardBase(Allocator& allocator) noexcept : Component(allocator) {
    }

    ~AiBlackboardBase() noexcept override;

    // blackboard 에셋으로 초기화했는지다(UE GetBlackboardAsset() != null).
    virtual bool HasBlackboardAsset() const noexcept {
        return false;
    }

    // SelfActor key에 actor를 넣는다(UE SetValueAsObject(FBlackboard::KeySelf, Pawn)). key가 없으면
    // 아무것도 하지 않는다. 쓰기 실패는 파생이 Warning으로 남긴다.
    virtual void SetSelfActor(ObjectHandle actor) noexcept {
        (void)actor;
    }

    // 이 blackboard 에셋이 layout과 관련됐는지다(UE UBlackboardData::IsRelatedTo — 같은 에셋,
    // 한쪽이 다른 쪽 부모 사슬, 부모끼리 관련). 에셋이 없으면 거짓이다. Gameplay는 layout을 읽지
    // 않는다.
    virtual bool IsRelatedToLayout(const BlackboardLayout& layout) const noexcept {
        (void)layout;
        return false;
    }

    // 두 blackboard 에셋이 관련됐는지다(둘 다 에셋이 있고 IsRelatedTo — UE
    // AAIController::ShouldSyncBlackboardWith 기본, Docs/Design/AiRuntime 2.6절).
    virtual bool IsBlackboardRelatedTo(const AiBlackboardBase& other) const noexcept {
        (void)other;
        return false;
    }
};

} // namespace rocks

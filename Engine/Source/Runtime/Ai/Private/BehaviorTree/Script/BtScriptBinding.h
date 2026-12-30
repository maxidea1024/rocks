#pragma once

#include "BtScriptBase.h"
#include "BtScriptNodeMemory.h"
#include "BtScriptPick.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeNode.h>
#include <Ai/BehaviorTree/Script/BtScriptNode.generated.h>
#include <Ai/BehaviorTree/Script/BtScriptNode.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Pawn.h>
#include <Object/ObjectRefs.h>
#include <Object/PropertyBag.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks {

// 스크립트 실행 노드(task·decorator·service)가 함께 쓰는 몫이다(Docs/Design/AiRuntime 14.4절·
// 14.5절): 노드 객체의 클래스와 재정의 함수 ID, 노드별 값, BT instance마다의 객체 수명, 구현
// 판정과 호출. template이 쥐는 읽기 전용 값이다(이동 전용). 함수는 기반마다의
// enum(BtScriptTaskFunction 등)으로 가리킨다.
//
// 사용 예(실행 노드 안):
//   binding_.With(owner, *this, state, [&](BtScriptNode& script) noexcept {
//       binding_.Notify(
//           script, BtScriptServiceFunction::Activation,
//           [&](auto controller, auto pawn) noexcept {
//               return GeneratedType<BtScriptService>::RocksScriptCall_ReceiveActivationAi(
//                   script, controller, pawn);
//           },
//           [&](auto actor) noexcept {
//               return GeneratedType<BtScriptService>::RocksScriptCall_ReceiveActivation(script,
//                                                                                        actor);
//           });
//   });
//
// 스레드: 만들기는 template 만들기 스레드, 나머지는 World 게임 스레드다.
class BtScriptBinding {
public:
    // 한 기반이 가질 수 있는 재정의 함수 수다(호출 실패 경고 bit는 32까지 된다).
    static constexpr usize MaxFunctions = 12;

    // template 때 클래스와 함수 ID를 확인하고 노드별 값 values의 사본을 만든다. 클래스 자체와 값의
    // 이름·형식은 해석하지 않는다(AID90 — instance 만들기 때 World 타입으로). 오류(Error 로그 뒤):
    // 클래스 null·기반 자신·함수 찾기 실패 InvalidArgument. 사본을 만들지 못하면 그 오류다.
    static Result<BtScriptBinding> Make(BtBuildContext& context, const BtScriptBase& base,
                                        TypeId scriptClass, const PropertyBag& values) noexcept;

    TypeId ScriptClass() const noexcept {
        return scriptClass_;
    }

    // --- 노드 객체 수명(14.4절) ---

    // node memory를 만들 때(객체를 만든다)와 되살릴 때(보관한 객체를 다시 쓴다) 부른다. memory는
    // 자기 트리 instance를 찾는 주소다. 만들기 실패는 Error 뒤 state.instance null이다(AID91).
    void InitializeInstance(BehaviorTreeComponent& owner, const BtRuntimeNode& node,
                            const uint8* memory, BtScriptNodeMemory& state,
                            BtMemoryInit reason) const noexcept;

    // node memory를 치울 때다: 보관이면 대기 중 비동기만 취소하고, 아니면 객체를 파괴한다.
    void CleanupInstance(BehaviorTreeComponent& owner, BtScriptNodeMemory& state,
                         BtMemoryClear reason) const noexcept;

    // 객체를 기다리는 Sparks 비동기를 취소한다(S3 — UE AbortLatentActions). 객체가 없으면 할 일
    // 없음이다.
    static void CancelPendingCalls(BehaviorTreeComponent& owner,
                                   const BtScriptNodeMemory& state) noexcept;

    // --- 호출(14.5절) ---

    // 노드 객체를 빌려 function(script)을 부른다(호출 동안 Borrow를 쥔다 — AID99). 객체가 없거나
    // 빌리지 못하면 거짓이다(있어야 할 객체면 memory마다 한 번 Error — 만들기 실패는 이미 남겼다).
    template <class Function>
    bool With(BehaviorTreeComponent& owner, const BtRuntimeNode& node, BtScriptNodeMemory& state,
              Function&& function) const noexcept {
        if (state.instance.IsNull()) {
            return false;
        }

        if (!owner.HasWorld()) {
            ReportMissingInstance(node, state, ErrorCode::NotReady);
            return false;
        }

        auto done =
            owner.GetWorld().With<BtScriptNode>(state.instance, Forward<Function>(function));
        if (!done) {
            ReportMissingInstance(node, state, done.Error());
        }

        return done.IsOk();
    }

    // generic과 그 AI 버전 가운데 부를 것을 고른다(호출마다 묻는다 — AID85). 주인이 AiController면
    // AI 버전이 먼저다. AI 버전만 있는데 주인이 AiController가 아니면 객체마다 한 번 Warning이다.
    template <class E>
    BtScriptPick Pick(BtScriptNode& script, E generic) const noexcept {
        return PickAt(script, static_cast<usize>(generic));
    }

    // generic이나 그 AI 버전의 재정의가 있는지다(주인을 보지 않고, AI 버전만인 경고도 없다 — UE
    // 구현 비트).
    template <class E>
    bool Implements(BtScriptNode& script, E generic) const noexcept {
        const usize index = static_cast<usize>(generic);
        return Overrides(script, index + 1) || Overrides(script, index);
    }

    // 고른 버전을 부른 결과(ScriptCallOutcome)다. ai(controller, pawn)·plain(actor)이 생성 호출
    // helper를 부른다. 부르지 못했으면 객체·함수마다 한 번 Warning이고 called가 거짓이다 — 부르는
    // 쪽이 구현 없음으로 본다(AID98). pick은 Ai나 Generic이어야 한다.
    template <class E, class AiCall, class PlainCall>
    auto Invoke(BtScriptNode& script, BtScriptPick pick, E generic, AiCall&& ai,
                PlainCall&& plain) const noexcept {
        const BtScriptCallState& call = script.CallState();
        const bool useAi = pick == BtScriptPick::Ai;
        auto outcome = useAi
                           ? ai(WeakObjectRef<AiController>(call.ownerController), OwnerPawn(call))
                           : plain(WeakObjectRef<Actor>(call.ownerActor));
        if (!outcome.called) {
            WarnCallFailed(script, static_cast<usize>(generic) + (useAi ? 1 : 0), outcome.reason);
        }

        return outcome;
    }

    // 결과 없는 통지다: 구현이 있으면 부른다(없음·AI 버전만이면 할 일 없음).
    template <class E, class AiCall, class PlainCall>
    void Notify(BtScriptNode& script, E generic, AiCall&& ai, PlainCall&& plain) const noexcept {
        const BtScriptPick pick = Pick(script, generic);
        if (pick == BtScriptPick::Ai || pick == BtScriptPick::Generic) {
            static_cast<void>(Invoke(script, pick, generic, ai, plain));
        }
    }

private:
    BtScriptBinding(const BtScriptBase& base, TypeId scriptClass) noexcept;

    BtScriptPick PickAt(BtScriptNode& script, usize generic) const noexcept;
    // 재정의가 있는지다. NotReady는 객체마다 한 번 Warning 뒤 없음이다.
    bool Overrides(BtScriptNode& script, usize function) const noexcept;
    void WarnCallFailed(BtScriptNode& script, usize function, ErrorCode reason) const noexcept;
    // 주인 controller의 pawn이다(AID94 — UE AIOwner->GetPawn()).
    static WeakObjectRef<Pawn> OwnerPawn(const BtScriptCallState& call) noexcept;

    // 노드 객체를 만들어 component 목록에 넣는다(실패면 Error 뒤 null — AID91·AID95).
    ObjectHandle CreateInstance(BehaviorTreeComponent& owner,
                                const BtRuntimeNode& node) const noexcept;
    // 있어야 할 노드 객체를 빌리지 못했다(외부 파괴 등) — memory마다 한 번 Error다.
    static void ReportMissingInstance(const BtRuntimeNode& node, BtScriptNodeMemory& state,
                                      ErrorCode error) noexcept;

    BtScriptBase base_;
    TypeId scriptClass_;
    // 에셋 노드의 scriptValues 사본이다(14.9절 — 객체를 만들 때마다 필드에 쓴다).
    PropertyBag values_;
    Guid functionIds_[MaxFunctions];
};

} // namespace rocks

#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Base/Types.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class BtRuntimeNode;
class World;

// 스크립트 노드 객체의 호출 상태다(UE BTTask_BlueprintBase의 AIOwner·ActorOwner·CurrentCallResult·
// bStoreFinishResult·bIsAborting — Docs/Design/AiRuntime 14.3절·14.12절 AID93). 실행 노드가 node
// memory를 만들거나 되살릴 때 채우고, 객체를 파괴하기 전에 비운다. node가 null이면 떨어진
// 상태다(만들기 전·파괴 뒤 — 스크립트가 부르는 함수는 Warning 뒤 할 일 없음).
//
// 스레드: World 게임 스레드 전용이다.
struct BtScriptCallState {
    // 객체마다 한 번 남기는 경고 표지다(warned bit — 14.12절 로그).
    static constexpr uint8 WarnedNotReady = 1u << 0;
    static constexpr uint8 WarnedAiOnly = 1u << 1;
    // decorator 조건 실패 Error를 남겼다(다음 성공이 지운다 — 14.7절).
    static constexpr uint8 ReportedConditionError = 1u << 2;
    // blackboard 쓰기 실패를 남겼다(14.9절).
    static constexpr uint8 WarnedBlackboardWrite = 1u << 3;

    // 객체가 사는 World다(소유 component의 World).
    World* world = nullptr;
    // 소유 BehaviorTreeComponent다(UE OwnerComp).
    ObjectHandle component;
    // 이 객체를 쓰는 실행 노드다(template이 산다 — 파괴 전에 비운다).
    const BtRuntimeNode* node = nullptr;
    // component 주인 Actor와, 그것이 AiController면 그것이다(AID94 — UE ActorOwner·AIOwner).
    ObjectHandle ownerActor;
    ObjectHandle ownerController;
    // 자기 트리 instance의 기록 번호다(BtInstance::instanceIdIndex — 부를 때 stack 번호로 찾는다).
    uint16 instanceIdIndex = 0;
    // 동기 호출 안의 결과 칸이다(UE CurrentCallResult — 아래 셋은 task만 쓴다).
    BtNodeResult currentCallResult = BtNodeResult::InProgress;
    // 동기 호출 안이면 Finish가 결과 칸에 쓴다(UE bStoreFinishResult).
    bool storeFinishResult = false;
    // 중단이 시작됐다(UE bIsAborting — 다음 실행이 지운다).
    bool isAborting = false;
    // 관찰할 blackboard key 필드가 있다(decorator만 쓴다 — 관찰을 시작할 때 본다, 14.9절).
    bool hasObservedKeys = false;
    uint8 warned = 0;
    // 스크립트 구현을 부르지 못한 경고를 남긴 함수 bit다(bit 번호는 기반 클래스의 함수 번호 —
    // AID98).
    uint32 callFailedWarned = 0;
};

} // namespace rocks

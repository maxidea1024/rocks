#pragma once

#include <Base/Types.h>

// ComponentAssetLoader slot 표다(Docs/Design/EngineRuntime 33장 slot 표, PhysicsModule 7.1.32절
// PH7b1b — 렌더 세션과 합의 2026-12-02). 한 컴포넌트의 (component, slot) 키가 겹치지 않게 모든
// 시스템이 이 상수를 쓴다.
namespace rocks {

// 메시 에셋 slot이다(StaticMeshComponent — 33장).
inline constexpr uint32 ComponentMeshAssetSlot = 0;
// body 물리 재질 override slot이다(PhysicsModule 7.1.31절 PH7a2 — BodyMaterialResolverSubsystem).
inline constexpr uint32 ComponentBodyMaterialAssetSlot = 1;
// 단일 클립 애니메이션 slot이다(SkeletalMeshComponent — EngineRuntime 38.10절 CM7e1).
inline constexpr uint32 ComponentAnimationAssetSlot = 2;
// physics asset override slot이다(SkinnedMeshComponent — PhysicsModule 9.5절 PH9d1).
inline constexpr uint32 ComponentPhysicsAssetSlot = 3;
// 기본 blackboard 에셋 slot이다(BlackboardComponent — AiRuntime 2.11.2절 AI1b).
inline constexpr uint32 ComponentBlackboardAssetSlot = 4;
// 기본 behavior tree 에셋 slot이다(BehaviorTreeComponent — AiRuntime 6.6절 AI2d2).
inline constexpr uint32 ComponentBehaviorTreeAssetSlot = 5;
// 효과 시스템 에셋 slot이다(EffectComponent — Plume 8.22.12절 PU5h3a).
inline constexpr uint32 ComponentPlumeSystemAssetSlot = 6;
// StateTree 에셋 slot이다(StateTreeComponent — StateTree 12.7절 SR6c).
inline constexpr uint32 ComponentStateTreeAssetSlot = 7;
// Smart Object 정의 에셋 slot이다(SmartObjectComponent — SmartObject 4.9절 SMO3).
inline constexpr uint32 ComponentSmartObjectAssetSlot = 8;

// MeshComponent override 머티리얼 slot 범위다(override 슬롯 i → 시작 + i). 준비 통지 하나에
// 시스템별 몫이 붙는다(물리 PH7b1b, 렌더 RS0b3). override 수가 크기를 넘으면 등록을 거부한다.
inline constexpr uint32 ComponentMaterialSlotFirst = 16;
inline constexpr uint32 ComponentMaterialSlotCount = 64;

// SkeletalMeshComponent physics asset body override 물리 재질 slot 범위다(서로 다른 에셋 i → 시작 +
// i — PhysicsModule 9.9.12절 PH9e13b). 에셋 수가 크기를 넘으면 넘는 override는 Warning 뒤 쓰지
// 않는다.
inline constexpr uint32 ComponentBodyOverrideSlotFirst =
    ComponentMaterialSlotFirst + ComponentMaterialSlotCount;
inline constexpr uint32 ComponentBodyOverrideSlotCount = 64;

// SkeletalMeshComponent가 재생하는 애니메이션 컴포지션의 slot 범위다(서로 다른 에셋 i → 시작 + i —
// Docs/Design/AnimationComposition 6.9절). 새 에셋을 로드한 뒤 옛것을 놓으므로 쥐는 수보다 하나
// 많다.
inline constexpr uint32 ComponentAnimationCompositionSlotFirst =
    ComponentBodyOverrideSlotFirst + ComponentBodyOverrideSlotCount;
inline constexpr uint32 ComponentAnimationCompositionSlotCount = 33;

// StateTreeComponent가 연결 상태의 에셋을 바꾸는 항목의 slot 범위다(항목 i → 시작 + i — StateTree
// 12.7절). 항목 수가 크기를 넘으면 바꾸기를 거부한다.
inline constexpr uint32 ComponentStateTreeOverrideSlotFirst =
    ComponentAnimationCompositionSlotFirst + ComponentAnimationCompositionSlotCount;
inline constexpr uint32 ComponentStateTreeOverrideSlotCount = 64;

static_assert(ComponentMaterialSlotFirst > ComponentSmartObjectAssetSlot,
              "material slots must not overlap the fixed component asset slots");

} // namespace rocks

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
// 사운드 에셋 slot이다(AudioComponent — AudioSystem 3.63.3절 AU11a).
inline constexpr uint32 ComponentSoundAssetSlot = 7;
// 감쇠 설정과 사운드 분류 에셋 slot이다(AudioComponent — AudioSystem 3.63.5절 AU11b).
inline constexpr uint32 ComponentSoundAttenuationAssetSlot = 8;
inline constexpr uint32 ComponentSoundCategoryAssetSlot = 9;
// StateTree 에셋 slot이다(StateTreeComponent — StateTree 12.7절 SR6c).
inline constexpr uint32 ComponentStateTreeAssetSlot = 10;
// Smart Object 정의 에셋 slot이다(SmartObjectComponent — SmartObject 4.9절 SMO3).
inline constexpr uint32 ComponentSmartObjectAssetSlot = 11;
// EQS 질의 에셋 slot이다. 키의 객체가 컴포넌트가 아니라 시험용 Pawn이다(EqsTestPawn — AiRuntime
// 16.2.1절).
inline constexpr uint32 ComponentEnvQueryAssetSlot = 12;
// 애니메이션 그래프 slot이다(SkeletalMeshComponent — AnimationGraph 15.2절).
inline constexpr uint32 ComponentAnimationGraphAssetSlot = 13;
// 후처리 애니메이션 그래프 slot이다(SkeletalMeshComponent — AnimationGraph 19.9절).
inline constexpr uint32 ComponentPostProcessGraphAssetSlot = 14;
// 가산 블렌드의 미리 보기 바탕 클립 slot이다(SkeletalMeshComponent, 편집기에서만 쓴다 —
// AnimationBlend 10.7절).
inline constexpr uint32 ComponentPreviewBaseClipAssetSlot = 15;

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

// 동시 발음 그룹 에셋 slot 범위다(AudioComponent — 목록 i → 시작 + i, AudioSystem 3.63.5절 AU11b).
inline constexpr uint32 ComponentSoundConcurrencyAssetSlotFirst =
    ComponentAnimationCompositionSlotFirst + ComponentAnimationCompositionSlotCount;
inline constexpr uint32 ComponentSoundConcurrencyAssetSlotCount = 8;

// 리버브 존 에셋 slot 범위다(ReverbZoneComponent — AudioSystem 3.63.9절 AU11d): 프리셋 하나, 효과
// 교체의 버스 8과 효과 8 × 8, 버스 send의 버스 8과 곡선 8. 안의 자리는 컴포넌트가 정한다.
inline constexpr uint32 ComponentReverbZoneAssetSlotFirst =
    ComponentSoundConcurrencyAssetSlotFirst + ComponentSoundConcurrencyAssetSlotCount;
inline constexpr uint32 ComponentReverbZoneAssetSlotCount = 89;

// World 오디오 설정의 에셋 slot이다(AudioWorldSubsystem — AudioSystem 3.63.11절 AU11e). 키의 객체가
// 컴포넌트가 아니라 유효 WorldSettings Actor다: 기본 리버브 프리셋과 기본 base 믹스.
inline constexpr uint32 WorldDefaultReverbAssetSlot =
    ComponentReverbZoneAssetSlotFirst + ComponentReverbZoneAssetSlotCount;
inline constexpr uint32 WorldDefaultMixAssetSlot = WorldDefaultReverbAssetSlot + 1;

// SoundGraph 파라미터의 에셋 slot 범위다(AudioComponent — 저장된 파라미터가 쓰는 clip과 bank의
// 차례, AudioSystem 3.63.15절 AU11g2).
inline constexpr uint32 ComponentSoundParameterAssetSlotFirst = WorldDefaultMixAssetSlot + 1;
inline constexpr uint32 ComponentSoundParameterAssetSlotCount = 32;

// 모듈레이터 에셋 slot 범위다(AudioComponent — 대상 i의 목록 j → 시작 + i × 8 + j, AudioSystem
// 3.63.15절 AU11g3).
inline constexpr uint32 ComponentSoundModulatorAssetSlotFirst =
    ComponentSoundParameterAssetSlotFirst + ComponentSoundParameterAssetSlotCount;
inline constexpr uint32 ComponentSoundModulatorAssetSlotCount = 32;

// 효과 컴포넌트 객체 User 매개변수 override slot 범위다(EffectComponent — 객체 override k → 시작 +
// k, Plume 10.17.4절 PU7d3b). override 수가 크기를 넘으면 넘는 override는 Warning 뒤 쓰지 않는다.
inline constexpr uint32 ComponentPlumeUserObjectSlotFirst =
    ComponentSoundModulatorAssetSlotFirst + ComponentSoundModulatorAssetSlotCount;
inline constexpr uint32 ComponentPlumeUserObjectSlotCount = 32;

// StateTreeComponent가 연결 상태의 에셋을 바꾸는 항목의 slot 범위다(항목 i → 시작 + i — StateTree
// 12.7절). 항목 수가 크기를 넘으면 바꾸기를 거부한다.
inline constexpr uint32 ComponentStateTreeOverrideSlotFirst =
    ComponentPlumeUserObjectSlotFirst + ComponentPlumeUserObjectSlotCount;
inline constexpr uint32 ComponentStateTreeOverrideSlotCount = 64;

// SkeletalMeshComponent의 애니메이션 그래프에 고른 레이어의 slot 범위다(고른 레이어마다 하나 —
// Docs/Design/AnimationGraph 19.8절). 새 그래프를 로드하는 동안 옛것도 자리를 갖는다. 모자라면
// SetAnimationLayer가 CapacityExceeded다.
inline constexpr uint32 ComponentAnimationLayerAssetSlotFirst =
    ComponentStateTreeOverrideSlotFirst + ComponentStateTreeOverrideSlotCount;
inline constexpr uint32 ComponentAnimationLayerAssetSlotCount = 64;

// 후처리 애니메이션 그래프에 고른 레이어의 slot 범위다. 주 그래프의 레이어와 같은 방법으로 쓴다.
inline constexpr uint32 ComponentPostProcessLayerAssetSlotFirst =
    ComponentAnimationLayerAssetSlotFirst + ComponentAnimationLayerAssetSlotCount;
inline constexpr uint32 ComponentPostProcessLayerAssetSlotCount =
    ComponentAnimationLayerAssetSlotCount;

// 런타임 가상 텍스처 에셋 slot이다(VirtualTextureVolumeComponent — Docs/Design/VirtualTexture
// 5.3절).
inline constexpr uint32 ComponentVirtualTextureAssetSlot =
    ComponentPostProcessLayerAssetSlotFirst + ComponentPostProcessLayerAssetSlotCount;

// 노드의 것 대신 쓸 리타깃 에셋 slot이다(PoseRetargetComponent — PoseRetarget 5.3절).
inline constexpr uint32 ComponentPoseRetargetAssetSlot = ComponentVirtualTextureAssetSlot + 1;

// 컨트롤 rig 에셋 slot이다(ControlRigComponent — ControlRig 12.1절).
inline constexpr uint32 ComponentControlRigAssetSlot = ComponentPoseRetargetAssetSlot + 1;

// 월드 글자의 글꼴 slot이다(TextRenderComponent — Font 18.6절).
inline constexpr uint32 ComponentTextFontAssetSlot = ComponentControlRigAssetSlot + 1;

// 월드의 진동의 효과와 감쇠 에셋 slot이다(HapticComponent — InputActions 10.3절).
inline constexpr uint32 ComponentHapticEffectAssetSlot = ComponentTextFontAssetSlot + 1;
inline constexpr uint32 ComponentHapticAttenuationAssetSlot = ComponentHapticEffectAssetSlot + 1;

// 소리에 거는 효과 체인의 slot이다(AudioComponent — AudioSystem 3.72.3절).
inline constexpr uint32 ComponentSoundEffectChainAssetSlot =
    ComponentHapticAttenuationAssetSlot + 1;

// 머티리얼 빌보드의 커브 에셋 slot 범위다(MaterialBillboardComponent — 요소 i의 크기 커브 → 시작 +
// i × 2, 불투명도 커브 → 그다음, EngineRuntime 48.5절).
inline constexpr uint32 ComponentBillboardCurveAssetSlotFirst =
    ComponentSoundEffectChainAssetSlot + 1;
inline constexpr uint32 ComponentBillboardCurveAssetSlotCount = 128;

static_assert(ComponentMaterialSlotFirst > ComponentPreviewBaseClipAssetSlot,
              "material slots must not overlap the fixed component asset slots");

} // namespace rocks

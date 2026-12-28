#pragma once

#include <Animation/ClipEventSettings.h>
#include <Animation/Composition/AnimationCompositionHandle.h>
#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/InstancedStruct.h>
#include <WorldIntegration/Components/ClipEventPhase.h>

namespace rocks {

// SkeletalMeshComponent::clipEvent가 넘기는 클립 이벤트 하나다(Docs/Design/EngineRuntime 38.10절
// CM7e3, UE FAnimNotifyEvent를 처리기에 넘기는 자리). name·type·time·duration은 클립 이벤트 값
// 그대로다. 애니메이션 컴포지션의 이벤트도 이 값으로 낸다(Docs/Design/AnimationComposition 6.9절).
// 이벤트를 발행·구독하는 파일은
// WorldIntegration/Components/SkeletalMeshClipEvent.generated.h를 include한다.
//
// 사용 예:
//   (void)mesh.clipEvent.TryAddLambda([](WeakObjectRef<SkeletalMeshComponent> source,
//                                        const SkeletalMeshClipEvent& event) noexcept {
//       if (event.phase == ClipEventPhase::Triggered && event.name == footstepName) { ... }
//   });
//
// 이벤트에 실은 값은 settings로 읽는다(Docs/Design/AnimationComposition 8.8절):
//   const auto* aim = event.settings ? event.settings->Get<AimEventSettings>() : nullptr;
//
// 스크립트에는 name과 type이 보이지 않는다. 스크립트용 이벤트가 문자열로 함께 넘긴다
// (Docs/Design/AnimationComposition 6.11절).
ROCKS_STRUCT(ScriptType)
struct SkeletalMeshClipEvent {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(ScriptReadOnly) ClipEventPhase phase = ClipEventPhase::Triggered;
    // 이벤트 이름이다(UE NotifyName). 상태 기계의 알림이면 그 이름만 있고 type, time, duration은
    // 비어 있다(Docs/Design/AnimationGraph 16.10절).
    ROCKS_PROPERTY() Name name;
    // 이벤트 종류 이름이다(처리기 연결은 게임플레이 단계).
    ROCKS_PROPERTY() Name type;
    // 클립 시작 기준 시간(초)이다. Time은 Sparks의 예약 이름이라 스크립트에는 EventTime으로 보인다.
    ROCKS_PROPERTY(ScriptReadOnly, ScriptName = "EventTime") float time = 0.0f;
    // 구간 길이(초)다(일반 이벤트는 0).
    ROCKS_PROPERTY(ScriptReadOnly) float duration = 0.0f;
    // 구간 이벤트의 시작·진행·끝을 짝짓는 값이다(1부터, 일반 이벤트는 0). composition과 immediate가
    // 같은 것끼리만 비교한다(컴포넌트 안에서만 유일).
    ROCKS_PROPERTY(ScriptReadOnly) uint64 instanceId = 0;
    // 이번 구간에서 이벤트 끝(역재생이면 시작)에 닿았는지다.
    ROCKS_PROPERTY(ScriptReadOnly) bool reachedEnd = false;
    // 컴포지션의 즉시 이벤트인지다(Docs/Design/AnimationComposition 8.2절).
    ROCKS_PROPERTY(ScriptReadOnly) bool immediate = false;
    // 이벤트를 낸 컴포지션 재생이다. 단일 클립의 이벤트면 null이다.
    ROCKS_PROPERTY(ScriptReadOnly) AnimationCompositionHandle composition;
    // 이벤트의 설정이다. 설정이 없는 이벤트와 상태 기계의 알림이면 null이다. 처리기가 도는 동안만
    // 유효하다. 더 오래 쓰려면 TryClone으로 복사한다. 스크립트에는 보이지 않는다.
    ROCKS_NATIVE() const InstancedStruct<ClipEventSettings>* settings = nullptr;
};

} // namespace rocks

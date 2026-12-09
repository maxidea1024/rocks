#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <WorldIntegration/Components/ClipEventPhase.h>

namespace rocks {

// SkeletalMeshComponent::clipEvent가 넘기는 클립 이벤트 하나다(Docs/Design/EngineRuntime 38.10절
// CM7e3, UE FAnimNotifyEvent를 처리기에 넘기는 자리). name·type·time·duration은 클립 이벤트 값
// 그대로다. 이벤트를 발행·구독하는 파일은
// WorldIntegration/Components/SkeletalMeshClipEvent.generated.h를 include한다.
//
// 사용 예:
//   (void)mesh.clipEvent.TryAddLambda([](WeakObjectRef<SkeletalMeshComponent> source,
//                                        const SkeletalMeshClipEvent& event) noexcept {
//       if (event.phase == ClipEventPhase::Triggered && event.name == footstepName) { ... }
//   });
ROCKS_STRUCT()
struct SkeletalMeshClipEvent {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() ClipEventPhase phase = ClipEventPhase::Triggered;
    // 이벤트 이름이다(UE NotifyName).
    ROCKS_PROPERTY() Name name;
    // 이벤트 종류 이름이다(처리기 연결은 게임플레이 단계).
    ROCKS_PROPERTY() Name type;
    // 클립 시작 기준 시간(초)이다.
    ROCKS_PROPERTY() float time = 0.0f;
    // 구간 길이(초)다(일반 이벤트는 0).
    ROCKS_PROPERTY() float duration = 0.0f;
    // 구간 이벤트의 시작·진행·끝을 짝짓는 값이다(1부터, 일반 이벤트는 0 — 컴포넌트 안에서만 유일).
    ROCKS_PROPERTY() uint64 instanceId = 0;
    // 이번 구간에서 이벤트 끝(역재생이면 시작)에 닿았는지다.
    ROCKS_PROPERTY() bool reachedEnd = false;
};

} // namespace rocks

#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// 이벤트에 싣는 설정의 바탕이다(Docs/Design/AnimationComposition 8.8절, UE에서는 notify 객체의
// 속성). 파생 struct가 필드를 더하고, 그 struct는 기능을 가진 모듈에 둔다.
//
// 사용 예(기능 쪽):
//   ROCKS_STRUCT()
//   struct MotionWarpEventSettings : ClipEventSettings {
//       ROCKS_GENERATED_BODY()
//       ROCKS_PROPERTY(Edit, Category = "Motion Warping") Name target;
//   };
//   // ClipEvent에서 읽기:
//   if (const auto* warp = event.settings.Get<MotionWarpEventSettings>()) { ... }
//   // 컴포넌트의 처리기(SkeletalMeshClipEvent::settings는 설정이 없으면 null이다):
//   const auto* warp = event.settings ? event.settings->Get<MotionWarpEventSettings>() : nullptr;
//
// 강한 참조와 ObjectRef는 담을 수 없다(InstancedStruct의 규칙). 에셋은 SoftObjectRef로 가리킨다.
ROCKS_STRUCT()
struct ClipEventSettings {
    ROCKS_GENERATED_BODY()
};

} // namespace rocks

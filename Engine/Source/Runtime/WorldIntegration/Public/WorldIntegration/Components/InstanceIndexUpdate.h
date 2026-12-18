#pragma once

#include <World/Physics/TeleportMode.h>
#include <WorldIntegration/Components/InstanceIndexUpdateType.h>

namespace rocks {

// 인스턴스 번호 알림 항목 하나다(UE FInstancedStaticMeshDelegates::FInstanceIndexUpdateData —
// Docs/Design/EngineRuntime 43.5절). oldIndex는 Relocated만 쓰고 나머지는 −1이다. teleport는
// TransformChanged·AllTransformsChanged만 쓰고 나머지는 None이다.
//
// 사용 예(구독자가 번호로 쥔 상태를 옮긴다):
//   for (const InstanceIndexUpdate& update : updates) {
//       if (update.type == InstanceIndexUpdateType::Relocated) {
//           MoveState(update.oldIndex, update.index);
//       }
//   }
struct InstanceIndexUpdate {
    InstanceIndexUpdateType type = InstanceIndexUpdateType::Added;
    int32 index = -1;
    int32 oldIndex = -1;
    TeleportMode teleport = TeleportMode::None;
};

} // namespace rocks

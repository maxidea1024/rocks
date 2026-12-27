#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 재생이 들어갈 동기 그룹을 정하는 방법이다(Docs/Design/AnimationGraph 7.1절, UE EAnimSyncMethod).
// 번호는 저장 값이라 바꾸지 않는다.
ROCKS_ENUM()
enum class AnimationSyncMethod : uint8 {
    // 맞추지 않는다.
    None = 0,
    // 적은 이름의 그룹이다.
    Group = 1,
    // 위쪽 Sync 노드가 정한 그룹이다. 없으면 맞추지 않는다.
    Graph = 2
};

inline constexpr uint32 AnimationSyncMethodCount = 3;

} // namespace rocks

#pragma once

#include <Base/Types.h>
#include <Core/Error.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 버튼 한 번의 결과다. failure가 None이 아니면 되돌렸으므로 나머지는 뜻이 없다.
struct BoundsActionOutcome {
    // 옮긴 것과, 까닭이 있어 그대로 둔 것의 수다.
    uint32 applied = 0;
    uint32 refused = 0;
    // 처음 그대로 둔 것의 까닭이다. refused가 0이면 무효 Text다.
    Text firstReason;
    // 크기를 알아내지 못해 세지 않은 메시 에셋의 수다. 여럿을 고르면 가장 많은 것이다.
    usize unreadMeshes = 0;
    // 지형에 맞췄지만 texel이 지형의 칸보다 커서 정점을 건너뛰는 볼륨의 수다.
    uint32 coarseVolumes = 0;
    // 지형에 맞추느라 범위를 다 덮지 못한 볼륨의 수다.
    uint32 uncoveredVolumes = 0;
    // 하지 못한 까닭이다. 이미 바꾼 것은 되돌린다.
    ErrorCode failure = ErrorCode::None;
    // 되돌리지 못해 일부가 바뀐 채 남았는지다.
    bool isPartlyChanged = false;
};

} // namespace rocks::editor

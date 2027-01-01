#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Error.h>
#include <Object/AssetId.h>

namespace rocks {

// 볼륨을 다시 뿌리거나 지운 결과다(FoliageVolumeSpawner). 사람에게 보일 글은 FoliageSpawnText가
// 만든다.
struct FoliageSpawnReport {
    // None이면 끝까지 했다. Cancelled면 사람이 그만두었거나, 볼륨이 지워졌거나, 레벨을 고칠 수 없게
    // 되었다. 그때도, 다른 오류여도 레벨은 그대로다.
    ErrorCode error = ErrorCode::None;
    // 오류가 에셋 하나의 탓이면 그것이다.
    AssetId problem;
    // 볼륨의 식생을 지우기만 했다.
    bool isClear = false;
    // 새로 심은 수, 지운 수, 이미 있어 그대로 둔 수다.
    usize added = 0;
    usize removed = 0;
    usize kept = 0;
    // 다른 볼륨이 같은 자리에 이미 심어 건너뛴 수다.
    usize twins = 0;
    // 읽기 전용 레벨의 것이라 바꾸지 못한 수다.
    usize refused = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 오류 대화상자 문구를 고르는 실패 갈래다(Docs/Design/RocksStrata 22.5절 ST8a5b 6).
enum class AssetBrowserFailureKind : uint8 {
    // 다른 프로세스(쿠킹·명령)가 프로젝트 쓰기 잠금을 쥐었다(BeginWrite Busy).
    Locked,
    // 복제를 되돌리려는데 그 사이 사본을 참조하는 에셋이 생겼다.
    ReferencedSince,
    // 그 자리에 다른 에셋이 있다(AlreadyExists).
    Occupied,
    // 에셋이 바뀌어 그 단계를 되돌릴 수 없어 기록에서 뺐다(droppedStep).
    Stale,
    // 다른 마운트로 옮기면 금지된 참조가 생긴다(`/Game`→프로젝트 플러그인 등 —
    // Docs/Design/AssetSystem 4.8절 7, AssetBrowserFailure::conflicts).
    CrossMountReference,
    // 그 밖이다("{Action} '{Path}' failed: {Error}").
    General
};

} // namespace rocks::editor

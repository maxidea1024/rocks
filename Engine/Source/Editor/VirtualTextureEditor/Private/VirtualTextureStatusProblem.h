#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>

namespace rocks::editor {

// 상태 행이 알리는 문제다(Docs/Design/VirtualTexture 9.1.3절).
enum class VirtualTextureStatusProblem : uint8 {
    // 볼륨의 것이다.
    VolumeHasNoTexture,
    // 한 번도 저장하지 않은 에셋은 색인에 없어 레벨에 닿지 않는다.
    VolumeTextureUnsaved,
    VolumeScale,
    // 같은 에셋의 더 늦은 볼륨이 이긴다.
    VolumeReplaced,
    VolumeMissesTerrain,
    // 지형에 맞춘 볼륨의 타일 수를 품질 설정이 줄일 수 있다.
    VolumeScalability,
    NothingDrawsToVolume,

    // 물체와 지형의 것이다.
    UndrawableKind,
    // 여기부터 EntryHasNoOutput까지는 목록의 칸마다다.
    EntryUnsaved,
    EntryHasNoVolume,
    EntryVolumeNotUsed,
    EntryOutsideVolume,
    EntryHasNoOutput,
    // 주 pass에서 빠졌는데 페이지에도 그려지지 않는다.
    NotVisible,
};
inline constexpr usize VirtualTextureStatusProblemCount =
    static_cast<usize>(VirtualTextureStatusProblem::NotVisible) + 1;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

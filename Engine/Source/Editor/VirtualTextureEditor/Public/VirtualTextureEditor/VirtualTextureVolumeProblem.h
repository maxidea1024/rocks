#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 볼륨을 범위에 맞추지 못한 까닭이다(Docs/Design/VirtualTexture 9.1.1절).
enum class VirtualTextureVolumeProblem : uint8 {
    None,
    // 볼륨에 가상 텍스처 에셋이 없다.
    NoTexture,
    // boundsAlignActor가 가리키는 Actor가 World에 없다.
    AlignActorMissing,
    // 이 가상 텍스처를 쓰는 물체도, 맞출 Actor의 물체도 없다.
    NothingToCover,
    // 덮을 범위나 지형의 X 또는 Y 길이가 0이다.
    ZeroSize,
    // 지형에 맞추는 데 필요한 에셋을 읽지 못했다.
    TextureUnread,
    // 붙은 부모의 크기나 기울기 때문에 그 자리에 놓을 수 없다.
    ParentPlacement
};

} // namespace rocks::editor

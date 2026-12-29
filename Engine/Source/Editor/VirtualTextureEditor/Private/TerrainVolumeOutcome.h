#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Error.h>
#include <VirtualTextureEditor/VirtualTextureVolumeProblem.h>

namespace rocks::editor {

// 지형의 Create Volumes 한 번의 결과다(Docs/Design/VirtualTexture 9.1.4절). failure나 problem이
// None이 아니면 아무것도 만들지 않았고 나머지는 뜻이 없다.
struct TerrainVolumeOutcome {
    // 만든 볼륨의 수다.
    uint32 created = 0;
    // 만들었지만 가상 텍스처가 작아 texel을 지형의 정점에 맞추지 못한 볼륨의 수다.
    uint32 unaligned = 0;
    // 에셋을 읽지 못해 볼륨을 만들지 않은 가상 텍스처의 수다.
    uint32 unreadTextures = 0;
    // 크기를 알아내지 못해 세지 않은 메시 에셋의 수다. 볼륨 가운데 가장 많은 것이다.
    usize unreadMeshes = 0;
    // 볼륨을 놓을 수 없는 까닭이다.
    VirtualTextureVolumeProblem problem = VirtualTextureVolumeProblem::None;
    ErrorCode failure = ErrorCode::None;
    // 되돌리지 못해 일부가 남았는지다.
    bool isPartlyChanged = false;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

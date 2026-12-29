#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <MaterialSchema/MaterialShaderTraitsFixed.h>
#include <World/Materials/SceneMaterialRef.h>

namespace rocks::editor {

// 상태를 볼 때 World 밖에서 알아 올 것들이다(VirtualTextureStatus). 비어 있으면 모르는 것으로 본다.
struct VirtualTextureStatusQueries {
    // 장면이 그 머티리얼로 그리는 셰이더의 특성을 찾는다. 아직 준비하는 중이면 거짓이다.
    using FindTraits =
        Delegate<bool(const SceneMaterialRef&, material::MaterialShaderTraitsFixed&)>;

    FindTraits findTraits;
    // 열린 레벨을 고칠 때마다 달라지는 번호다(EditDocument::Revision). 비어 있으면 0이다.
    Delegate<uint64()> levelRevision;
    // 장면이 가상 텍스처를 그리는지다. 끄거나 장치가 못 하면 볼륨이 물체를 숨기지 않는다.
    Delegate<bool()> drawsVirtualTextures;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

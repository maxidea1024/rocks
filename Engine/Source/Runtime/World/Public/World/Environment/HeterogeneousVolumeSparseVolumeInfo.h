#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Object/AssetId.h>

namespace rocks {

// 이종 볼륨이 소비하는 sparse volume texture의 값이다(Docs/Design/Renderer 47.5g절 3 — UE
// OnSparseVolumeTextureChanged가 읽는 SVT 해상도·프레임 수). 머티리얼의 첫 SVT 파라미터에서
// 채운다(HV8b). sparseVolumeTexture는 null이 아니고 해상도 축 ≥ 1, 프레임 수 ≥ 1이어야 한다.
struct HeterogeneousVolumeSparseVolumeInfo {
    AssetId sparseVolumeTexture;
    IntVec3 volumeResolution{1, 1, 1};
    uint32 frameCount = 1;
};

} // namespace rocks

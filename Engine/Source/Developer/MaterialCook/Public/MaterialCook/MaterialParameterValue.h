#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <MaterialSchema/MaterialParameterMetadata.h>
#include <MaterialSchema/MaterialParameterType.h>

// 파라미터 하나의 값이다(Docs/Design/MaterialEditor 15.4절). 종류마다 쓰는 칸이 다르다.
namespace rocks {

struct MaterialParameterValue {
    // 수다. Scalar·StaticSwitch·DynamicBool·StaticEnum은 [0]이고(Bool은 0 또는 1),
    // Vector·DoubleVector는 네 성분, StaticComponentMask는 R·G·B·A가 0 또는 1이다.
    double numbers[material::MaterialParameterComponents] = {0.0, 0.0, 0.0, 0.0};
    // 에셋이다(Texture·SparseVolumeTexture·TextureCollection·RuntimeVirtualTexture·
    // ParameterCollection·Font의 AssetId 값). 없으면 null이다.
    Guid asset;
    // 글꼴 페이지다(Font만).
    int32 fontPage = 0;
};

// type 파라미터에서 두 값이 같은가다. 그 종류가 쓰지 않는 칸은 보지 않는다.
ROCKS_MATERIALCOOK_API bool
SameMaterialParameterValues(material::MaterialParameterType type,
                            const MaterialParameterValue& left,
                            const MaterialParameterValue& right) noexcept;

} // namespace rocks

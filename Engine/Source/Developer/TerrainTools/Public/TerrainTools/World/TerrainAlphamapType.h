#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 새 지형에 함께 가져온 weight 파일들의 값이 뜻하는 것이다(Docs/Design/Terrain 8.10.6절, UE
// ELandscapeImportAlphamapType).
ROCKS_ENUM()
enum class TerrainAlphamapType : uint8 {
    // 파일의 값이 그 layer의 weight다.
    Additive ROCKS_ENUMERATOR(
        DisplayName = "Additive",
        Help = "Each file holds the weight of its layer, and the weights add up to 100%.") = 0,
    // 파일의 값이 위 layer들이 남긴 자리 가운데 차지하는 비율이다(ResolveLayeredWeights).
    Layered ROCKS_ENUMERATOR(DisplayName = "Layered",
                             Help = "Each file holds how much its layer covers of what the layers "
                                    "above it leave.") = 1
};

} // namespace rocks

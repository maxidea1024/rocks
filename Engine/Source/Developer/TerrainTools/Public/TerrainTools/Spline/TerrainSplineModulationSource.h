#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

struct TerrainSplineModulation;

// spline layer의 갱신(TerrainSplineLayerUpdate)이 칠 layer의 감쇠 변조를 묻는 곳이다(Docs/Design/
// Terrain 8.12.3절). layer info와 텍스처는 에셋이라 TerrainTools가 직접 불러오지 않는다: 에디터가
// 에셋을 열어 답한다.
//
// 스레드: World의 게임 스레드에서만 불린다.
class TerrainSplineModulationSource {
public:
    // 칠 layer info의 변조다. 변조 텍스처가 없거나 변조를 껐으면 null이다. 포인터는 갱신 한 번
    // 동안 유효해야 한다. 오류(layer info나 텍스처를 읽지 못함, 없는 channel)면 갱신은 그 칠
    // layer의 weight를 지금 것으로 둔다.
    virtual Result<const TerrainSplineModulation*> Find(const AssetId& layerInfo) noexcept = 0;

protected:
    ~TerrainSplineModulationSource() = default;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

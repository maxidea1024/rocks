#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

// Erosion 도구가 칠 layer의 단단함(TerrainLayerInfo::hardness)을 묻는 소스다(Docs/Design/Terrain
// 8.9.5절). 에디터는 연 에셋에서, 시험은 테이블로 답한다.
//
// 사용 예(하나만 아는 구현):
//   Result<float> FindHardness(const AssetId& id) noexcept override {
//       return id == rock ? Result<float>::Success(0.8f)
//                         : Result<float>::Failure(ErrorCode::NotFound);
//   }
//
// 수명: 빌려 쓰는 쪽(TerrainSculptStroke)보다 오래 살아야 한다. 스레드: World 게임 스레드에서만
// 불린다.
class TerrainLayerHardnessSource {
public:
    // layerInfo의 단단함(0–1)이다. 0은 그대로 깎이고 1은 깎이지 않는다. 실패하면 그 오류를
    // 돌려준다(도구의 적용이 실패한다).
    virtual Result<float> FindHardness(const AssetId& layerInfo) noexcept = 0;

protected:
    ~TerrainLayerHardnessSource() = default;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

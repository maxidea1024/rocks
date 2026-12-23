#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/Color.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

// Layer Usage 보기 모드가 칠 layer의 표시 색(TerrainLayerInfo::layerUsageDebugColor)을 묻는
// 소스다(Docs/Design/Terrain 7.8.4절). 에디터는 연 에셋에서, 시험은 테이블로 답한다. 한 번 답한
// 색은 TerrainWorldDisplay::LayerColorsChanged까지 다시 묻지 않는다.
//
// 사용 예(하나만 아는 구현):
//   Result<LinearColor> Find(const AssetId& id) noexcept override {
//       return id == rock ? Result<LinearColor>::Success(gray)
//                         : Result<LinearColor>::Failure(ErrorCode::NotFound);
//   }
//
// 수명: TerrainWorldDisplay보다 오래 살아야 한다. 스레드: World 게임 스레드에서만 불린다.
class TerrainLayerColorSource {
public:
    // layerInfo의 표시 색이다. 실패하면 그 오류를 돌려준다(표시는 자홍색으로 그리고 Warning을 한
    // 번 남긴다).
    virtual Result<LinearColor> Find(const AssetId& layerInfo) noexcept = 0;

protected:
    ~TerrainLayerColorSource() = default;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

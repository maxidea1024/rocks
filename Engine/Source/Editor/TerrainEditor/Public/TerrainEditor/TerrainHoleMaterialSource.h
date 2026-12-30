#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <TerrainMaterial/TerrainHoleMasking.h>

namespace rocks {

// 지형 머티리얼이 구멍을 뚫을 수 있는지 답하는 소스다(Docs/Design/Terrain 14.7.4절 TN5f2).
// TerrainEditorHoleCheck가 묻는다. 에디터에서는 TerrainEditorHoleMaterials가 에셋을 열어 답하고,
// 시험은 테이블로 답한다.
class TerrainHoleMaterialSource {
public:
    // material(null이 아니다)의 답이다. 오류는 에셋을 읽지 못한 이유다. 로그는 부르는 쪽이 남긴다.
    virtual Result<TerrainHoleMasking> Find(const AssetId& material) noexcept = 0;

protected:
    ~TerrainHoleMaterialSource() = default;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

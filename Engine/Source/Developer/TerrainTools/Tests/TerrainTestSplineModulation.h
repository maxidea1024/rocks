#pragma once

// spline layer 갱신 시험의 변조 소스다(Docs/Design/Terrain 8.12.3절). 어느 칠 layer에도 변조가
// 없다. 상태가 없어 하나를 나눠 쓴다.
//
// 사용 예:
//   TerrainEditorMerge merge(world, history, paintLayers, TerrainTestCollision(),
//                            TerrainTestSplineModulation());

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <TerrainTools/Spline/TerrainSplineModulation.h>
#include <TerrainTools/Spline/TerrainSplineModulationSource.h>

namespace rocks::test {

class TerrainNoSplineModulation final : public TerrainSplineModulationSource {
public:
    Result<const TerrainSplineModulation*> Find(const AssetId& layerInfo) noexcept override {
        (void)layerInfo;
        return Result<const TerrainSplineModulation*>::Success(nullptr);
    }
};

// 나눠 쓰는 소스다.
inline TerrainSplineModulationSource& TerrainTestSplineModulation() noexcept {
    static TerrainNoSplineModulation source;
    return source;
}

} // namespace rocks::test

#endif // ROCKS_WITH_EDITOR_DATA

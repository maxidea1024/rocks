#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <TerrainTools/Spline/TerrainAssetSplineModulation.h>
#include <TerrainTools/World/TerrainOpenedAsset.h>

namespace rocks {

class EditorPackageSet;

// 칠 layer info의 spline 감쇠 변조를 에디터 패키지로 답한다(Docs/Design/Terrain 8.12.3절). 편집
// World 없이 지형을 만들고 저장하는 commandlet, 자동화, 절차 생성이 쓴다. 편집 World는
// TerrainEditorSplineModulation을 쓴다. 읽는 규칙과 오류는 TerrainAssetSplineModulation과 같고,
// 여는 오류는 EditorPackageSet::Open의 것이다(색인에 없음 NotFound 등). 연 패키지는 packages가
// 쥔다.
//
// 사용 예:
//   TerrainPackageSplineModulation modulation(project.Packages());
//   auto done = TerrainSplineLayerUpdate::Process(world, terrainGuid, modulation, outcome);
//
// 수명: packages를 빌리고 먼저 부순다. 스레드: packages의 소유 스레드이자 World의 게임 스레드에서만
// 부른다.
class ROCKS_TERRAINTOOLS_API TerrainPackageSplineModulation final
    : public TerrainAssetSplineModulation {
public:
    explicit TerrainPackageSplineModulation(EditorPackageSet& packages) noexcept
        : packages_(packages) {
    }

private:
    Result<TerrainOpenedAsset> Open(const AssetId& asset) noexcept override;

    EditorPackageSet& packages_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

#pragma once

#include <Base/Types.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <TerrainEditor/Tools/TerrainEditorControlType.h>
#include <TerrainEditor/Tools/TerrainRegionToolValues.h>
#include <TerrainTools/Brush/TerrainBrushImageValues.h>
#include <TerrainTools/World/TerrainAlphamapType.h>
#include <TerrainTools/World/TerrainImportTransform.h>
#include <TerrainTools/World/TerrainMirrorValues.h>
#include <TerrainTools/World/TerrainPaintValues.h>
#include <TerrainTools/World/TerrainRegionGrid.h>
#include <TerrainTools/World/TerrainResizeMode.h>
#include <TerrainTools/World/TerrainSculptValues.h>

namespace rocks {

// 사용자 층에 저장하는 지형 편집 설정이다(Docs/Design/Terrain 7.9.4절 — UE ULandscapeEditorObject의
// Load·Save, ULevelEditorViewportSettings의 LandscapeEditorControlType). Editor branch의 설정
// struct라 값은 `<UserData>/<Project>/Config/Editor.json`에 저장된다. 모드를 켤 때 읽어
// TerrainToolSettings에 넣고, 끝낼 때 바뀐 값을 저장한다. 도구 값의 저장 자리인 필드는 Edit가
// 아니라 설정 화면에 보이지 않는다. TerrainEditor 모듈이 등록한다.
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "TerrainEditor"), DisplayName = "Terrain Editor",
             Help = "How the terrain editing mode uses the mouse.")
struct TerrainEditorUserSettings {
    ROCKS_GENERATED_BODY()

    explicit TerrainEditorUserSettings(Allocator& allocator) noexcept
        : material(allocator), brushTexture(allocator), layerInfoFolder(allocator) {
    }

    // 지형 도구를 쓸 때 Ctrl을 어떻게 보는가다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Controls",
                   DisplayName = "Terrain Editor Control Type",
                   Help = "Whether the terrain tools need the Ctrl key.")
    TerrainEditorControlType terrainEditorControlType = TerrainEditorControlType::IgnoreCtrl;

    // 새 지형에 마지막으로 쓴 머티리얼의 패키지 경로다. 비면 프로젝트 설정
    // TerrainSettings::defaultTerrainMaterial을 쓴다.
    ROCKS_PROPERTY(UserConfig) String material;

    // component 붓의 한 변 칸 수다(범위 밖 값은 읽을 때 자른다).
    ROCKS_PROPERTY(UserConfig) int32 brushComponentSize = 1;

    // component 붓이 바깥 정점 줄까지 고친다.
    ROCKS_PROPERTY(UserConfig) bool brushComponentIncludesBorder = true;

    // Alpha와 Pattern 붓이 쓰는 텍스처의 패키지 경로다. 비면
    // TerrainToolSettings::DefaultBrushTexture를 쓴다.
    ROCKS_PROPERTY(UserConfig) String brushTexture;

    // Alpha와 Pattern 붓이 그림을 놓는 값이다(범위 밖 값은 읽을 때 자른다).
    ROCKS_PROPERTY(UserConfig) TerrainBrushImageValues brushImage;

    // Sculpt 도구들의 값이다(범위 밖 값은 읽을 때 자른다).
    ROCKS_PROPERTY(UserConfig) TerrainSculptValues sculpt;

    // Paint 도구들의 값이다(범위 밖 값은 읽을 때 자른다).
    ROCKS_PROPERTY(UserConfig) TerrainPaintValues paint;

    // Mirror 도구의 값이다(범위 밖 값은 읽을 때 자른다). 선의 자리는 저장하지 않는다.
    ROCKS_PROPERTY(UserConfig) TerrainMirrorValues mirror;

    // Copy/Paste 도구의 값이다(모르는 값은 읽을 때 기본값이 된다). 상자의 자리는 저장하지 않는다.
    ROCKS_PROPERTY(UserConfig) TerrainRegionToolValues region;

    // 새 지형의 region 한 변의 component 수다(범위 밖 값은 읽을 때 자른다).
    ROCKS_PROPERTY(UserConfig) int32 newRegionGridSize = TerrainRegionGrid::DefaultSize;

    // Resize 도구가 새 component 크기를 지형에 맞추는 방식이다(모르는 값은 읽을 때 Expand가 된다).
    ROCKS_PROPERTY(UserConfig) TerrainResizeMode resizeMode = TerrainResizeMode::Expand;

    // Import/Export 도구가 크기가 다른 파일을 넣는 방식이다(모르는 값은 읽을 때 Expand가 된다).
    // 놓는 자리는 저장하지 않는다.
    ROCKS_PROPERTY(UserConfig)
    TerrainImportTransform importTransform = TerrainImportTransform::Expand;

    // 새 지형에 함께 가져올 weight 파일들의 뜻이다(모르는 값은 읽을 때 Additive가 된다).
    ROCKS_PROPERTY(UserConfig)
    TerrainAlphamapType alphamapType = TerrainAlphamapType::Additive;

    // Sculpt 탭의 붓이 누른 채 멈춰 있어도 이어서 적용한다.
    ROCKS_PROPERTY(UserConfig) bool applyWithoutMovingSculpt = true;

    // Paint 탭의 것이다.
    ROCKS_PROPERTY(UserConfig) bool applyWithoutMovingPaint = true;

    // 새 layer info를 layerInfoFolder에 둔다. 끄면 레벨 옆의 공유 에셋 폴더다.
    ROCKS_PROPERTY(UserConfig) bool usesLayerInfoFolder = false;

    // 새 layer info를 두는 폴더의 논리 경로다.
    ROCKS_PROPERTY(UserConfig) String layerInfoFolder;

    // 지형에 칠하지 않은 layer도 목록에 보인다.
    ROCKS_PROPERTY(UserConfig) bool showsUnusedLayers = true;

    // Splines 도구가 잇거나 복제한 점을 이웃을 따라 돌린다.
    ROCKS_PROPERTY(UserConfig) bool splineAutoRotates = true;

    // Splines 도구의 자동 회전이 늘 앞쪽을 따른다.
    ROCKS_PROPERTY(UserConfig) bool splineRotatesForward = false;
};

} // namespace rocks

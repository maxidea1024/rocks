#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Terrain/Layers/TerrainLayerBlendMethod.h>

namespace rocks {

// 지형 프로젝트 설정이다(Docs/Design/Terrain 7.5절 끝 — UE ULandscapeSettings,
// L/Public/LandscapeSettings.h:97–167, 기본값과 범위는 UE와 같다). Engine branch의 설정 struct라
// 값은 프로젝트 층(`<Project>/Config/Engine.json5`)에 저장된다. Terrain 모듈 수명 객체의
// RegisterSettings가 등록하고 편집 도구·새 지형 만들기가 FindRegisteredSettings로 읽는다.
//
// 에셋 칸 둘(defaultTerrainMaterial·defaultLayerInfoObject)은 패키지 경로 문자열이다(UE
// TSoftObjectPtr의 경로 저장 — MapsSettings처럼, 빈 문자열은 지정 안 함). 범위(Min·Max)는 UE
// ClampMin·ClampMax다. 설정 파일을 손으로 고쳐 범위 밖이 된 층은 Validate가 거부한다(조용히 자르지
// 않는다 — NavigationSettings와 같은 규칙).
//
// UE에서 들이지 않는 값: bRestrictiveMode(transient — 편집 모드 상태, TN6), LandscapeDirtyingMode
// (Strata 저장 규칙), HLODMaxTextureSize(TN14), FoliageLandscapeSnappingMode(식생은 문서 밖).
//
// 사용 예:
//   TerrainSettings settings(allocator);
//   const int32 layers = settings.maxNumberOfLayers;   // 8
ROCKS_STRUCT(Settings(Branch = "Engine", Section = "Terrain"), DisplayName = "Terrain",
             Help = "Terrain editing settings.")
struct TerrainSettings {
    ROCKS_GENERATED_BODY()

    explicit TerrainSettings(Allocator& allocator) noexcept
        : defaultTerrainMaterial(allocator), defaultLayerInfoObject(allocator) {
    }

    // edit layer 수 상한이다(UE MaxNumberOfLayers, 1–32).
    ROCKS_PROPERTY(Edit, Category = "Edit Layers", Min = 1, Max = 32,
                   Help = "This option controls the maximum editing layers that can be added to a "
                          "Terrain.")
    int32 maxNumberOfLayers = 8;

    // 자동 edit layer 만들기 때 순서를 고르는 대화상자를 띄우는지다(UE
    // bShowDialogForAutomaticLayerCreation).
    ROCKS_PROPERTY(Edit, Category = "Edit Layers",
                   Help = "When true, automatic edit layer creation pops up a dialog where the new "
                          "layer can be reordered relative to other layers.")
    bool showDialogForAutomaticLayerCreation = true;

    // 지형 한 변의 최대 component 수다(UE MaxComponents).
    ROCKS_PROPERTY(Edit, Category = "Configuration",
                   Help = "Maximum dimension of a Terrain in components.")
    int32 maxComponents = 256;

    // 가져오기 이미지 캐시의 최대 크기(MiB)다(UE MaxImageImportCacheSizeMegaBytes, 1–1024 — TN11).
    ROCKS_PROPERTY(Edit, Category = "Configuration", Min = 1, Max = 1024,
                   Help = "Maximum size of the import image cache in MB.")
    uint32 maxImageImportCacheSizeMegaBytes = 256;

    // 칠 도구 세기의 거듭제곱이다(UE PaintStrengthGamma, 0–10).
    ROCKS_PROPERTY(Edit, Category = "Configuration", Min = 0, Max = 10,
                   Help = "Exponent for the Paint Tool Strength.")
    float paintStrengthGamma = 2.2f;

    // 칠하기 시작의 느린 증가를 끄는지다(UE bDisablePaintingStartupSlowdown).
    ROCKS_PROPERTY(Edit, Category = "Configuration", Help = "Disable painting startup slowdown.")
    bool disablePaintingStartupSlowdown = true;

    // 제한 모드에서 지형 한 변의 최대 해상도다(UE SideResolutionLimit — config만, 편집 화면 없음).
    ROCKS_PROPERTY()
    int32 sideResolutionLimit = 2048;

    // 새 지형 화면에 미리 채우는 머티리얼 패키지 경로다(UE DefaultLandscapeMaterial).
    ROCKS_PROPERTY(Edit, Category = "Materials",
                   Help = "Default Terrain material will be prefilled when creating a new "
                          "Terrain. Package path, empty for none.")
    String defaultTerrainMaterial;

    // 새 layer info가 사본으로 삼는 layer info 패키지 경로다(UE DefaultLayerInfoObject).
    ROCKS_PROPERTY(Edit, Category = "Target Layers",
                   Help = "Default layer info object. Package path, empty for none.")
    String defaultLayerInfoObject;

    // 붓 크기 슬라이더의 최대값이다(UE BrushSizeUIMax).
    ROCKS_PROPERTY(Edit, Category = "Configuration",
                   Help = "Maximum size that can be set via the slider for the Terrain sculpt and "
                          "paint brushes.")
    float brushSizeUiMax = 8192.0f;

    // 붓 크기를 손으로 넣을 때의 최대값이다(UE BrushSizeClampMax).
    ROCKS_PROPERTY(Edit, Category = "Configuration",
                   Help = "Maximum size that can be set manually for the Terrain sculpt and paint "
                          "brushes.")
    float brushSizeClampMax = 65536.0f;

    // 속성을 끄는 동안(Interactive 변경) edit layer 병합을 하는지다(UE
    // bShouldUpdateEditLayersDuringInteractiveChanges — 5.1절 9).
    ROCKS_PROPERTY(Edit, Category = "Edit Layers",
                   Help = "Allows the Terrain to be updated when performing an interactive change "
                          "(e.g. when changing an edit layer's alpha).")
    bool updateEditLayersDuringInteractiveChanges = false;

    // spline 점 아이콘의 world Z 오프셋이다(UE SplineIconWorldZOffset, 0 이상 — TN12).
    ROCKS_PROPERTY(Edit, Category = "Spline", Min = 0, Units = "Centimeters",
                   Help = "Offset in Z for the Terrain spline point icon in world space.")
    float splineIconWorldZOffset = 100.0f;

    // spline 조절점 아이콘의 화면 크기다(UE SplineIconScale, 32 이상 — TN12).
    ROCKS_PROPERTY(Edit, Category = "Spline", Min = 32,
                   Help = "Size of the Terrain spline control point icon in the viewport.")
    float splineIconScale = 125.0f;

    // 칠 layer 썸네일을 보이는지다(UE bDisplayTargetLayerThumbnails — 7.5절 5).
    ROCKS_PROPERTY(Edit, Category = "Target Layers",
                   Help = "When true, each target layer will have a representative thumbnail in "
                          "Terrain mode.")
    bool displayTargetLayerThumbnails = true;

    // 지형 모드 동안 TAA를 끄는지다(UE bDisableTemporalAntiAliasingInLandscapeMode — TN6).
    ROCKS_PROPERTY(Edit, Category = "Configuration",
                   Help = "When true, temporal anti-aliasing will be inactive while in Terrain "
                          "mode.")
    bool disableTemporalAntiAliasingInTerrainMode = true;

    // 새 layer info의 섞기 방식이다(UE TargetLayerDefaultBlendMethod — defaultLayerInfoObject가
    // 없을 때만 쓴다).
    ROCKS_PROPERTY(Edit, Category = "Target Layers",
                   Help = "Target layer blend method to use for newly created Terrain Layer Info "
                          "assets. Only used when the default layer info object isn't set.")
    TerrainLayerBlendMethod targetLayerDefaultBlendMethod = TerrainLayerBlendMethod::None;

    // 설정 문맥이 층을 게시할 때 부른다(Validate 훅 — 어긴 층은 얹을 때 거부한다). 검사:
    // maxNumberOfLayers 1–32, maxComponents·sideResolutionLimit 1 이상,
    // maxImageImportCacheSizeMegaBytes 1–1024, paintStrengthGamma 유한한 0–10, brushSizeUiMax·
    // brushSizeClampMax 유한한 양수, splineIconWorldZOffset 유한한 0 이상, splineIconScale 유한한
    // 32 이상, targetLayerDefaultBlendMethod 알려진 값. 오류: 어기면 InvalidArgument(칸 이름을
    // 담은 Warning을 남긴다).
    // 예: if (!TerrainSettings::Validate(settings)) { /* 층 거부 */ }
    ROCKS_TERRAIN_API static Result<void> Validate(const TerrainSettings& settings) noexcept;
};

} // namespace rocks

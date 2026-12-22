# 지형 — 7. 편집 모드와 화면

[목차](README.ko.md)

## 7. 편집 모드와 화면

### 7.1 UE 5.8 방식(확인한 사실)

1. **모드 등록.** `FEdModeLandscape`는 옛 `FEdMode`(`LE/Private/LandscapeEdMode.h:264–265`)이고 `FEditorModeRegistry::RegisterMode`로 등록된다(`LE/Private/LandscapeEditorModule.cpp:87`, 해제 :193). `RequiresLegacyViewportInteractions()`가 참이다(:478). viewport 입력은 모드가 먼저 받는다: `InputKey`·`MouseMove`·`CapturedMouseMove`·`StartTracking`·`EndTracking`·`HandleClick`·`InputDelta`·`Tick`·`Render`(장면 위 선)·`DrawHUD`·`GetCursor`·편집 명령(Duplicate·Delete·Cut·Copy·Paste) 가로채기·gizmo 축 지정(:385–495).
2. **도구 모드·도구.** Manage{NewLandscape, Select, AddComponent, DeleteComponent, MoveToLevel, ResizeLandscape, Splines, ImportExport, BlueprintBrush}, Sculpt(대상 Heightmap·Visibility){Sculpt, Erase, Smooth, Flatten, Ramp, Noise, Erosion, HydraErosion, Visibility, Mask, CopyPaste, Mirror}, Paint(대상 Weightmap){Paint, Smooth, Flatten, Noise, Visibility, Mask}(`LandscapeEdMode.cpp:216–263`). 서로 다른 도구는 22개다. 도구 객체 생성은 132–151행.
3. **누르기 흐름**(`LandscapeEdMode.cpp:2015–2093`). 왼쪽 단추 누름 + 카메라 조작 중 아님(가운데·오른쪽 단추·Alt 아님) + gizmo 축 없음 + Ctrl 규칙(편집기 설정 `LandscapeEditorControlType` — IgnoreCtrl·RequireCtrl·RequireNoCtrl, 기본 IgnoreCtrl — `UnrealEd/Classes/Settings/LevelEditorViewportSettings.h:47–52·326`, `BaseEditorPerProjectUserSettings.ini:341`) 또는 펜 압력 > 0이면 지형 trace → 고른 edit layer를 고칠 수 있는지 검사(아니면 놓을 때 이유를 알림) → 포인터 capture → `BeginTool`. 도구가 켜져 있는 동안 다른 입력은 모두 먹는다. 놓으면 `EndTool`·capture 해제. `,`·`.`는 같은 도구 모드 안 이전·다음 도구(:2097–2140).
4. **trace**(`LandscapeTrace` — :1291–1340). 도구 자체 trace(`HitTrace`)가 먼저이고, 아니면 World line trace(ECC_Visibility)다. 지형 component에는 편집기 전용 충돌 형상이 하나 더 있어 이 trace만 맞는다(주석 :1316–1317). 맞지 않으면 도구가 원하면 구 trace를 쓴다.
5. **단축키**(`LE/Private/LandscapeEditorCommands.cpp:134–143`): `]`·`[` 붓 크기, Ctrl+Shift+`]`·`[` 감쇠, Ctrl+`]`·`[` 세기, Ctrl+Alt+오른쪽 끌기 = 크기(좌우)·감쇠(상하). 보기 모드 명령(LOD·layer 사용·Layer Density·Layer Debug·Layer Contribution·Wireframe on Top — `:125–131`).
6. **화면.** 모드 toolkit `SLandscapeEditor`가 Modes 패널에 도구 모드 탭·도구 막대·붓 고르기와 설정 객체(`ULandscapeEditorObject` — `LE/Public/LandscapeEditorObject.h:316–792`)의 Details를 띄운다. Details는 사용자 정의 배치로 나눈다: NewLandscape, ImportExport, ResizeLandscape, TargetLayers(칠 layer 목록), EditLayersStack, LayersBrushStack, AlphaBrush, CopyPaste, MiscTools, Blueprint(`LE/Private/LandscapeEditorDetailCustomization_*.cpp`).
7. **edit layer 메뉴**(`LandscapeEditorDetailCustomization_EditLayers.cpp:429–607`): Edit Layers{Delete, Collapse, Collapse All Layers}, Visibility{Show/Hide Selected, Show Only Selected, Show All Layers}, Brushes{Assign Existing Brush}, Data{Clear(대상별)}. 불가능한 항목은 이유 글을 툴팁에 보인다(:28–148).
8. **viewport 표시.** 붓 모양은 지형 위에 그리는 붓 머티리얼(`ULandscapeComponent` 편집 머티리얼 — 3.9절)이고, 선택 영역·mask·gizmo·spline도 같다.

### 7.2 Rocks에 지금 없는 것

| 필요한 것 | UE | 지금 Rocks | 요청 |
| --- | --- | --- | --- |
| 편집 모드 틀(등록·전환·입력 먼저 받기·장면 위 그리기·toolkit 패널) | `FEditorModeRegistry`·`FEdMode`·`UEdMode`·Modes 패널·모드 콤보 | 설계 있음([Strata 49장](../RocksStrata/49-EditorModes.ko.md)) | TNR11 |
| viewport 입력 넘김·포인터 capture | `FEditorViewportClient` | ST9b2 `EditorViewportNavigation`(카메라만) | TNR11 |
| 장면 위 선·도형(붓 원·spline 선) | `FPrimitiveDrawInterface` | 렌더러 편집 표시(RS13 simple element 묶음) — 지형 표면 칠은 TNR5 | TNR5 |
| picking·gizmo | hit proxy·`FWidget` | ST9c(SP-RN2) 대기 | ST9c |
| 펜 압력 | `FViewport::GetTabletPressure` | 없음 | TNR12(뒤로 미룸 — 압력 1) |
| Details 사용자 정의 배치 | `IDetailCustomization` | 있음(Strata ST6d) | — |
| component Details | 구성 요소 트리 | 구성 요소 트리(ST9b) 전에는 Inspector가 component 필드를 보이지 않음([Inspector](../RocksStrata/29-Inspector.ko.md) STD116) | ST9b |
| 편집기 설정 | `ULevelEditorViewportSettings` | 설정 편집기(Strata 31장) | — |

### 7.3 편집 모드 틀(TNR11 — Strata 새 장의 요구)

틀 자체의 설계는 [Strata 49장](../RocksStrata/49-EditorModes.ko.md)이다. 이름과 세부가 다르면 49장이 맞다. 지형이 요구하는 최소 계약은 이렇다. UE `UEdMode`·`FEdMode`의 뜻을 따른다.

- **등록.** 기능 모듈이 `EditorModeManager::Register`(id, 표시 이름, 아이콘, 순서, 만드는 함수)로 모드를 등록하고 모듈 내림 때 뗀다(UE `FEditorModeRegistry`). 기본 모드는 Select(UE `EM_Default`)이고 메인 툴바 모드 콤보(Strata 20장 — "Selection Mode")가 목록을 보인다. 단축키는 UE 규칙이다: 보이는 모드에 순서대로 Shift+1…Shift+9(`Editor/LevelEditor/Private/LevelEditorModesActions.cpp:18–42`).
- **수명.** 레벨 편집기에 활성 모드 하나(UE는 여러 개가 함께 켜질 수 있으나 지형은 혼자 쓴다 — 첫 판은 하나). `Enter`·`Exit`·`Tick(dt)`.
- **입력.** viewport 요소가 포인터·키 이벤트를 활성 모드에 먼저 주고, 모드가 먹지 않으면 카메라 조작(`EditorViewportNavigation`)과 선택으로 간다. 모드는 포인터 capture를 요청할 수 있다. 입력 이벤트는 viewport 좌표·modifier·단추·펜 압력(없으면 1)을 담는다.
- **ray.** viewport가 화면 좌표 → World ray(원점·방향, UE `FSceneView::DeprojectScreenToWorld`)를 준다. 같은 카메라 행렬을 view 채우기(`EditorViewportViewDesc`)와 함께 쓴다.
- **그리기.** 모드는 프레임마다 편집 표시(선·원·상자 — 렌더러 simple element 묶음)를 낸다. 지형 표면을 따르는 붓·mask 표시는 지형 렌더의 편집 표시 상태로 낸다(3.9절 — TNR5).
- **toolkit 패널.** 모드는 Modes 패널(UE 기본 배치의 왼쪽 위 탭 — `LevelEditor` 배치)에 자기 화면을 넣는다. 모드가 바뀌면 패널 내용이 바뀐다. 패널 자리·크기는 UE 기본 배치를 그대로 따른다(UI placement 규칙).
- **편집 명령 가로채기.** Delete·Copy·Paste·Duplicate·Cut를 모드가 먼저 받을 수 있다(spline 점 지우기·spline 텍스트 복사·붙이기·Copy/Paste 도구).
- **선택 막기.** 모드가 Actor 선택을 거부·대신 처리할 수 있다(UE `IsSelectionAllowed` — 지형 모드는 spline 편집 중 Actor 선택을 막는다).

### 7.4 TerrainEditMode

`TerrainEditor` 모듈의 `TerrainEditMode`가 UE 1·2·3을 그대로 옮긴다.

- **도구 모드·도구**는 UE 2의 테이블 그대로다(빠진 도구: BlueprintBrush는 TN15 script brush, MoveToLevel은 Move to Region — World Partition 영역 이동, 9장). 그래서 도구는 21개다. 도구 목록과 순서는 `,`·`.` 동작과 툴바 순서를 정하므로 UE 순서를 지킨다.
- **대상.** 현재 지형(`TerrainInfo`), 대상 종류(Height·Weight·Visibility), 칠 layer, 고른 edit layer — UE `FLandscapeToolTarget`.
- **누르기 흐름**은 UE 3 그대로다. Ctrl 규칙은 편집기 설정 `Level Editor › Viewports › Terrain Editor Control Type`(기본 IgnoreCtrl)이다.
- **trace(TND14).** 붓 위치는 물리 trace가 아니라 `TerrainWorldSubsystem::RayCast(terrainGuid, worldOrigin, worldDirection, maxDistance)`(2.7절 TN2c2b) — 병합된 최종 높이(5장 결과, 정점 격자 전체 해상도)와 직접 교차한다. 높이 범위 상자 계층(component → 4×4 칸 블록 → 칸 — `TerrainHeightQuery`가 만들 때 구한 범위, 4.4절 TN1f 세부)으로 좁힌 뒤 칸마다 두 삼각형(대각선 규칙 4.4절)과 교차한다. UE는 편집기 전용 충돌 형상을 하나 더 두지만, Rocks는 편집 중 높이가 바뀔 때 충돌 갱신을 기다리지 않고 같은 프레임 값으로 맞춘다. 맞지 않을 때의 구 trace(도구가 원할 때)는 UE와 같다.
- **Tick.** 단추가 눌린 동안 포인터가 움직이면 도구를 적용한다. 포인터가 멈춰도 적용할지는 도구 모드마다 따로다: Sculpt는 `applyWithoutMovingSculpt`(기본 참), Paint는 `applyWithoutMovingPaint`(기본 끔)이다(UE `bApplyWithoutMovingSculpt`·`bApplyWithoutMovingPaint` — `LandscapeEditorObject.cpp` 생성자). Sculpt 세기만 min(dt, 0.1)을 곱한다(8.2절).
- **단축키**는 UE 5 그대로, 명령 등록부(Strata 26장)에 `TerrainEditor` 묶음으로 둔다.
- **Undo 묶음.** 누르기 하나 = Transaction 하나(5.7절). Transaction 제목은 "Terrain Editing: {도구 표시 이름}"이다(UE "Landscape Editing: {0}" — `LE/Private/LandscapeEdModeBrushes.cpp:30`, Ramp·Mirror는 "Terrain Editing: Add ramp"·"Terrain Editing: Mirror Terrain" — UE `LandscapeEdModeRampTool.cpp:501`·`LandscapeEdModeMirrorTool.cpp:527`).

### 7.5 화면(TerrainEditor 패널)

UE `SLandscapeEditor`의 배치를 따른다. 위에서 아래로:

1. 도구 모드 탭(Manage·Sculpt·Paint).
2. 도구 막대(아이콘 + 이름, 도구 모드마다). 아이콘은 `Engine/Content/Editor/Icons/Terrain/`에 SVG로 만든다(UE 아이콘 이름 대응 테이블은 TN6 문서에).
3. 붓 고르기(붓 집합 — 8.1절).
4. 설정 Details: 설정 객체 `TerrainToolSettings`(UE `ULandscapeEditorObject`)의 필드를 도구마다 보이고 숨긴다(UE `EditCondition`·사용자 정의 배치). 사용자 정의 배치는 UE 6의 목록과 같은 단위로 만든다: New, ImportExport, Resize, TargetLayers, EditLayersStack, AlphaBrush, CopyPaste, MiscTools.
5. **TargetLayers.** 칠 layer 행(썸네일 — 머티리얼에서 그 layer만 1로 그린 미리보기, `TerrainSettings::displayTargetLayerThumbnails`가 끄면 숨김, 이름, layer info 에셋 칸, 메뉴: Create Layer Info·Fill Layer·Clear Layer·Import·Export·Rebuild Material Instances·Delete), Heightmap·Visibility 행, 정렬(UE `ELandscapeLayerDisplayMode` — Default·Alphabetical·UserSpecific), 쓰지 않는 layer 보이기(`ShowUnusedLayers` 참).
6. **EditLayersStack.** edit layer 목록(이름 편집·보이기·잠금·alpha·blend 모드·끌어 순서 바꾸기)과 더하기 단추. 오른쪽 단추 메뉴는 UE 7 그대로: Edit Layers{Delete, Collapse, Collapse All Layers}, Visibility{Show/Hide Selected, Show Only Selected, Show All Layers}, Data{Clear(높이·칠 layer 전부·칠 layer 하나)}. Brushes 묶음은 TN15(스크립트 brush) 때 더한다. 불가능한 항목은 UE 이유 글을 툴팁에 보인다. 각 항목은 5.5절 조작 테이블을 부른다. 상한 8에 이르면 더하기 단추를 끈다.
7. 상태 줄: 오류 이유(예 "The selected edit layer is locked") — UE `ErrorReasonOnMouseUp` 문구.

`TerrainToolSettings` 기본값은 UE 생성자 값이다(`LE/Private/LandscapeEditorObject.cpp:36–125`):

- **도구 공통**: ToolStrength 0.3, PaintToolStrength 0.3, bUseWeightTargetValue 끔, WeightTargetValue 1, MaximumValueRadius 10000, bCombinedLayersOperation 참(5.1절 10).
- **Flatten·Terrace·Ramp**: FlattenMode Both, bUseSlopeFlatten 끔, bPickValuePerApply 끔, bUseFlattenTarget 끔, FlattenTarget 0, bShowFlattenTargetPreview 참, TerraceInterval 1, TerraceSmooth 0.0001, RampWidth 2000, RampSideFalloff 0.4.
- **Smooth·Erosion·Noise**: SmoothFilterKernelSize 4, bDetailSmooth 끔, DetailScale 0.3, ErodeThresh 64, ErodeSurfaceThickness 256, ErodeIterationNum 28, ErosionNoiseMode Lower, ErosionNoiseScale 60, bErosionUseLayerHardness 끔, RainAmount 128, SedimentCapacity 0.3, HErodeIterationNum 75, RainDistMode Both, RainDistScale 60, bHErosionDetailSmooth 참, HErosionDetailScale 0.01, NoiseMode Both(Both·Add·Sub — `LandscapeEditorObject.h:70–81`), NoiseScale 128.
- **영역·붙이기·대칭**: bUseSelectedRegion 참, bUseNegativeMask 참, PasteMode Both, bApplyToAllTargets 참, SnapMode None, bSmoothGizmoBrush 참, MirrorPoint 0, MirrorOp MinusXToPlusX.
- **새 지형·크기 바꾸기**: QuadsPerSection 63, SectionsPerComponent 1, ComponentCount 8×8, 위치 0·회전 0·scale 100, ImportAlphamapType Additive, Resize ConvertMode Expand, WorldPartitionGridSize 2, WorldPartitionRegionSize 16.
- **가져오기·내보내기**: bFlipYAxis 끔, bExportEditLayer 참, bExportSingleFile 끔, ImportExportMode LoadedOnly(`LandscapeEditorObject.h:632–654`).
- **붓**: BrushRadius 2048·PaintBrushRadius 2048, BrushFalloff 0.5·PaintBrushFalloff 0.5(Sculpt·Paint가 따로 — `GetCurrentToolBrushRadius`), bUseClayBrush 끔, bApplyWithoutMovingSculpt 참, bApplyWithoutMovingPaint 끔, AlphaBrushScale 0.5, bAlphaBrushAutoRotate 참, AlphaBrushRotation 0, AlphaBrushPan 0.5·0.5, bUseWorldSpacePatternBrush 끔, world-space pattern 설정(원점 0·회전 0·평면 끔·반복 크기 3200), AlphaTextureChannel Red(기본 alpha 텍스처는 엔진 콘텐츠 — UE `/Engine/EditorLandscapeResources/DefaultAlphaTexture` 대응), BrushComponentSize 1.
- **칠 layer 목록**: TargetDisplayOrder Default, 오름차순, ShowUnusedLayers 참.

설정은 프로젝트 사용자 설정에 저장한다(UE `config=EditorPerProjectUserSettings`).

`TerrainSettings`(프로젝트 설정 — UE `ULandscapeSettings`, `L/Public/LandscapeSettings.h`): maxNumberOfLayers 8(98), showDialogForAutomaticLayerCreation 참(102), maxComponents 256(105), paintStrengthGamma 2.2(111), disablePaintingStartupSlowdown 참(114), defaultLayerInfoObject(128), brushSizeUiMax 8192·brushSizeClampMax 65536(131·134), updateEditLayersDuringInteractiveChanges 끔(141), displayTargetLayerThumbnails 참(159), targetLayerDefaultBlendMethod None(165–167), sideResolutionLimit 2048(122 — restrictive mode에서만), defaultTerrainMaterial(125 — UE `DefaultLandscapeMaterial`, 새 지형 화면에 미리 채우는 값).

TN2a 세부(UE 목록과 다 맞춤 — `LandscapeSettings.h:97–167`):

- 더하는 UE 값: maxImageImportCacheSizeMegaBytes 256(1–1024, 108 — TN11 가져오기), splineIconWorldZOffset 100(0 이상, 151 — TN12), splineIconScale 125(32 이상, 155 — TN12), disableTemporalAntiAliasingInTerrainMode 참(163 — TN6 편집 모드).
- 범위: maxNumberOfLayers 1–32, paintStrengthGamma 0–10(UE ClampMin·ClampMax). 설정 파일을 손으로 고쳐 범위 밖이 된 층은 `TerrainSettings::Validate`(설정 문맥의 Validate 훅 — `NavigationSettings`와 같은 방식)가 얹을 때 거부하고 칸 이름을 담은 Warning을 남긴다(조용히 자르지 않는다). 검사: 위 범위와 더한 값의 범위, maxComponents·sideResolutionLimit 1 이상(UE는 범위가 없다 — 0 이하는 쓸 수 없는 값), 실수 칸은 유한(brushSizeUiMax·brushSizeClampMax는 양수), targetLayerDefaultBlendMethod는 알려진 값.
- 들이지 않는 UE 값: restrictiveMode(147, UE `transient` — 설정 파일 값이 아니고 편집 모드 상태다, TN6), LandscapeDirtyingMode(118 — Rocks 패키지 dirty는 Strata 저장 규칙이 정한다), HLODMaxTextureSize(137 — HLOD는 TN14가 더한다), FoliageLandscapeSnappingMode(144 — 식생은 이 문서 밖).
- defaultTerrainMaterial·defaultLayerInfoObject는 패키지 경로 문자열이다(UE `TSoftObjectPtr` 경로 저장 — `MapsSettings`처럼, 빈 문자열은 지정 안 함).
- 등록: `Terrain` 모듈 수명 객체의 `RegisterSettings`(Navigation과 같은 방식).

### 7.6 Details의 지형 Actor·component

`Terrain`·`TerrainRegion`은 일반 Inspector로 보인다. `TerrainComponent` 필드(component 단위 덮어쓰기 — 2.5절)는 구성 요소 트리(ST9b) 뒤에 보인다(7.2절). 공유 속성 meta(2.5절 — `TerrainInherited`는 region에서 읽기 전용, `TerrainOverridable`은 override 마커)를 Inspector가 그린다(TNR6). 지형 Actor Details에는 UE `FLandscapeProxyUIDetails`처럼 정보 행(component 수·정점 수·크기 cm)과 "Change Component Size"·"Recreate Collision" 단추를 둔다.

### 7.7 시험과 화면 확인

- `TerrainEditMode`의 누르기 흐름·Ctrl 규칙·`,`·`.`·단축키는 입력 열 시험으로(결정적, 시간 의존 없음 — Tick dt를 시험이 준다).
- 패널은 Strata self-test·snapshot으로 확인하고 push 전 화면을 직접 본다.
- 실제 UI 경로 확인: 새 지형 만들기 → Sculpt 한 번 누르기 → Undo → 저장·다시 열기가 같다(12장).

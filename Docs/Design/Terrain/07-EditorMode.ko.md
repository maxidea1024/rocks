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
| 편집 모드 틀(등록·전환·입력 먼저 받기·장면 위 그리기·toolkit 패널) | `FEditorModeRegistry`·`FEdMode`·`UEdMode`·Modes 패널·모드 콤보 | 설계 있음([Strata 51장](../RocksStrata/51-EditorModes.ko.md)) | TNR11 |
| viewport 입력 넘김·포인터 capture | `FEditorViewportClient` | ST9b2 `EditorViewportNavigation`(카메라만) | TNR11 |
| 장면 위 선·도형(붓 원·spline 선) | `FPrimitiveDrawInterface` | 렌더러 편집 표시(RS13 simple element 묶음) — 지형 표면 칠은 TNR5 | TNR5 |
| picking·gizmo | hit proxy·`FWidget` | ST9c(SP-RN2) 대기 | ST9c |
| 펜 압력 | `FViewport::GetTabletPressure` | 없음 | TNR12(뒤로 미룸 — 압력 1) |
| Details 사용자 정의 배치 | `IDetailCustomization` | 있음(Strata ST6d) | — |
| component Details | 구성 요소 트리 | 구성 요소 트리(ST9b) 전에는 Inspector가 component 필드를 보이지 않음([Inspector](../RocksStrata/29-Inspector.ko.md) STD116) | ST9b |
| 편집기 설정 | `ULevelEditorViewportSettings` | 설정 편집기(Strata 31장) | — |

### 7.3 편집 모드 틀(TNR11 — Strata 새 장의 요구)

틀 자체의 설계는 [Strata 51장](../RocksStrata/51-EditorModes.ko.md)이다. 이름과 세부가 다르면 51장이 맞다. 지형이 요구하는 최소 계약은 이렇다. UE `UEdMode`·`FEdMode`의 뜻을 따른다.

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

### 7.8 TN6a 세부 — 편집 표시(2026-12-23, 개정 145)

지형 표면에 보이는 붓, 선택, mask, 보기 모드를 만든다. 렌더러의 입구(`TerrainComponent::SetEditorDisplay` — TNR5)는 있다. 이 단계는 무엇을 보일지 정하는 쪽과 머티리얼이다. 표시를 켜는 화면(모드, 패널, viewport 메뉴)은 TN6b다.

#### 7.8.1 UE 5.8 방식(확인한 사실)

- 보기 모드는 전역 값 하나 `GLandscapeViewMode`다(CVar `Landscape.DebugViewMode`, 치트). component를 그릴 때 그 값으로 바탕을 바꾸거나 덧그린다(`LandscapeRender.cpp:2646–2790`).
- 편집 모드가 켜져 있으면 그 위에 선택 영역, 선택 component, mask, 도구(붓), gizmo 순서로 덧그린다(`:2863–2958`). 씬 캡처에는 그리지 않는다.
  - 선택 영역은 mask를 쓰지 않을 때만 그린다.
  - mask는 영역 값이 없는 component도 어둡게 한다(반전이 아닐 때만). 검은 텍스처를 쓴다.
- 선택은 `ULandscapeInfo`에 있고(`SelectedComponents`, `SelectedRegion`, `SelectedRegionComponents`) undo된다.
- 원형 붓은 붓 상자에 걸친 component마다 동적 머티리얼 하나를 붙인다. `CanPaint`는 붓 전체에 값 하나다(`LandscapeEdModeBrushes.cpp:176–290`).
- Layer Debug와 Layer Contribution은 편집 모드에서만 쓴다. 모드를 나가면 Normal이 되고 돌아오면 복원한다.
- 머티리얼은 엔진 바이너리 에셋이다. 로컬 클론에는 없어 이름과 파라미터만 안다. **모양과 색은 Rocks가 정한다**(아래 테이블). 코드에 색이 있는 것(LOD, Density, wireframe)은 UE 값이다.

#### 7.8.2 구조

| 타입 | 자리 | 몫 |
| --- | --- | --- |
| `TerrainSelection` | `Terrain/World`(에디터 데이터 빌드), `TerrainInfo::Selection()` | 선택 component 집합, 선택 영역 mask |
| `TerrainWorldDisplay` | `TerrainTools/Display` | World 하나의 표시. 상태를 받아 component마다 표시를 정하고 보낸다 |
| `TerrainDisplayMaterials` | `TerrainTools/Display` | 엔진 머티리얼 id 테이블과 색 상수 |
| CVar `terrain.debug_view_mode` | `TerrainEditor` | 보기 모드 값. `TerrainEditorWorldService`가 읽어 표시에 넘긴다 |

- `TerrainWorldDisplay`를 `TerrainEditor`가 아니라 `TerrainTools`에 두는 까닭: 셸이 필요 없고, 그래야 Sandbox 장면이 모든 장치에서 같은 코드를 그려 볼 수 있다. 3.9절의 `TerrainEditorDisplay`가 이것이다. 이름을 바꾼 것은 렌더러의 값 타입 `TerrainEditorDisplay`(RenderData)와 겹쳐서다.
- `TerrainEditorWorldService`가 World마다 하나를 갖는다(병합, 구멍 검사와 같은 항목). `Ticked`에서 병합 처리 뒤에 `Update()`를 부른다. World가 끝나면 표시를 모두 걷는다.

**`TerrainSelection`.**

- component 집합은 칸 키가 아니라 handle로 둔다. component가 등록 해제되면 빠진다(UE도 포인터 집합이다).
- 영역 mask는 정점마다 float 0–1이고 정점 `CSQ × CSQ` 타일로 둔다(타일 키 = `floor(정점 / CSQ)`). 지형 끝의 마지막 정점 줄은 component가 없는 칸의 타일에 들어간다. 모두 0이 된 타일은 지운다. float인 까닭은 mask 붓이 조금씩 쌓는 값이라 8 bit면 작은 세기가 사라지기 때문이다.
- API: `SetComponents`, `AddComponents`, `RemoveComponents`, `ClearComponents`, `ReadRegion(rect, out)`, `WriteRegion(rect, values)`, `ClearRegion`, `HasRegion(칸 키)`, `Revision()`, `RegionRevision(칸 키)`.
- undo 기록은 이 값을 처음 바꾸는 도구가 만든다: component 선택은 Select 도구(TN6b), 영역은 Mask 도구(TN7). `ChangeGridSize`나 크기가 다른 지형으로 다시 만들어지면 색인과 함께 사라진다.

**`TerrainWorldDisplay`의 입력.**

| 함수 | 뜻 |
| --- | --- |
| `SetViewMode(TerrainViewMode)` | Normal 0, LayerDebug 2, LayerDensity 3, LayerUsage 4, Lod 5, WireframeOnTop 6, LayerContribution 7(번호는 UE와 같다. 1은 없다) |
| `SetToolsActive(bool)` | 편집 모드가 켜져 있는지. 꺼지면 선택, mask, 붓을 그리지 않고 LayerDebug와 LayerContribution은 Normal로 그린다. 값 자체는 남아 다시 켜면 복원된다 |
| `SetToolDisplay(TerrainToolDisplay)` | 도구가 무엇을 보일지: `showRegion`, `showComponents`, `useMask`, `invertMask`(UE `ELandscapeEditRenderMode` bit) |
| `SetBrush(지형 GUID, TerrainBrushDisplay)`·`ClearBrush()` | 원형 붓: 중심과 반경(정점 단위), 감쇠 비율, 모양(Linear·Smooth·Spherical·Tip), `canPaint` |
| `SetComponentBrush(지형 GUID, component들)` | component 붓이 가리키는 component. 원형 붓과 하나만 있다 |
| `SetLayerDebugChannels(지형 GUID, layer 이름, bit)` | Layer Debug에서 그 layer를 보일 색(빨강 1, 초록 2, 파랑 4). 기본 0 |
| `SetContribution(지형 GUID, TerrainContributionTarget)` | Layer Contribution의 대상: edit layer GUID와 높이 또는 칠 layer |
| `NoteMerged(component들)` | 병합이 바뀐 component. 기여 그림만 다시 만든다 |

입력 함수는 값을 적기만 하고 장면은 `Update()`가 한 번에 바꾼다. 붓을 빨리 움직여도 프레임마다 한 번이다.

#### 7.8.3 component마다 표시를 정하는 규칙

바탕(하나)과 덧그리기(차례대로)를 이렇게 정한다. 순서는 UE와 같다.

1. **보기 모드.** LayerDebug, LayerDensity, LayerUsage는 바탕 하나, Lod는 바탕 여덟(LOD마다), WireframeOnTop과 LayerContribution은 덧그리기 하나다.
2. **선택 영역.** `showRegion`이고 mask를 쓰지 않고 그 component에 영역 값이 있을 때.
3. **선택 component.** `showComponents`이고 선택됐을 때.
4. **mask.** `showRegion`이고 `useMask`일 때. 영역 값이 있으면 그 텍스처, 없으면 반전이 아닐 때만 검은 텍스처(파라미터 기본값)로.
5. **붓.** 원형 붓은 붓 상자 `[floor(중심 − 반경), ceil(중심 + 반경) − 1]`에 걸친 component, component 붓은 받은 목록.

2–5는 편집 모드가 켜져 있을 때만이다.

| 머티리얼(`/Engine/Editor/Terrain/`) | 종류 | 파라미터 | 모양 |
| --- | --- | --- | --- |
| `M_TerrainFlatColor` | 불투명 Unlit | `Color` | 단색. Density는 UE `ShaderComplexityColors[min(수, 9) − 1]`, 0이면 검정. LOD는 흰·빨강·초록·파랑·노랑·자홍·청록·보라 × 0.2, 강제 LOD인 지형은 × 1(`GetColorForLod`) |
| `M_TerrainWireframe` | 투명 Unlit, opacity 1 | `Color` | wireframe 덧그리기, (0, 0, 1) |
| `M_TerrainLayerDebug` | 불투명 Lit | `RedTexture`·`GreenTexture`·`BlueTexture`, `RedMask`·`GreenMask`·`BlueMask` | 색마다 weight 하나. 빛을 받아 굴곡이 보인다 |
| `M_TerrainLayerUsage` | 불투명 Lit | `Color0`–`Color15`, `StripeCount`, `StripeQuads`, `Vertical` | component에 배치된 layer 색 줄무늬. 줄 너비는 CSQ / 16. 이웃 component는 가로와 세로를 번갈아 경계가 보인다(UE는 회전 파라미터로 번갈아 돌린다) |
| `M_TerrainSelectedRegion` | 투명 Unlit | `DataTexture`, `HighlightColor`(1, 0.5, 0.5) | 값만큼 진하다. 최대 opacity 0.5 |
| `M_TerrainSelectedComponent` | 투명 Unlit | `Color` | 단색 opacity 0.35. 선택은 주황, component 붓은 하늘색 |
| `M_TerrainMask` | 투명 Unlit | `DataTexture`, `Inverted` | 도구가 닿지 않는 곳을 검정 opacity 0.6으로 어둡게 한다 |
| `M_TerrainContribution` | 투명 Unlit | `DataTexture` | 기여가 있는 곳을 값만큼 초록으로, 없는 곳은 검정 opacity 0.6 |
| `M_TerrainBrush` | 투명 Unlit | `Center`, `Radius`, `Falloff`, `Shape`, `CanPaint` | 붓 값(8.1절 식)만큼 진한 색과 바깥 원 한 줄. 칠할 수 있으면 파랑, 없으면 빨강. 원 두께는 화면 미분으로 재서 거리와 관계없이 같다 |

- 투명 머티리얼은 모두 depth of field 앞에서 그린다. 사용 대상은 `Terrain`이다.
- 붓 식은 정점 단위 좌표(`Terrain.LayerCoords` XY, 크기 1)로 계산한다. 도구의 식(8.1절)과 같은 공간이라 회전하거나 X와 Y scale이 달라도 실제로 칠해지는 모양과 같다. UE는 world 좌표와 scale 하나를 쓴다. 그래서 component마다가 아니라 붓마다 런타임 머티리얼 하나면 된다.
- `Falloff`는 비율이다. 0이면 모든 값이 1이다(0으로 나누지 않는다).

**표시 텍스처.** component마다 weightmap과 같은 크기의 BGRA8 텍스처 하나를 필요할 때 만든다. 빨강은 선택 영역, 초록은 기여다. UE는 텍스처 둘(`DataTexture`, `LayerContributionTexture`)이지만 쓰는 크기와 시점이 같아 하나로 합쳤다. `TerrainRenderTexture`를 다시 쓰므로 바뀐 사각형만 올라가고 연결이 바뀌면 다시 만든다. mip은 weightmap과 같은 식(`TerrainRenderData::BuildWeightmapMips`)이다. 쓰는 표시가 없으면 놓는다.

기여 값(UE `LayerContribution` 계산과 같다): 높이는 그 edit layer 값 h에서 `floor(255 · clamp(|h − 32768| / 32767.5, 0, 1)^0.25)`(`LandscapeEditLayers.cpp:7537` — UE도 버린다. 테이블로 미리 계산), 칠 layer와 구멍은 그 edit layer의 weight, edit layer나 항목이 없으면 0이다.

#### 7.8.4 갱신과 수명

- `Update()`는 상태 번호(입력을 바꿀 때마다 오름), 지형 색인의 선택 번호, 장면 연결 번호를 앞 프레임과 견준다. 표시할 것이 없고 앞 프레임에도 없었으면 바로 끝난다.
- 보낼 것이 있으면 지형의 component를 돌며 원하는 표시를 만들고 **앞에 보낸 값과 다를 때만** `SetEditorDisplay`를 부른다. 붓만 움직였으면 붓 상자의 앞뒤 차이에 든 component만 본다.
- 런타임 머티리얼은 값이 같으면 나눠 쓴다. 키는 (머티리얼, 파라미터 값, 텍스처)다. Density는 색 수만큼, LayerUsage는 색 목록과 방향의 가짓수만큼, 붓은 하나다. 텍스처가 component마다 다른 것(LayerDebug, 영역, mask, 기여)만 component마다 있다.
- 새 표시를 보낸 **뒤에** 옛 머티리얼을 놓는다(접점의 규칙).
- weightmap 배치나 텍스처가 바뀌면(`Weightmaps()` 포인터가 다르면) LayerDebug, LayerDensity, LayerUsage를 다시 정한다. layer 색은 `TerrainPaintLayerSource`가 아니라 새 접점 `TerrainLayerColorSource`(id → 색)가 답한다. 섞기 값과 쓰는 때가 달라 병합 접점에 넣지 않는다. 에디터 구현은 `TerrainEditorPaintLayers`와 같은 패키지 길이고, layer 에셋이 바뀐 알림(`PackagesChanged`)에서 다시 묻는다. 답하지 못하면 자홍 (1, 0, 1)과 Warning 한 번이다.
- 렌더 연결이 바뀌면 삽입 텍스처 값이 지워지므로 텍스처를 쓰는 머티리얼에 다시 정한다.
- 실패(할당, 머티리얼 만들기)는 그 component를 앞 표시로 두고 Error를 한 번 남긴 뒤 다음 상태 변화 때 다시 한다. 프레임마다 되풀이하지 않는다.
- 게임 World와 장면이 없는 World(전용 서버, 명령줄)에서는 아무것도 하지 않는다.
- 저장하지 않는다. component 필드도, 수정됨 마커도, undo 기록도 바꾸지 않는다.

#### 7.8.5 엔진 에셋

- 원본은 `Engine/SourceArt/Editor/Terrain/make_terrain_editor.py`가 쓰는 `.rmaterial` 아홉이다. 그래프 도구는 산맥과 같은 `make_showcase.Graph`다. 엔진 원본이 Sandbox 스크립트에 기대지 않도록 `Graph`를 `Tools/Material/material_graph.py`로 옮기고 셋이 함께 쓴다.
- id는 고정이고 `TerrainDisplayMaterials.h`에 있다. 게임 쿠킹에 들지 않도록 `EngineContent.json5`에는 넣지 않는다(액터 아이콘과 같다 — Strata 45.2절). 시험이 테이블과 저장소 에셋을 대조한다.

#### 7.8.6 시험

| 시험 | 볼 것 |
| --- | --- |
| `TerrainSelection_*` | 집합 연산, component 해제 때 빠짐, 타일 경계를 걸친 읽기·쓰기, 음수 정점, 지형 끝 줄, 0 타일 지우기, 번호 오름, 할당 실패 때 그대로 |
| `TerrainWorldDisplay_ViewModes` | 모드마다 바탕과 덧그리기의 수, 머티리얼, 색(Density 0·1·9·10 layer, LOD 여덟, 강제 LOD) |
| `TerrainWorldDisplay_Order` | 모두 켰을 때 순서, mask를 쓰면 영역 표시가 빠짐, 영역 없는 component의 mask, 반전 |
| `TerrainWorldDisplay_Brush` | 붓 상자에 걸친 component만, 움직이면 떠난 component가 비워짐, 멈춰 있으면 호출 0, 회전한 지형, 지형 밖 |
| `TerrainWorldDisplay_ToolsInactive` | 모드를 끄면 도구 표시가 사라지고 LayerDebug·LayerContribution이 Normal, 다시 켜면 복원 |
| `TerrainWorldDisplay_Sharing` | 같은 값의 머티리얼을 나눔, 표시를 끄면 만든 머티리얼과 텍스처가 모두 놓임, 놓는 순서 |
| `TerrainWorldDisplay_Reconnect` | 연결 번호가 바뀌면 텍스처와 값을 다시 만듦 |
| `TerrainWorldDisplay_Contribution` | 높이 식(0, 끝값), weight, 없는 edit layer, `NoteMerged`한 component만 다시 |
| `TerrainWorldDisplay_Failures` | N번째 할당 실패마다 앞 표시 유지, 새는 머티리얼 0 |
| `TerrainEditor_ViewModeCVar` | CVar 값이 표시에 닿음, 범위 밖 거부, World 끝에 걷힘 |
| `TerrainDisplayMaterials_EngineAssets` | id와 저장소 에셋, 사용 대상, 파라미터 이름과 종류 |
| Sandbox 장면 TD(SandboxSource, 모든 장치) | 3 × 3 component 지형에서 보기 모드 여섯과 붓, 선택, mask를 칸으로 나눠 그린다. 칸마다 기대 색을 확인하고, 그림을 직접 본다. 붓은 반경 안쪽, 감쇠 가운데, 바깥의 세 점을 8.1절 식과 견준다 |

**측정.** 32 × 32 component 지형에서 (1) 표시 없는 `Update()`, (2) 멈춘 붓, (3) 움직이는 반경 1 component 붓, (4) 전체 mask를 켠 첫 프레임, (5) 렌더러 `RecordTerrainDraw`를 전체 mask로 잰다. (1)–(3)은 0.05 ms 아래가 목표다. (5)에서 자원 선언 찾기가 0.5 ms를 넘으면 배열 찾기로 바꾼다.

#### 7.8.7 이 단계에 없는 것

- viewport 보기 메뉴의 "Terrain Visualizers"와 모드, 패널, Select 도구, 선택 undo: TN6b.
- Mask 도구, 영역 undo, Alpha·Pattern 붓과 region gizmo의 표시: TN7(붓과 gizmo가 거기서 생긴다).
- `landscape.ShowDirty`(편집한 정점 표시, 개발용): TN8에서 정한다. 편집 기록이 정점마다 남는 곳이 붓 도구이기 때문이다.
- 충돌 보기(`CollisionPawn`·`CollisionVisibility`): 레벨 viewport의 보기 모드 단계(Strata) 몫이다.

#### 7.8.8 단계

| 단계 | 내용 |
| --- | --- |
| TN6a1 | `TerrainSelection` |
| TN6a2 | 머티리얼 원본과 id, 그래프 도구 옮기기 |
| TN6a3 | `TerrainWorldDisplay`(보기 모드, 붓, 선택, mask, 기여), 시험 |
| TN6a4 | `TerrainEditor` 연결(CVar, layer 색 소스, 병합 알림) |
| TN6a5 | Sandbox 장면 TD, 측정 |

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
| component Details | 구성 요소 트리 | 구성 요소 트리(ST9b) 전에는 Inspector가 component 필드를 보이지 않음([Inspector](../RocksStrata/29-Inspector/README.ko.md) STD116) | ST9b |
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
| `TerrainViewMode`와 CVar `terrain.debug_view_mode` | `Terrain/Render`(에디터 데이터 빌드) | 보기 모드 값. `TerrainEditorWorldService`가 읽어 표시에 넘긴다. CVar는 등록을 되돌리는 길이 없어 내릴 수 있는 `TerrainEditor`가 아니라 다른 지형 CVar와 같은 자리에 둔다. enum CVar라 없는 값(1)은 거부된다 |

- `TerrainWorldDisplay`를 `TerrainEditor`가 아니라 `TerrainTools`에 두는 까닭: 셸이 필요 없고, 그래야 Sandbox 장면이 모든 장치에서 같은 코드를 그려 볼 수 있다. 3.9절의 `TerrainEditorDisplay`가 이것이다. 이름을 바꾼 것은 렌더러의 값 타입 `TerrainEditorDisplay`(RenderData)와 겹쳐서다.
- `TerrainEditorWorldService`가 World마다 하나를 갖는다(병합, 구멍 검사와 같은 항목). `Ticked`에서 병합 처리 뒤에 `Update()`를 부른다. World가 끝나면 표시를 모두 걷는다.

**`TerrainSelection`.**

- component 집합은 칸 키가 아니라 handle로 둔다. component가 등록 해제되면 빠진다(UE도 포인터 집합이다). 바꾸는 쪽은 `TerrainWorldSubsystem::FindSelection(GUID)`로 얻고 `TerrainInfo::Selection()`은 읽기만 한다.
- 영역 mask는 정점마다 float 0–1이고 정점 `CSQ × CSQ` 타일로 둔다(타일 키 = `floor(정점 / CSQ)`). 지형 끝의 마지막 정점 줄은 component가 없는 칸의 타일에 들어간다. 모두 0이 된 타일은 값을 버리고 번호만 남긴다(지워진 것을 표시가 알아야 한다). component는 (CSQ + 1)² 정점을 그리므로 `HasRegion`과 `RegionRevision`은 오른쪽, 아래, 대각선 타일의 첫 줄도 본다. float인 까닭은 mask 붓이 조금씩 쌓는 값이라 8 bit면 작은 세기가 사라지기 때문이다.
- API: `SetComponents`, `AddComponents`, `RemoveComponents`, `ClearComponents`, `ReadRegion(rect, out)`, `WriteRegion(rect, values)`, `ClearRegion`, `HasRegion(칸 키)`, `Revision()`, `RegionRevision(칸 키)`.
- undo 기록은 이 값을 처음 바꾸는 도구가 만든다: component 선택은 Select 도구(TN6b), 영역은 Mask 도구(TN7). `ChangeGridSize`나 크기가 다른 지형으로 다시 만들어지면 색인과 함께 사라진다.

**`TerrainWorldDisplay`의 입력.**

| 함수 | 뜻 |
| --- | --- |
| `SetViewMode(TerrainViewMode)` | Normal 0, LayerDebug 2, LayerDensity 3, LayerUsage 4, Lod 5, WireframeOnTop 6, LayerContribution 7(번호는 UE와 같다. 1은 없다) |
| `SetToolsActive(bool)` | 편집 모드가 켜져 있는지. 꺼지면 선택, mask, 붓을 그리지 않고 LayerDebug와 LayerContribution은 Normal로 그린다. 값 자체는 남아 다시 켜면 복원된다(UE는 값을 Normal로 바꿨다가 되돌린다. 모드 밖에서 CVar를 읽으면 Rocks는 고른 값이 보인다) |
| `SetToolDisplay(TerrainToolDisplay)` | 도구가 무엇을 보일지: `showRegion`, `showComponents`, `useMask`, `invertMask`(UE `ELandscapeEditRenderMode` bit) |
| `SetBrush(지형 GUID, TerrainBrushDisplay)`·`ClearBrush()` | 원형 붓: 중심과 반경(정점 단위), 감쇠 비율, 모양(Linear·Smooth·Spherical·Tip), `canPaint` |
| `SetComponentBrush(지형 GUID, component들)` | component 붓이 가리키는 component. 원형 붓과 하나만 있다 |
| `SetLayerDebugChannels(지형 GUID, layer 이름, bit)` | Layer Debug에서 그 layer를 보일 색(빨강 1, 초록 2, 파랑 4). 기본 0 |
| `SetContribution(지형 GUID, TerrainContributionTarget)` | Layer Contribution의 대상: edit layer GUID와 높이 또는 칠 layer |

입력 함수는 값을 적기만 하고 장면은 `Update()`가 한 번에 바꾼다. 붓을 빨리 움직여도 프레임마다 한 번이다.

#### 7.8.3 component마다 표시를 정하는 규칙

바탕(하나)과 덧그리기(차례대로)를 이렇게 정한다. 순서는 UE와 같다.

1. **보기 모드.** LayerDebug, LayerDensity, LayerUsage는 바탕 하나, Lod는 바탕 여덟(LOD마다), WireframeOnTop과 LayerContribution은 덧그리기 하나다.
2. **선택 영역.** `showRegion`이고 mask를 쓰지 않고 그 component에 영역 값이 있을 때.
3. **선택 component.** `showComponents`이고 선택됐을 때.
4. **mask.** `showRegion`이고 `useMask`일 때. 영역 값이 있으면 그 텍스처, 없으면 반전이 아닐 때만 검은 텍스처(파라미터 기본값)로.
5. **붓.** 원형 붓은 정점 상자 X1 = `floor(중심 − 반경)`, X2 = `ceil(중심 + 반경) − 1`에 걸친 칸 `floor((X1 − 1) / CSQ)`부터 `floor(X2 / CSQ)`까지(UE `CalcComponentIndicesOverlap` — 경계 정점을 나누는 앞쪽 이웃도 든다), component 붓은 받은 목록. 잠긴 레벨의 component를 빼는 것은 도구가 `canPaint`로 한다.

2–5는 편집 모드가 켜져 있을 때만이다.

| 머티리얼(`/Engine/Editor/Terrain/`) | 종류 | 파라미터 | 모양 |
| --- | --- | --- | --- |
| `M_TerrainFlatColor` | 불투명 Unlit | `Color` | 단색. Density는 UE `ShaderComplexityColors[min(수, 9) − 1]`, 0이면 검정. LOD는 흰·빨강·초록·파랑·노랑·자홍·청록·보라 × 0.2, `forcedLod`를 정한 component는 × 1(`GetColorForLod`). 보라는 (0.5, 0, 0.5)다. CVar로 강제한 LOD는 색에 반영하지 않는다(UE와 같다) |
| `M_TerrainWireframe` | 투명 Unlit, opacity 1 | `Color` | wireframe 덧그리기, (0, 0, 1) |
| `M_TerrainLayerDebug` | 불투명 Lit | `RedTexture`·`GreenTexture`·`BlueTexture`, `RedMask`·`GreenMask`·`BlueMask` | 색마다 weight 하나. 빛을 받아 굴곡이 보인다. 같은 색에 layer가 둘이면 배치의 뒤쪽이 이기고, 없으면 mask가 0이다(UE) |
| `M_TerrainLayerUsage` | 불투명 Lit | `Color0`–`Color15`, `StripeCount`, `StripeQuads`, `Vertical`, `Origin` | component에 배치된 layer 색 줄무늬. 줄 너비는 CSQ / 16. 이웃 component는 가로와 세로를 번갈아 경계가 보인다(UE는 회전 파라미터로 번갈아 돌린다). layer info가 없는 배치는 빼고(UE), 남은 것이 없으면 검정 한 색이다. 16개를 넘으면 앞의 16개만 보인다. 구멍 layer는 자기 색(검정)이다. 줄은 component의 첫 정점(`Origin`)부터 세므로 첫 색이 늘 같은 자리다 |
| `M_TerrainSelectedRegion` | 투명 Unlit | `DataTexture`, `HighlightColor`(1, 0.5, 0.5) | 값만큼 진하다. 최대 opacity 0.5 |
| `M_TerrainSelectedComponent` | 투명 Unlit | `Color` | 단색 opacity 0.35. 선택은 주황, component 붓은 하늘색 |
| `M_TerrainMask` | 투명 Unlit | `DataTexture`, `Inverted` | 도구가 닿지 않는 곳을 검정 opacity 0.6으로 어둡게 한다 |
| `M_TerrainContribution` | 투명 Unlit | `DataTexture` | 기여가 있는 곳을 값만큼 초록으로, 없는 곳은 검정 opacity 0.6 |
| `M_TerrainBrush` | 투명 Unlit | `Center`, `Radius`, `Falloff`, `Shape`, `CanPaint` | 붓 값(8.1절 식)만큼 진한 색과 바깥 원 한 줄. 칠할 수 있으면 파랑, 없으면 빨강. 원 두께는 화면 미분으로 재서 거리와 관계없이 같다 |

- 투명 머티리얼은 모두 depth of field 앞에서 그린다. 사용 대상은 `Terrain`이다.
- Unlit 색은 노출로 나눈다(`Material.ViewProperty` PreExposure의 역수). 편집 view는 자동 노출이라 그대로 두면 밝은 장면에서 검게 묻힌다. 나누면 pass와 tone map이 곱하는 노출과 지워져 늘 같은 밝기로 보인다. Lit인 둘은 장면의 빛을 받으므로 나누지 않는다.
- 빈 영역에 mask를 켜면 지형 전체가 어두워진다(UE와 같다). 도구는 막히지 않는다: 영역 값이 하나도 없으면 도구는 mask를 곱하지 않는다(8.1절).
- 붓 식은 정점 단위 좌표(`Terrain.LayerCoords` XY, 크기 1)로 계산한다. 도구의 식(8.1절)과 같은 공간이라 회전하거나 X와 Y scale이 달라도 실제로 칠해지는 모양과 같다. UE는 world 좌표와 scale 하나를 쓴다. 그래서 component마다가 아니라 붓마다 런타임 머티리얼 하나면 된다.
- `Falloff`는 비율이다. 0이면 반경 안은 1, 밖은 0이다(0으로 나누지 않는다).

**표시 텍스처.** component마다 weightmap과 같은 크기의 BGRA8 텍스처 하나를 필요할 때 만든다. 빨강은 선택 영역, 초록은 기여다. UE는 텍스처 둘(`DataTexture`, `LayerContributionTexture`)이지만 쓰는 크기와 시점이 같아 하나로 합쳤다. `TerrainRenderTexture`를 다시 쓰므로 바뀐 사각형만 올라가고 연결이 바뀌면 다시 만든다. mip 0은 `TerrainRenderData::WriteWeightmapChannel`로 쓰고 나머지는 `GenerateMips(TerrainMipKind::Weightmap)`이다. 쓰는 표시가 없으면 놓는다. 값이 모두 0인 component는 텍스처를 만들지 않고 파라미터 기본값(모두 0인 `/Engine/Materials/T_EmptyWeightmap`)으로 그린다.

기여 값(UE `LayerContribution` 계산과 같다): 높이는 그 edit layer 값 h에서 `floor(255 · clamp(|h − 32768| / 32767.5, 0, 1)^0.25)`(`LandscapeEditLayers.cpp:7537` — UE도 버린다. 테이블로 미리 계산), 칠 layer와 구멍은 그 edit layer의 weight, edit layer나 항목이 없으면 0이다.

#### 7.8.4 갱신과 수명

- 견주는 번호는 다섯이다: 입력을 바꿀 때마다 오르는 상태 번호(붓과 layer 색은 번호가 따로 있고, 색 번호는 LayerUsage일 때만 본다), 장면의 `ConnectionSerial`, 지형마다 `TerrainInfo::Serial()`(색인을 새로 만들 때마다 World에서 다른 값 — 같은 GUID로 다시 생긴 지형을 가른다), `TerrainInfo::ComponentsRevision()`(component를 더하고 뺄 때 오름), 선택 번호.
- 표시할 것이 없고 앞 프레임에도 없었으면 바로 끝난다. 번호가 모두 같으면 붓만 보거나 끝난다. 붓만 움직였으면 붓 상자의 앞뒤 차이에 든 component만 본다.
- LayerDebug, LayerDensity, LayerUsage, Lod, LayerContribution은 켜져 있는 동안 프레임마다 component를 훑어 값(`TerrainWeightmaps`, `forcedLod`, 편집 번호)을 견준다. 이 값은 병합, 필드 편집, undo처럼 여러 길로 바뀌어 하나씩 알리면 빠진 길이 생긴다. 보기 모드를 켠 동안만 드는 비용이다.
- 기여는 `TerrainInfo::EditRevision(component)`이 바뀐 component만 다시 만든다. 병합 예약(`RequestMerge`, `RequestFullMerge`)이 올리는 번호다. 편집 소스를 바꾼 길은 병합을 예약하고, 편집 소스를 통째로 바꾸는 길(`SetEditData`, undo로 읽기)은 병합 예약이 없어도 스스로 번호를 올린다. 기여는 병합 결과가 아니라 edit layer 값이므로 병합을 기다리지 않는다.
- 보낼 때는 **앞에 보낸 값과 다를 때만** `SetEditorDisplay`를 부른다.
- 런타임 머티리얼은 값이 같으면 나눠 쓴다. 키는 (머티리얼, 파라미터 값, 텍스처)다. Density는 색 수만큼, LayerUsage는 component마다(시작 정점이 다르다), 붓은 하나다. 텍스처가 component마다 다른 것(LayerDebug, 영역, mask, 기여)도 component마다 있다.
- LayerDebug는 weightmap 텍스처를 스스로 `Acquire`하고 `Release`한다. component를 숨기면 component가 텍스처를 놓았다가 다시 만드는데, 표시도 쓰고 있으면 같은 텍스처가 남는다. 배치가 바뀌었는지는 쥐고 있는 `TerrainWeightmaps`의 포인터로 안다. 만든 뒤 바뀌지 않는 값이고, 쥐고 있어 주소가 되풀이되지 않는다. 놓는 것은 머티리얼 값을 바꾼 뒤다.
- 새 표시를 보낸 **뒤에** 옛 머티리얼을 놓는다(접점의 규칙).
- layer 색은 `TerrainPaintLayerSource`가 아니라 새 접점 `TerrainLayerColorSource`(id → 색)가 답한다. 섞기 값과 쓰는 때가 달라 병합 접점에 넣지 않는다. 에디터 구현은 `TerrainEditorPaintLayers`와 같은 패키지 길이고, layer 에셋이 바뀐 알림(`PackagesChanged`)에서 다시 묻는다. 답하지 못하면 자홍 (1, 0, 1)과 Warning 한 번이다.
- 렌더 연결이 없으면(번호 0) 기다린다. 실패가 아니므로 로그가 없고, 번호가 생기면 전체를 다시 정한다. 편집 World는 연결보다 먼저 생긴다.
- 렌더 연결이 바뀌면 삽입 텍스처 값이 지워지므로 텍스처를 쓰는 머티리얼에 다시 정한다.
- 한 번의 `Update()`는 두 단계다. 모든 지형의 옛 표시를 걷고 component 목록을 맞춘 다음에 보인다. 지형을 지웠다가 undo하면 색인은 새것인데 component의 handle은 같고, component가 다른 지형으로 옮겨 갈 수도 있어, 보인 뒤에 걷으면 새 표시까지 지워진다.
- 원형 붓과 component 붓은 머티리얼이 다르다. 붓에 그대로 걸친 component라도 종류가 바뀌었으면 다시 보인다.
- 색인에서 빠진 component가 아직 있으면 머티리얼을 놓기 전에 표시를 비운다(`SetEditorDisplay({}, {})`). 다시 등록돼도 놓은 머티리얼을 보내지 않는다.
- 실패(할당, 머티리얼 만들기)는 그 component를 앞 표시로 두고 Error를 한 번 남긴 뒤 다음 상태 변화 때 다시 한다. 프레임마다 되풀이하지 않는다. 붓 머티리얼, 지형의 자리, component 목록의 실패도 같다. 그 뒤 한 번이라도 성공하면 다음 실패는 새로 알린다.
- 장면이 없는 World(전용 서버, 명령줄)에서는 아무것도 하지 않는다. World의 종류는 묻지 않는다. 에디터는 편집 World에만 만들고, 만든 표시는 편집 view에서만 보인다(쇼케이스는 게임 World에서 편집 view로 본다).
- 저장하지 않는다. component 필드도, 수정됨 마커도, undo 기록도 바꾸지 않는다.

#### 7.8.5 엔진 에셋

- 원본은 `Engine/SourceArt/Editor/Terrain/make_terrain_editor.py`가 쓰는 `.rmaterial` 아홉이다. 그래프 도구는 산맥과 같은 `make_showcase.Graph`다. 엔진 원본이 Sandbox 스크립트에 기대지 않도록 `Graph`를 `Tools/Material/material_graph.py`로 옮기고 셋이 함께 쓴다.
- id는 고정이고 `TerrainDisplayMaterials.h`에 있다. 게임 쿠킹에 들지 않도록 `EngineContent.json5`에는 넣지 않는다(액터 아이콘과 같다 — Strata 45.2절). 시험이 테이블과 저장소 에셋을 대조한다.

#### 7.8.6 시험

| 시험 | 볼 것 |
| --- | --- |
| `TerrainSelection_*` | 집합 연산, component 해제 때 빠짐, 타일 경계를 걸친 읽기·쓰기, 음수 정점, 지형 끝 줄, 0 타일 지우기, 번호 오름, 할당 실패 때 그대로 |
| `TerrainWorldDisplay_ViewModes` | 모드마다 바탕과 덧그리기의 수, 머티리얼, 색(Density 0·1·9·10 layer, LOD 여덟, 강제 LOD), LayerDebug의 겹친 색과 빈 색, LayerUsage의 layer 0·17개와 음수 `sectionBase` |
| `TerrainWorldDisplay_Order` | 모두 켰을 때 순서, mask를 쓰면 영역 표시가 빠짐, 영역 없는 component의 mask, 반전 |
| `TerrainWorldDisplay_Brush` | 붓 상자에 걸친 component만(가장자리가 경계 정점에 닿는 붓 포함), 움직이면 떠난 component가 비워짐, 멈춰 있으면 호출 0, 지형 밖(회전한 지형은 화면이라 `terrain-display`가 본다) |
| `TerrainWorldDisplay_BrushKind` | 같은 component에서 원형 붓과 component 붓을 한 프레임에 바꿈(사이에 지우든 아니든) |
| `TerrainWorldDisplay_ToolsInactive` | 모드를 끄면 도구 표시가 사라지고 LayerDebug·LayerContribution이 Normal, 다시 켜면 복원 |
| `TerrainWorldDisplay_Sharing` | 같은 값의 머티리얼을 나눔, 표시를 끄면 만든 머티리얼과 텍스처가 모두 놓임, 놓는 순서 |
| `TerrainWorldDisplay_Reconnect` | 연결 번호가 바뀌면 텍스처와 값을 다시 만듦, 연결 없이 시작했다가 나중에 연결(Error 0) |
| `TerrainWorldDisplay_Components` | 표시를 켠 채 component 추가·제거, `forcedLod` 변경, 숨겼다 보인 component의 LayerDebug 텍스처, 같은 GUID로 지형 다시 만들기, 지형 삭제 undo(같은 handle) |
| `TerrainWorldDisplay_Contribution` | 높이 식(0, 끝값), weight, 없는 edit layer, 편집한 component만 다시, 영역 경계 줄과 지우기 |
| `TerrainWorldDisplay_Failures` | 가짜 장면과 머티리얼 접점이 실패할 때(만들기, 값, 텍스처, 보내기) 앞 표시 유지, 새는 머티리얼 0, 알림 한 번. `TerrainAllocator()`에는 실패를 넣을 수 없어 할당 실패는 보지 않는다 |
| `TerrainWorldDisplay_BrushFailures` | 붓 머티리얼을 만들지 못하면 멈춘 동안 다시 하지 않음, 다른 입력이 바뀌면 다시 함, 붓을 보이지 못한 component가 나중에 붓을 받아도 떠날 때 비워짐 |
| `TerrainEditor_ViewModeCVar` | CVar 값이 표시에 닿음, 없는 값(1) 거부, World 끝에 걷힘 |
| `TerrainDisplayMaterials_EngineAssets` | id와 저장소 에셋, 사용 대상, 파라미터 이름과 종류 |
| SandboxSource 쇼케이스 `terrain-display`(모든 장치) | 15° 돌린 3 × 3 component 지형에 `TerrainWorldDisplay`로 보기 모드 여섯, 선택, mask와 반전, 원형 붓 둘(`Falloff` 0.5와 0), component 붓을 차례로 보이고 화면마다 그림을 남긴다. 표시 머티리얼은 게임에 쿠킹하지 않으므로 `--self-test` 장면이 아니라 실제 에셋을 읽는 소스 모드 쇼케이스다. Unlit 편집 view라 색이 머티리얼 값 그대로다. 4 픽셀마다 광선으로 정점 좌표를 구해 있어야 할 색을 계산하고(붓은 8.1절 식, 덧그린 것은 표시 없는 화면 위에 섞은 색) 채널 차이 8 안에서 맞는지 본다. 같은 표시를 켠 게임 view는 표시 없는 화면과 같아야 한다. 조명을 켠 편집 화면은 사람이 본다. wireframe 채우기가 없는 GL ES에서 그 화면은 NOT RUN이다 |

**측정.** 32 × 32 component 지형에서 (1) 표시 없는 `Update()`, (2) 멈춘 붓, (3) 움직이는 반경 1 component 붓, (4) 전체 mask를 켠 첫 프레임, (5) 렌더러 `RecordTerrainDraw`를 전체 mask로, (6) LayerContribution을 켠 첫 프레임의 시간과 텍스처 메모리(CSQ 63과 255)를 잰다. (1)–(3)은 0.05 ms 아래가 목표다. (5)에서 자원 선언 찾기가 0.5 ms를 넘으면 배열 찾기로 바꾼다.

#### 7.8.7 이 단계에 없는 것

- 카메라를 움직이는 동안 붓을 숨기는 것(붓 크기를 조절할 때는 예외 — `LandscapeEdModeBrushes.cpp:187–193`): 붓을 넘기는 모드의 몫이다(TN6b).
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
| TN6a4 | `TerrainEditor` 연결(CVar, layer 색 소스) |
| TN6a5 | 쇼케이스 `terrain-display`, 측정 |

### 7.9 TN6b 세부 — 편집 모드, 패널, Manage 도구(2026-12-23, 개정 156)

지형 편집 모드를 켜고, 새 지형을 만들거나 높이 파일에서 가져오고, component를 고르고 더하고 지우는 데까지 만든다. 모드의 틀(`EditorMode`)은 [Strata 51장](../RocksStrata/51-EditorModes.ko.md)이 갖고 있다. 이 단계의 코드는 틀의 계약만 쓰므로 레벨 편집기 연결(TNR11b·c)과 따로 만들고 시험할 수 있다.

#### 7.9.1 UE 5.8 방식(확인한 사실)

경로는 `Engine/Source/Editor/LandscapeEditor/Private` 아래다. `L`은 `Engine/Source/Runtime/Landscape/Private`다.

| 사실 | 근거 |
| --- | --- |
| 모드를 켜면 고른 지형, 없으면 첫 지형을 대상으로 한다. 지형이 없으면 Manage의 New다. 마지막 도구가 New였거나 없으면 Sculpt의 Sculpt, 아니면 마지막 도구로 돌아간다. 도구 모드마다 마지막 도구를 기억한다 | `LandscapeEdMode.cpp` Enter |
| 대상 지형이 사라지면 목록의 첫 지형, 없으면 New다 | 같은 파일 `UpdateLandscapeList` |
| 켤 때 Actor 선택을 비우고 대상 지형만 고른다. 끝낼 때도 비운다 | 같은 파일 460–470, 762 |
| 켜져 있는 동안 지형, 복사 gizmo, blueprint brush만 고를 수 있다. 다른 지형을 고르면 대상이 바뀐다 | `IsSelectionAllowed`, `ActorSelectionChangeNotify` |
| 편집할 수 없는 상태(실행 중, 지형 없음 등)면 입력을 받지 않아 카메라가 움직인다. New는 지형이 없어도 된다. 놓을 때 창으로 알리는 것은 edit layer를 바꾸는 도구가 대상 layer를 고칠 수 없을 때뿐이다 | `InputKey` 1952–2146, `GetEditingState` 4051 |
| 왼쪽 누름이 지형을 맞히지 못하면 먹고 아무것도 하지 않는다. New만 넘겨서 카메라가 움직인다 | `InputKey` 1984–2071 |
| 누르면 바로 한 번 적용하고, 끄는 동안 모인 자리를 프레임마다 적용한다. 0.25초 멈추면 같은 자리에 계속 적용한다 | `LandscapeEdModeTools.h:1216–1420` |
| component 붓의 첫 칸은 `floor(위치 / CSQ − (크기 − 1) / 2)`이고 크기 × 크기 칸이다. 1–64다 | `LandscapeEdModeBrushes.cpp:459` |
| Select는 포인터 아래 칸(붓의 첫 칸이 아니다)이 이미 골라져 있으면 그 끌기 내내 빼고, 아니면 더한다. Shift 규칙은 없다 | `LandscapeEdModeComponentTools.cpp:32–155` |
| Add는 component에 이웃한 여덟 방향의 빈 칸만 가리킬 수 있다. 네 모서리 높이로 만든 삼각형 둘과 ray를 견준다. 가리킨 칸은 초록 (0, 255, 128), 더할 수 없으면 빨강 (255, 0, 64) 테두리다 | 같은 파일 `:556–900`, `L/LandscapeCollision.cpp:2197` |
| Add는 편집할 수 있는 edit layer마다 이웃 가장자리에서 높이를 이어 받는다. weight는 비어 있다. 충돌 component도 같은 Transaction에 만든다 | 같은 곳, `L/LandscapeEditInterface.cpp:857–1290` |
| Delete는 적용할 때마다 고른 component가 있으면 그것을, 없으면 붓 아래를 지운다. 끝나면 선택과 선택 영역을 비운다 | `:905–965`, `LandscapeEdMode.cpp:3505–3700` |
| New의 미리보기는 테두리를 끌어 component 수를, gizmo로 자리, 회전(Z만), 크기를 바꾼다 | `LandscapeEdModeComponentTools.cpp:1879–2335` |
| 새 지형을 만들면 그 지형의 높이를 대상으로 하고 Sculpt로 간다 | `LandscapeEditorDetailCustomization_NewLandscape.cpp:1145–1293` |
| 편집 명령은 Cut만 막고, Delete와 Duplicate는 도구가 받지 않으면 넘긴다. Copy와 Paste는 복사 영역이 보일 때만 받는다 | `LandscapeEdMode.cpp:1494–1616` |
| 가져온 크기에 꼭 맞는 배치를 큰 subsection부터 찾는다. 없으면 32 × 32 칸 안에 들 때까지 subsection을 키우고, 그래도 없으면 255 quad × 2다. 이 수를 상한으로 자르지 않는다 | `LandscapeImportHelper.cpp:432–520` |

#### 7.9.2 구조와 나눔

| 단계 | 내용 | 자리 |
| --- | --- | --- |
| TN6b1 | component 더하기와 지우기, 빈 칸 높이, 붓 칸 계산, 더할 수 있는 칸 찾기. 화면이 없다 | `TerrainTools`, `TerrainEditor`(sink), `EditorBackend`(기록 함수) |
| TN6b2 | `TerrainToolSettings`, `TerrainEditMode`, 도구 넷(New, Select, Add, Delete), 선택 undo | `TerrainEditor` |
| TN6b3 | 높이 파일 형식, 타일, 크기 고르기, 채우기 | `TerrainTools` |
| TN6b4 | 패널: 도구 모드 탭, 도구 막대, 설정, 새 지형과 가져오기 화면, SVG 아이콘 | `TerrainEditor` |
| TN6b5 | 칠 layer 목록(읽기)과 썸네일, viewport 메뉴 "Terrain Visualizers" | `TerrainEditor` |

- 도구 모드는 도구가 있는 것만 보인다. 이 단계에서는 Manage뿐이고 Sculpt와 Paint 탭은 TN7과 TN8이 첫 도구와 함께 더한다. 누를 수 없는 단추를 미리 두지 않는다. 그래서 새 지형을 만든 뒤와 지형이 있을 때의 기본 도구는 이 단계에서 Select이고, TN7이 UE처럼 Sculpt로 바꾼다.
- 설정 필드도 쓰는 도구와 함께 더한다. 7.5절 테이블의 기본값이 그때의 값이다.
- Resize는 Import/Export 화면, 가져오기 변환과 계산을 같이 쓰므로 TN7에서 만든다. Move to Region은 TN12b다.

#### 7.9.3 TN6b1 — component 더하기와 지우기

**함수**(`TerrainTools/World/TerrainComponentOps.h`).

| 함수 | 하는 일 |
| --- | --- |
| `AddTerrainComponents(world, terrainGuid, keys, sink, added)` | 빈 칸마다 `TerrainComponent`와 충돌 짝을 만든다. 이미 있는 칸은 건너뛴다. 만든 component를 만든 순서로 `added`에 담는다. 실패해도 그때까지 만든 것이 들어 있다 |
| `RemoveTerrainComponents(world, terrainGuid, components, sink)` | component와 충돌 짝을 지운다 |
| `TerrainComponentBrushKeys(position, componentSizeQuads, size)` | component 붓이 덮는 칸 사각형 |
| `TerrainAddCandidates` | 더할 수 있는 칸과 네 모서리 높이. `Rebuild(world, terrainGuid)`, `Find(key)`, `RayCast(원점, 방향)`(지형 좌표) |
| `TerrainMissingHeights` | 빈 칸 하나의 높이 (CSQ + 1)²개 |

**더하기.**

1. 입력 검사: 지형과 주인이 색인에 있고, 칸이 겹치지 않고, 새 칸이 기존 component나 함께 더하는 칸에 이어진다. 더한 뒤 한 변이 새 지형의 상한(8.5절 TN2d3, `TerrainSizing::MaxComponentCount`)을 넘지 않는다. 이미 상한을 넘은 지형은 그 범위 안에만 더할 수 있다. 어기면 `InvalidArgument`와 Warning이고 아무것도 바꾸지 않는다. UE 함수는 이어짐을 보지 않지만 가리킬 수 있는 칸만 도구가 넘긴다. 붓이 1보다 크면 떨어진 칸이 섞일 수 있어 여기서 본다.
2. 편집 소스를 모두 먼저 만든다. 주인의 edit layer마다 항목 하나를 넣는다. `supportsEditingTools`인 layer의 높이는 `TerrainMissingHeights`이고 나머지는 32768이다. weight와 alpha 평면은 없다(UE와 같다).
3. sink의 새 구조 함수 `AddComponent(world, actor, type, prepare)`로 칸마다 component와 충돌 짝을 더한다. prepare는 등록 전에 `sectionBase`, 크기, 상대 위치, 편집 소스를 넣는다. `TerrainCreate`의 같은 코드를 함께 쓴다.
4. 칸마다 색인의 두 칸 테이블(component, 충돌)에 들어왔는지 본다. 등록 실패는 로그로만 남고 더하기는 성공하기 때문이다(`TerrainCreateCheckRegistered`와 같은 까닭). 빠졌으면 `InvalidArgument`와 Error다.
5. 새 component의 높이와 weight 병합을 예약한다.

- 소속 Actor는 주인이다. UE는 지금 레벨의 proxy에 더하는데 region은 TN12에서 생긴다.
- 실패하면 그 오류를 돌려준다. 앞에 만든 것은 남는다. 부르는 쪽이 Transaction을 취소한다(`CreateTerrain`의 병합 예약 실패와 같다).

**빈 칸 높이.** UE `GetHeightDataInternal`의 보간식 그대로다.

- 이웃한 변이 있으면 그 변의 높이다. 없으면 모서리 둘을 잇는 직선이다.
- 모서리는 대각선 이웃, 변 이웃 순으로 얻는다. 없는 모서리는 이웃 모서리에서 옮긴다(UE `FillCornerValues`).
- 안쪽은 가로로 이은 값과 세로로 이은 값을 가까운 변까지의 거리로 섞는다. float로 계산하고 버린다. 그래서 변의 값은 이웃과 똑같다.
- 이웃은 **실제로 있는 component와 같은 호출에서 앞에 만든 칸**이다. 만드는 순서는 행 우선이되 이웃이 있는 칸부터다. 이웃이 아직 없는 칸은 다음 차례로 미뤄, 뒤 칸을 거쳐서만 이어지는 칸도 높이를 이어 받는다. UE는 읽는 사각형 안의 빈 칸도 채운 값으로 이웃처럼 쓴다. 이웃한 빈 칸이 더 먼 component에서 받은 값까지 들어와, 읽는 사각형의 크기에 따라 결과가 달라진다. Rocks는 이것을 옮기지 않는다. 기존 component와 맞닿는 정점은 두 방식이 같다.

**지우기.**

1. 입력 검사: 모두 이 지형의 component이고 겹치지 않는다. 지형의 마지막 component까지 지울 수 있다(UE와 같다. 주인 Actor는 남는다).
2. sink의 새 구조 함수 `DestroyComponents(world, components)`로 component와 충돌 짝을 함께 지운다.
3. 남은 여덟 이웃의 높이 병합을 예약한다. 경계의 법선은 이웃 높이로 계산하기 때문이다. UE는 이웃을 다시 등록만 하고 법선은 그대로 둔다.

지울 편집 소스의 byte 합이 `sink.SnapshotBudgetBytes()`를 넘으면 지운 뒤 Warning이다. 그 Transaction은 다음 `Begin` 때 버려져 되돌릴 수 없다(5.7절, Clear와 같다).

지운 component의 heightmap과 weightmap 자리는 색인이 이미 돌려준다(3.10.3절). UE의 heightmap 나누기는 필요 없다.

**undo와 redo.** component는 편집 소스까지 같은 handle로 되살아나고, 되살아난 것의 병합은 병합 처리기가 이미 예약한다(5.7절). 생긴 칸의 병합은 이웃의 경계 법선까지 다시 쓴다. **없어진** 칸의 이웃은 아직 맞추는 곳이 없다. 그래서 `TerrainEditorMerge`가 가진 `TerrainEditorComponentWatch`가 지형마다 마지막에 본 색인 번호(`TerrainInfo::Serial`), `ComponentsRevision`, 칸 집합을 갖고, 없어진 칸의 남은 이웃에 높이 병합을 예약한다. 이러면 undo뿐 아니라 다른 길로 component가 없어져도 맞는다.

- 견주는 때는 처리 지점마다 예약이 있는지 보기 **전**이다: 기록부 알림, Transaction 닫기 직전, `Tick`(열린 Transaction이 없을 때), 저장 전, `ProcessPending` 시작.
- 기준은 `Attach`에서 적는다. 그 뒤에 처음 본 지형과 색인 번호가 달라진 지형은 새 지형이라 기준만 적는다. 레벨을 연 뒤(`CheckOpenedTerrains`)에도 견준다. 새로 들어온 지형은 기준만 적히고, 이미 있던 지형에서 없어진 칸은 놓치지 않는다. 색인에서 사라진 지형의 기록은 버린다.
- region이 스트리밍으로 드나드는 것은 편집이 아니므로 TN12b가 뺀다.

**sink와 기록.** `TerrainChangeSink`에 구조 함수 둘을 더한다. 기본 구현은 기록하지 않는다(`AddComponentDeferred` → prepare → `FinishAddingComponent`, `DestroyComponent` → `World::Settle`). `DestroyComponent`는 요청만 하므로 정리까지 해야 색인에서 빠지고, 이웃 병합과 같은 칸 다시 더하기가 맞는다. 정리할 수 없으면(`CheckSettle`) 바꾸기 전에 그 오류다. 에디터 sink는 Strata 함수를 쓴다. 지금 `AddComponentRecorded`에는 등록 전 준비 단계가 없어 이 세션이 더한다: `AddComponentRecorded(history, world, actor, type, ComponentPrepare{function, user})`. 뜻은 `SpawnActorRecorded`의 준비 단계와 같다(redo는 prepare를 다시 부르지 않고, 실패하면 파괴를 요청하고 기록 없이 바뀐 것으로 알린다).

**더할 수 있는 칸.** 어느 component의 여덟 이웃이고 비어 있는 칸이다. 모서리 높이는 병합 높이에서 얻고, 높이를 하나도 얻지 못한 칸은 넣지 않는다. UE는 충돌 높이를 읽지만 충돌은 낮은 해상도일 수 있다. `RayCast`는 칸마다 삼각형 둘을 보고 가장 가까운 칸을 고른다. UE는 처음 맞은 칸을 쓴다. 지형이 접혀 보이는 각도에서는 뒤의 칸이 잡힐 수 있어 가장 가까운 것으로 바꿨다. `ComponentsRevision`이나 병합 결과가 바뀌면 다시 만든다.

#### 7.9.4 TN6b2 — 설정과 모드

**설정은 둘로 나눈다.** UE의 `ULandscapeEditorObject`는 저장하는 값과 저장하지 않는 값을 한 객체에 섞고 `Load`·`Save`가 고른 것만 ini로 옮긴다. Rocks는 다음과 같이 나눈다.

- `TerrainToolSettings`: 패널이 보이고 도구가 읽는 객체다(`ROCKS_CLASS`, 필드는 `Edit`). 모드를 켤 때 만들고 끝낼 때 부순다.
- `TerrainEditorUserSettings`: 사용자 층에 저장하는 설정 struct다(`Settings(Branch = "Editor", Section = "TerrainEditor")`, 필드는 `UserConfig`). `material`과 `brushComponentSize`는 도구가 쓰는 값의 저장 자리라 설정 화면에 보이지 않고, `terrainEditorControlType`만 `Edit`다. 모드를 켤 때 읽어 도구 객체에 넣고, 끝낼 때 바뀐 값을 저장한다. 설정 문맥이 없으면(시험) 기본값으로 시작하고 저장하지 않는다.

`TerrainToolSettings`에서 이 단계가 넣는 필드:

| 묶음 | 필드 |
| --- | --- |
| New Terrain | `quadsPerSection` 63, `sectionsPerComponent` 1, `componentCount` 8 × 8, `location` 0, `rotation` 0(yaw만), `scale` 100, `material`(마지막에 쓴 것. 비었으면 `TerrainSettings`의 `defaultTerrainMaterial`) |
| Import | `heightmapFile`, `flipYAxis` 끔. 파일 경로는 저장하지 않는다 |
| Brush | `brushComponentSize` 1(1–64) |

자리, 회전, component 수, 크기는 UE처럼 저장하지 않는다. UE는 Section Size와 Sections Per Component도 저장하지 않는다(`LandscapeEditorObject.cpp:376–458`).

**편집 문서.** Inspector는 `EditDocument`의 객체를 보인다. `TerrainToolDocument`가 자기 Registry에 `TerrainToolSettings` 하나를 두고 편집 문서로 등록한다(설정 화면의 문서와 같은 꼴). 설정의 undo는 이 문서의 것이다. UE는 레벨 편집과 같은 undo 줄에 섞지만, Rocks의 undo는 문서마다 따로이고 레벨의 undo에 도구 설정이 끼면 레벨이 고쳐진 것으로 보인다. gizmo와 테두리 끌기가 바꾸는 값도 이 문서를 고쳐 패널이 함께 바뀐다. 끌기 하나가 이 문서의 Transaction 하나다. Ctrl+Z는 초점이 패널에 있으면 이 문서, viewport에 있으면 레벨로 간다.

**`TerrainEditMode`**(`EditorMode`). 이름 "Terrain", 순서 300. 갖는 것은 대상(지형 GUID), 지금 도구, 도구 모드마다 마지막 도구, 설정 문서, 붓 자리다.

- **대상.** 켤 때 고른 Actor가 지형이면 그것, 아니면 색인의 첫 지형이다. 켤 때 선택에는 고른 지형만 남기고, 끝낼 때 비운다. 그러지 않으면 모드 안에서 누른 Delete 키가 앞서 고른 다른 Actor를 지운다. 문서의 선택을 구독해 다른 지형을 고르면 바꾼다. 대상이 사라지면(삭제, undo) 첫 지형, 없으면 New다. New를 보던 중에 지형이 생기면(만들기, undo) 그 지형의 Select다. 색인의 변화는 `Tick`이 아니라 기록부 알림과 입력 앞에서 본다. 그래서 가만히 있을 때 프레임을 돌리지 않는다.
- **편집할 수 없는 까닭.** 어느 까닭이든 패널 위에 글로 보인다.
  - `EditorModeManager::Block()`(Tryout, 레벨 없음)과 지형 없음: 누름을 넘긴다. 카메라가 움직인다(UE와 같다). New는 지형 없음을 보지 않는다.
  - 주인 없음: Add와 Delete가 누름을 받되 바꾸지 않고, 놓을 때 창으로 까닭을 보인다. UE는 막지 않아 일부만 바뀐다. Select는 그대로 된다. region이 숨은 레벨에 있을 때도 같은 창으로 막아야 하지만, 지금 Strata에는 레벨을 숨기는 기능이 없다. region의 레벨 상태를 보는 TN12b가 더한다.
  - 대상 layer를 고칠 수 없음: TN7과 TN8이 같은 창으로 더한다.
- **누르기.** 왼쪽 단추이고 Alt가 없으면 모드가 받는다. Ctrl 규칙은 `terrainEditorControlType`(기본 IgnoreCtrl)이다. 오른쪽과 가운데 단추, Alt 누름은 카메라로 넘긴다. 누르면 자리를 구하고, 자리가 있으면 도구를 시작한다. 자리가 없으면 Select, Add, Delete는 누름을 먹고 뗄 때까지 아무것도 하지 않는다(UE와 같다. 넘기면 picking까지 가서 Actor 선택이 바뀐다). New는 테두리를 잡지 못한 누름을 넘긴다. 끄는 도중에 Tryout이 시작되면 셸이 열린 Transaction을 취소한다. 그 누름은 선택을 되돌리고 로그 없이 끝나며, 뗄 때까지의 입력은 버린다. `TransactionScope::Abandon()`으로 이미 닫힌 Transaction을 놓는다.
- **Transaction.** 누름 하나가 하나다. 도구가 처음 바꿀 때 열고, 놓거나 누름을 잃으면 닫는다. 바뀐 것이 없으면 취소한다. 제목은 "Terrain Editing: {도구 이름}"이다.
- **적용.** 누를 때 한 번, 끄는 동안은 `OnDrag`마다 모은 자리를 `Tick`이 적용한다. 놓을 때 남은 자리를 적용한다. 멈춘 채 계속 적용하는 것은 TN7이 더한다. 적용 하나의 순서는 sink `BeginOperation` → 7.9.3절 함수 → `EndOperation` → `TerrainEditorMerge::ProcessPending`이다(5.4절). 끝나면 새 칸의 높이가 병합돼 있어 다음 적용이 `TerrainAddCandidates`를 맞게 다시 만든다. Manage 도구는 같은 칸에 두 번 적용해도 결과가 같다. 붓이 칸을 건너뛰지 않도록 앞 자리와 지금 자리를 잇는 선분을 따라 붓이 덮는 칸을 모두 적용한다(`TerrainComponentStrokeKeys`). 간격을 두고 찍는 방법은 모서리를 스치는 칸을 놓치므로, 붓 칸이 바뀌는 자리를 계산해서 찾는다. 지형을 벗어난 자리는 건너뛰고, 다시 들어온 자리부터 새로 잇는다. ray의 자리는 앞에 모은 칸을 적용한 뒤에 찾는다. 한 프레임에 새 칸 둘을 지나도 둘째 칸이 첫째 칸의 이웃으로 더해지게 하기 위해서다. UE는 받은 자리만 적용해 빨리 끌면 칸이 빈다.
- **키.** `,`와 `.`는 앞과 뒤 도구다(끝에서 멈춘다). `[`와 `]`는 붓 크기다. 명령은 `TerrainEditor` 묶음이고 `Commands()`로 준다. Esc는 하던 누름을 취소하고 뗄 때까지의 입력을 버린다. UE에는 없지만 Rocks의 gizmo와 marquee가 그렇게 한다. 명령 셋은 모듈이 등록하므로 단축키 설정 화면에 늘 보인다.
- **gizmo와 선택.** Actor gizmo는 쓰지 않는다. New일 때만 자기 gizmo 대상을 준다. 이때는 gizmo가 테두리보다 먼저 누름을 받는다([51장](../RocksStrata/51-EditorModes.ko.md) STD335). `AllowsSelection`은 `TerrainProxy`만 허락한다.
- **표시.** 켜고 끌 때 `TerrainWorldDisplay::SetToolsActive`를 부른다. 도구마다 `TerrainToolDisplay`를 정한다. 카메라를 끄는 동안과 포인터가 viewport를 떠나면 붓을 지운다(7.8.7절). 휠처럼 누르지 않고 카메라를 움직이면 그리는 때에 알아채고 다음 `Tick`에 붓 자리를 다시 찾는다. 이 비교는 포인터가 있는 viewport만 한다. viewport 밖에서 놓으면 붓을 지운다.
- **편집 명령.** UE와 같다(`LandscapeEdMode.cpp:1494–1616`). Cut은 막고 나머지 넷은 넘긴다. 그래서 Delete 키는 고른 지형 Actor를 지운다. 도구가 먼저 받는 길(spline 점, 복사 영역)은 TN7과 TN10이 더한다.
- **끝낼 때.** 하던 누름은 이미 끝나 있다. 설정을 저장하고 표시를 걷는다. component 선택은 남는다(UE와 같다). Actor 선택은 비운다.

**선택 undo.** component 선택은 World 밖 값이라 필드 기록이 없다. `TerrainSelectionStep`(`StructuralStep`)이 앞과 뒤의 handle 목록을 갖고 되돌린다. `ChangesContent()`는 거짓이라 레벨을 고친 것으로 치지 않는다. 지워진 component의 handle은 적용할 때 건너뛴다. Delete 도구는 지우기 **전에** 이 단계를 기록한다. 그래서 undo하면 component가 먼저 되살아나고 선택도 돌아온다. 선택 영역을 비우는 것과 그 기록은 영역을 만드는 TN7이 같은 자리에 더한다.

**도구.**

| 도구 | 자리 | 하는 일 | 표시 |
| --- | --- | --- | --- |
| New | 지형 없이 미리보기 평면과 ray | 테두리(변에서 바깥 칸의 1/3 안)를 끌면 그쪽 component 수가 바뀌고 반대쪽 변은 제자리다. 누른 자리와 변의 차이를 끄는 내내 빼므로 누르기만 해서는 바뀌지 않는다. 상한은 8.5절. gizmo는 자리, yaw, 크기(X = Y) | 모서리 (1, 0.5, 0), 변 (1, 1, 0), component (0, 0.85, 0), section (0, 0.4, 0). quad 선은 한 칸이 화면에서 4픽셀보다 큰 곳에만 그리고 장면에 가려진다. 변 밖 8픽셀까지 잡힌다 |
| Select | `RayCast` | 포인터 아래 칸이 골라져 있었으면 빼고 아니면 더한다. 끄는 동안 그대로다 | 고른 component, 붓 |
| Add | `TerrainAddCandidates::RayCast`와 `RayCast` 가운데 가까운 쪽 | 붓 칸 가운데 빈 칸을 더한다. 붓이 1보다 크면 이어진 칸만 | 초록 테두리. 주인이 없으면 빨강 |
| Delete | `RayCast` | 누를 때 고른 것이 있으면 그것을 한 번 지우고 그 끌기에서는 더 지우지 않는다. 없으면 붓 아래를 지운다 | 고른 component, 붓 |

UE의 Delete는 적용할 때마다 다시 정한다. 고른 것을 지운 뒤 포인터가 조금만 움직여도 붓 아래가 더 지워지므로 누를 때 정하는 것으로 바꿨다. 마지막 component까지 지우면 더할 수 있는 칸이 없다. 이때는 지형 Actor를 지우고 새로 만든다(UE와 같다).

Add의 자리는 지형 표면도 함께 본다. 그러지 않으면 산에 가려 보이지 않는 뒤쪽 칸이 더해진다. 붓이 커서 후보 칸 너머까지 덮으면 그 칸의 테두리는 이어지는 칸의 모서리 높이를 물려받는다.

UE의 New 미리보기는 quad 선을 모두 그린다. 255 quad × 32 칸이면 선이 만 개를 넘어 화면이 한 색이 되므로 줄였다.

#### 7.9.5 TN6b3 — 높이 파일

- **`TerrainFileFormatRegistry`**(`TerrainTools/Files`). 형식 하나는 확장자들, 크기 후보 읽기, 값 읽기다. 이 단계의 형식은 PNG와 R16·RAW다. 내보내기와 칠 layer 형식은 TN7과 TN8이 같은 등록부에 더한다. 등록부는 `TerrainEditorWorldService::FileFormats()`이고 다른 모듈도 형식을 더할 수 있다. 읽는 도중에 뺀 형식은 그 읽기가 끝날 때까지 산다.
- **PNG.** 16 bit 회색이 기준이다. 8 bit와 색이 있는 그림도 받되 Warning을 패널에 보인다(UE와 같다. 8 bit는 257을 곱해 16 bit로 바꾸고, 색은 빨강 채널을 쓴다). 회색으로 섞으면 채널에 다른 값을 담은 그림의 높이가 달라진다.
- **RAW 크기.** 같은 이름의 `.json`(`width`, `height`, `bpp`)이 있으면 그 값이다. `bpp`가 16이 아니거나 byte 수와 맞지 않으면 오류다. 없으면 `.r16`은 정사각형일 때만 받고, `.raw`는 byte 크기를 알 수 없어 오류다(UE `LandscapeFileFormatRaw.cpp:41–92`). 그래서 크기 후보는 늘 하나다. UE의 해상도 콤보는 형식 확장이 여럿을 낼 때를 위한 것이다. Rocks도 등록부는 목록을 돌려주고 화면은 콤보로 보인다.
- **타일.** 파일 이름에 `<x>`와 `<y>`(0부터) 또는 `<u>`와 `<v>`(1부터)가 있으면 맞는 파일을 모두 찾아 하나로 붙인다. 정규식 대신 이름을 앞에서부터 견주는 자체 코드다. 음수 자리는 뺀다(UE와 같다). 이름에는 두 축이 모두 있어야 한다. 타일의 크기는 모두 같아야 한다. UE는 너비와 높이가 둘 다 다를 때만 거부하는데(`LandscapeTiledImage.cpp:143`) 하나만 달라도 붙일 수 없어 고쳤다. 빠진 자리는 오류다. 0으로 채우면 256 m 구덩이가 된다. 고른 파일 이름이 `x0_y0` 꼴이고 이웃 타일이 있으면 자리 표시가 든 이름으로 바꾼다(UE `CheckTiledNamePath`). `flipYAxis`는 타일의 세로 순서를 뒤집는다.
- **배치 고르기** `TerrainImportSizing::Choose(크기, 지금 값)`: 7.9.1절의 규칙으로 고른 뒤 component 수를 새 지형의 상한(8.5절)으로 자른다. 자르지 않으면 `CreateTerrain`이 거부하는 배치가 나온다. 예를 들어 8192 × 8192 파일은 255 quad × 2의 17칸이 되는데 상한은 16칸이다. 잘린 만큼은 파일의 가운데를 쓰고 패널에 알린다.
- **채우기.** 배치의 정점 수가 파일보다 크면 파일을 가운데 두고 가장자리 값을 늘인다(UE `ExpandCentered`). 작으면 가운데를 자른다. `TerrainImportSizing::Fit`이 한다.
- 파일은 `ReadWholeFile`로 읽는다. 한 변의 상한은 16384(`TerrainFileSize::MaxSide`)이고 붙인 전체에도 같다. 손상된 파일은 `CorruptData`다.
- **읽기.** 큰 파일을 읽는 동안 화면이 멈추지 않도록 `TerrainHeightReader`가 작업 스레드에서 읽고 결과를 다음 `Tick`에 받는다. 읽는 동안 `NeedsTick`은 참이다. 새로 고르면 앞의 읽기를 버리고, 모드가 끝나도 버린다.
- **고르기.** 파일을 고르면 읽기가 끝난 때에 경로, 뒤집기, 배치가 설정 문서의 undo 하나로 바뀐다. 읽지 못한 파일은 경로만 바뀌고 까닭이 보인다. undo와 redo로 경로가 바뀌면 다시 읽기만 하고 배치는 건드리지 않는다.
- **바뀐 파일.** 연 때의 타일마다 크기와 고친 시각을 적어 둔다. Import를 누를 때 `HasChanged`가 참이면 다시 읽는다. 보인 배치와 다른 값으로 지형을 만들지 않기 위해서다.

#### 7.9.6 TN6b4 — 패널

위에서 아래로 UE 순서다.

1. 편집할 수 없는 까닭(있을 때만).
2. 도구 모드 탭(`SegmentedControl`. 하나뿐이면 보이지 않는다).
3. 도구 막대: 아이콘과 이름. New, Select, Add, Delete. New 말고는 대상 지형이 없으면 꺼진다.
4. 도구 설명 한 줄.
5. 대상 지형 콤보(지형이 둘 이상이고 New가 아닐 때).
6. 설정(`InspectorView`, 자기 배치). 도구가 바뀌면 `RefreshRequest`로 묶음을 다시 정한다.

**New의 묶음 "New Terrain"**(UE 순서): Create New / Import from File 전환 → (가져오기) Heightmap File(글 칸, 찾기 단추, 오류 표시), Heightmap Resolution, Flip Y Axis(타일일 때) → Material → Location, Rotation(yaw), Scale → Section Size, Sections Per Component, Number of Components, Overall Resolution, Total Components → Fill World, Create 또는 Import.

- Overall Resolution을 고치면 component 수를 거꾸로 구한다. 상한을 넘으면 자르고 까닭을 보인다.
- 0인 scale은 ±1로 바꾼다. X와 Y는 함께 바뀐다.
- 칠 layer 목록과 Auto-Fill, Layer Alphamap Type은 layer info를 만드는 TN8이 더한다. 이 단계에서 만든 지형도 머티리얼의 layer 이름으로 `targetLayers`를 채운다. layer info는 비어 있다.
- World Partition 격자와 영역 크기는 TN12b다.
- Fill World는 자리를 0으로 하고 월드 크기를 덮는 수를 넣은 뒤 상한으로 자른다.
- Create는 `CreateTerrain`을 부른다. Transaction은 "Creating New Terrain", 가져오기면 "Creating and Importing New Terrain"이다. label은 겹치지 않는 "Terrain"이다. 만든 지형을 대상으로 하고 고른다.

**Select와 Delete의 묶음**: Brush Size, 고른 component 수, Clear Component Selection(고른 것이 있을 때만 켜진다). UE는 고른 component의 필드(`forcedLod`, 머티리얼 등)를 Details 탭에 보인다. Rocks도 레벨 문서의 객체로 Details에 넘긴다. 넘기는 길은 LevelEditor에 있으므로 TNR11b가 연결한다.

**아이콘.** `Engine/Content/Editor/Icons/Terrain/`에 SVG로 둔다: `Terrain`(모드), `New`, `Select`, `Add`, `Delete`. 한 색 16 × 16이고 테마 색을 받는다.

#### 7.9.7 TN6b5 — layer 썸네일과 보기 메뉴

- 칠 layer 행은 이름, 썸네일, layer info다. 이 단계는 읽기만 한다. 이름 고치기, layer info 만들기와 칠하기는 TN8이다.
- 썸네일은 그 layer의 weight만 1인 조합 머티리얼(14.2절)을 평평한 판에 그린 128 × 128 그림이다. 머티리얼 썸네일이 쓰는 그리기 길을 쓴다. 머티리얼이나 layer가 바뀌면 다시 만들고, 만드는 동안 앞 그림을 보인다. `displayTargetLayerThumbnails`를 끄면 만들지 않는다.
- viewport 보기 메뉴에 하위 메뉴 "Terrain Visualizers"를 더한다: Normal, LOD, Layer Density, Layer Usage, Layer Debug, Layer Contribution, Wireframe on Top. CVar `terrain.debug_view_mode`를 바꾸는 라디오 항목이다. Layer Debug와 Layer Contribution은 모드 안에서만 켤 수 있다.

#### 7.9.8 시험

| 시험 | 볼 것 |
| --- | --- |
| `TerrainMissingHeights_*` | 이웃 하나(변 넷, 대각선 넷), 둘(마주 봄, 이웃한 변), 넷 모두. UE 식으로 따로 옮긴 참조와 모든 정점 비교, 맞닿은 정점은 이웃과 같음, CSQ 7과 126 |
| `TerrainComponentOps_Add*` | 등록 실패, 하나, 여러 칸(앞에 만든 칸을 이어 받음), 있는 칸 건너뜀, 떨어진 칸과 상한 거부, 이미 상한을 넘은 지형의 안쪽, 정점 좌표가 int32를 넘는 칸, 편집 소스 없는 이웃, 음수 칸, edit layer 여럿(도구를 쓸 수 없는 layer는 32768), 충돌 짝, 병합 뒤 높이와 법선 |
| `TerrainComponentOps_Remove*` | 가운데, 끝, 전부, 다른 지형의 component 거부, 이웃 법선이 처음부터 없던 지형과 같음, 지운 칸을 바로 다시 더함, 예산을 넘는 지우기의 Warning |
| `TerrainEditorComponents_Undo*` | 더하기와 지우기의 undo, redo, 취소. handle과 편집 소스 byte(여러 layer와 칠한 weight 포함), 이웃 법선, 로그 없음. 수정됨 마커는 Strata의 기록 단계 시험이 본다. prepare 실패 때 남는 것 없음. undo 바로 뒤 저장, 도구 없이 지운 component의 이웃(프레임, 저장 전, 레벨 열기), 지형 삭제 → undo → 더하기 undo, 끌기 하나에서 두 번 더하기(뒤 칸이 앞 칸의 높이를 이어 받고, 한 번에 더한 것과 같음) |
| `ComponentPrepare_*` | Strata 함수: 준비 순서, 실패, Transaction 밖, redo가 prepare를 다시 부르지 않음 |
| `TerrainAddCandidates_*` | 칸 집합(구멍 난 배치 포함), 모서리 높이, ray가 가장 가까운 칸, 빗나감 |
| `TerrainBrush_ComponentKeys` | 크기 1, 2, 3과 음수 자리, 칸 경계 |
| `TerrainBrush_StrokeKeys*` | 가로, 세로, 대각선, 거꾸로 끌기, 칸 모서리를 스치는 선분, 짝수 크기, 움직이지 않음, 유한하지 않은 자리. 촘촘히 찍은 결과를 모두 포함하고 선분이 지나지 않는 칸은 없음 |
| `TerrainEditMode_*` | 가짜 viewport로 켜기(지형 없음, 하나, 고른 것), 도구 바꾸기, 누르기와 끌기(크기 3 붓의 뒤집기, 구멍 지나기, 고른 것 지운 뒤 끌기), 허공 누름, 지형 없이 New, 누름 잃음, Esc, 막힌 까닭, 대상 삭제와 undo, 레벨 닫기, Transaction 수와 제목, 가만히 있을 때 `NeedsTick` 거짓. Tryout의 취소, 켜고 끌 때의 선택, Ctrl 규칙, viewport 둘, 밖에서 놓기, 파일 고르기(undo 하나, 오류, 다시 읽기, 끝낼 때 버림) |
| `TerrainHeightReader_*` | gate로 멈춘 읽기: 새 읽기가 이김, 버리기, 읽는 중 소멸, 모르는 형식과 없는 파일 |
| `TerrainSelectionStep_*` | undo와 redo, 지운 component 건너뜀, Delete undo 뒤 선택 복원, 레벨이 수정됨으로 바뀌지 않음 |
| `TerrainNewTool_*` | 네 변과 네 모서리 끌기(회전, 음수이고 서로 다른 크기, 원근 카메라), 반대쪽 변이 제자리, 멀리서 누르기만 하면 그대로, 상한, gizmo |
| `TerrainFiles_*` | PNG(16 bit, 8 bit, 색), R16과 json(bpp와 크기 틀림), 정사각형이 아닌 R16, json 없는 RAW, 타일(0부터와 1부터, 음수, 빠짐, 너비만 다름, 세로 뒤집기, 이름 바꾸기), 손상된 파일, 바뀐 파일 |
| `TerrainImportSizing_*` | 모든 경계의 배치 고르기(8192 포함), 채우기와 자르기 |
| `TerrainToolSettings_*` | 저장과 읽기(저장하지 않는 필드 포함), 범위 밖 값 |
| `TerrainEditorPanel_*` | 도구마다 보이는 묶음과 줄, 해상도와 component 수의 왕복, scale 0, 오류 글, Create와 Import의 결과 |
| 화면 | `--snapshot`으로 도구마다 패널을, TNR11c 뒤 실제 편집기에서 새 지형 → 끌기 → 만들기 → Add → Select → Delete → undo 전체를 내가 눌러 확인한다 |

#### 7.9.9 이 단계에 없는 것

- Sculpt와 Paint 도구, 원형 붓, 붓 크기 끌기 조작, 멈춘 채 적용, 펜 압력, 영역 선택: TN7과 TN8.
- 기존 지형에 가져오기, 내보내기, Resize: TN7. 칠 layer 가져오기: TN8.
- region에 더하기, Move to Region: TN12b.
- edit layer 목록: TN9. spline: TN10.
